// torch_ijrsdk/csrc/ijr_device.cpp
//
// The C++ half of the ijrsdk device: a c10::Allocator, a DeviceGuardImpl and
// the `empty` kernels that let PyTorch materialize real tensors on
// DeviceType::PrivateUse1.
//
// This is the layer a pure-Python wrapper subclass (torch_ijrsdk/device.py)
// cannot provide.  A PrivateUse1 device is only "real" - usable by the
// dispatcher, autograd, the caching allocator machinery and every
// `at::empty`-based generic op - when PyTorch can find
//
//   * an allocator for the device (c10::GetAllocator(PrivateUse1)),
//   * a DeviceGuardImpl for it (c10::impl::getDeviceGuardImpl),
//   * and at least `empty.memory_format` / `empty_strided` kernels.
//
// Memory: IjrSDK's GPU path is driver-level and does not hand out device
// memory to the host yet, so the allocator below returns ordinary host
// memory.  That is enough for the dispatcher: what makes the tensor an
// ijrsdk tensor is its TensorImpl (device + dispatch key), not where the
// bytes live.  When IjrSDK grows an amdgpu device-memory allocator, only
// IjrAllocator::allocate/free need to change - nothing else in this file
// knows the memory is host-backed.

#include <torch/extension.h>

#include <ATen/Dispatch.h>
#include <ATen/ExpandUtils.h>
#include <ATen/EmptyTensor.h>
#include <ATen/core/Generator.h>
#include <ATen/core/GeneratorForPrivateuseone.h>
#include <ATen/detail/PrivateUse1HooksInterface.h>
#include <c10/core/Allocator.h>
#include <c10/core/GeneratorImpl.h>
#include <c10/core/Stream.h>
#include <c10/core/TensorOptions.h>
#include <c10/core/impl/DeviceGuardImplInterface.h>

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <random>
#include <sstream>
#include <string>

namespace torch_ijrsdk {

namespace {

constexpr c10::DeviceType kDeviceType = c10::DeviceType::PrivateUse1;
// IjrSDK exposes one logical device today (the CPU/SIMD backend, and later
// one AMD GPU).  The index is always normalized to 0.
constexpr c10::DeviceIndex kDeviceIndex = 0;

// Torch's own CPU allocator aligns to 64 bytes; some SIMD kernels assume it.
constexpr size_t kAlignment = 64;

// --------------------------------------------------------------- allocator

class IjrAllocator final : public c10::Allocator {
 public:
  c10::DataPtr allocate(size_t n) override {
    void* ptr = nullptr;
    if (n != 0) {
      void* raw = nullptr;
      int rc = posix_memalign(&raw, kAlignment, n);
      TORCH_CHECK(rc == 0 && raw != nullptr,
                  "ijrsdk: failed to allocate ", n, " bytes");
      ptr = raw;
    }
    return {ptr, ptr, &IjrAllocator::deleter,
            c10::Device(kDeviceType, kDeviceIndex)};
  }

  static void deleter(void* ctx) {
    std::free(ctx);
  }

  c10::DeleterFnPtr raw_deleter() const override {
    return &IjrAllocator::deleter;
  }

  void copy_data(void* dest, const void* src, std::size_t count) const override {
    std::memcpy(dest, src, count);
  }
};

IjrAllocator g_allocator;

// --------------------------------------------------------------- generator

at::Generator make_generator(c10::DeviceIndex device_index);

// A device generator: the RNG state lives on the device side (here a
// std::mt19937_64 in this extension), so torch.rand/randn on ijrsdk consume
// device state and torch.ijrsdk.get_rng_state()/set_rng_state() round-trip it,
// independently of the CPU generator.
class IjrGeneratorImpl final : public c10::GeneratorImpl { public:
  explicit IjrGeneratorImpl(c10::DeviceIndex device_index = 0)
      : c10::GeneratorImpl(
            c10::Device(c10::DeviceType::PrivateUse1, device_index),
            c10::DispatchKeySet(c10::DispatchKey::PrivateUse1)),
        engine_(c10::default_rng_seed_val) {}

  uint64_t seed() override {
    uint64_t s = c10::detail::getNonDeterministicRandom();
    engine_.seed(s);
    current_seed_ = s;
    offset_ = 0;
    return s;
  }

  uint64_t current_seed() const override {
    return current_seed_;
  }

  void set_current_seed(uint64_t seed) override {
    engine_.seed(seed);
    current_seed_ = seed;
    offset_ = 0;
  }

  void set_offset(uint64_t offset) override {
    offset_ = offset;
  }

  uint64_t get_offset() const override {
    return offset_;
  }

  void set_state(const c10::TensorImpl& new_state) override {
    TORCH_CHECK(new_state.dtype().toScalarType() == at::kByte,
                "ijrsdk rng state must be a uint8 tensor");
    std::string text(static_cast<const char*>(new_state.data()),
                     new_state.numel());
    std::istringstream iss(text);
    iss >> engine_;
    TORCH_CHECK(!iss.fail(), "invalid ijrsdk rng state");
  }

  c10::intrusive_ptr<c10::TensorImpl> get_state() const override {
    std::ostringstream oss;
    {
      oss << engine_;
    }
    const std::string text = oss.str();
    auto t = at::empty({static_cast<int64_t>(text.size())},
                       at::TensorOptions().dtype(at::kByte));
    std::memcpy(t.data_ptr(), text.data(), text.size());
    return t.getIntrusivePtr();
  }

  // Fill a contiguous tensor with the device generator's state.
  void uniform(at::Tensor& t, double from, double to) {
    TORCH_CHECK(t.is_contiguous(), "ijrsdk random kernels need contiguous tensors");
    std::lock_guard<std::mutex> lock(mutex_);
    std::uniform_real_distribution<double> dist(from, to);
    AT_DISPATCH_FLOATING_TYPES_AND2(
        at::kHalf, at::kBFloat16, t.scalar_type(), "ijr_uniform", [&] {
          auto* data = t.data_ptr<scalar_t>();
          for (int64_t i = 0; i < t.numel(); ++i) {
            data[i] = static_cast<scalar_t>(dist(engine_));
          }
        });
    offset_ += t.numel();
  }

  void normal(at::Tensor& t, double mean, double stddev) {
    TORCH_CHECK(t.is_contiguous(), "ijrsdk random kernels need contiguous tensors");
    std::lock_guard<std::mutex> lock(mutex_);
    std::normal_distribution<double> dist(mean, stddev);
    AT_DISPATCH_FLOATING_TYPES_AND2(
        at::kHalf, at::kBFloat16, t.scalar_type(), "ijr_normal", [&] {
          auto* data = t.data_ptr<scalar_t>();
          for (int64_t i = 0; i < t.numel(); ++i) {
            data[i] = static_cast<scalar_t>(dist(engine_));
          }
        });
    offset_ += t.numel();
  }

 protected:
  IjrGeneratorImpl* clone_impl() const override {
    auto* copy = new IjrGeneratorImpl(device_.index());
    std::lock_guard<std::mutex> lock(const_cast<std::mutex&>(mutex_));
    copy->engine_ = engine_;
    copy->current_seed_ = current_seed_;
    copy->offset_ = offset_;
    return copy;
  }

 private:
  std::mt19937_64 engine_;
  uint64_t current_seed_ = c10::default_rng_seed_val;
  uint64_t offset_ = 0;
};

// One generator per device; the interface hands out references that must
// outlive every use (leaked on purpose - a static destructor could run after
// libtorch's own statics at shutdown).
at::Generator& default_generator(c10::DeviceIndex /*device_index*/ = 0) {
  static at::Generator* gen =
      new at::Generator(at::make_generator<IjrGeneratorImpl>(0));
  return *gen;
}

at::Generator make_generator(c10::DeviceIndex device_index) {
  return at::make_generator<IjrGeneratorImpl>(device_index);
}

// ------------------------------------------------------------------- hooks

// The interface PyTorch consults for generic accelerator questions (autograd
// engine setup, generators, ...).  Everything here is honest about the
// current state: one device, always "available", no separate init step.
class IjrHooks final : public at::PrivateUse1HooksInterface {
 public:
  bool isBuilt() const override {
    return true;
  }

  bool isAvailable() const override {
    return true;
  }

  bool hasPrimaryContext(c10::DeviceIndex /*device_index*/) const override {
    return true;
  }

  const at::Generator& getDefaultGenerator(
      c10::DeviceIndex device_index) const override {
    return default_generator(device_index);
  }

  at::Generator getNewGenerator(
      c10::DeviceIndex device_index = -1) const override {
    return make_generator(device_index < 0 ? 0 : device_index);
  }

  at::Device getDeviceFromPtr(void* /*data*/) const override {
    return at::Device(kDeviceType, kDeviceIndex);
  }
};

IjrHooks g_hooks;

// -------------------------------------------------------------- device guard

// A single-device guard: the "current device" is always ijrsdk:0, and
// streams are a single default stream with id 0.
class IjrDeviceGuardImpl final : public c10::impl::DeviceGuardImplInterface {
 public:
  c10::DeviceType type() const override {
    return kDeviceType;
  }

  c10::Device exchangeDevice(c10::Device d) const override {
    TORCH_CHECK(d.type() == kDeviceType,
                "ijrsdk DeviceGuard: expected an ijrsdk device, got ", d);
    return c10::Device(kDeviceType, kDeviceIndex);
  }

  c10::Device getDevice() const override {
    return c10::Device(kDeviceType, kDeviceIndex);
  }

  void setDevice(c10::Device d) const override {
    TORCH_CHECK(d.type() == kDeviceType,
                "ijrsdk DeviceGuard: expected an ijrsdk device, got ", d);
  }

  void uncheckedSetDevice(c10::Device /*d*/) const noexcept override {}

  c10::Stream getStream(c10::Device /*d*/) const override {
    return c10::Stream(c10::Stream::UNSAFE,
                       c10::Device(kDeviceType, kDeviceIndex), 0);
  }

  c10::Stream exchangeStream(c10::Stream /*s*/) const override {
    return c10::Stream(c10::Stream::UNSAFE,
                       c10::Device(kDeviceType, kDeviceIndex), 0);
  }

  c10::DeviceIndex deviceCount() const noexcept override {
    return 1;
  }
};

// ---------------------------------------------------------------- factories

at::Tensor empty_memory_format(
    c10::SymIntArrayRef size,
    std::optional<at::ScalarType> dtype_opt,
    std::optional<at::Layout> layout_opt,
    std::optional<at::Device> device_opt,
    std::optional<bool> pin_memory_opt,
    std::optional<c10::MemoryFormat> memory_format_opt) {
  TORCH_CHECK(!pin_memory_opt.has_value() || !*pin_memory_opt,
              "ijrsdk does not support pinned memory");
  TORCH_CHECK(!layout_opt.has_value() || *layout_opt == at::kStrided,
              "ijrsdk only supports strided tensors");
  const auto dtype = c10::dtype_or_default(dtype_opt);
  return at::detail::empty_generic_symint(
      size, c10::GetAllocator(kDeviceType),
      c10::DispatchKeySet(c10::DispatchKey::PrivateUse1), dtype,
      memory_format_opt);
}

at::Tensor empty_strided(
    c10::SymIntArrayRef size,
    c10::SymIntArrayRef stride,
    std::optional<at::ScalarType> dtype_opt,
    std::optional<at::Layout> layout_opt,
    std::optional<at::Device> device_opt,
    std::optional<bool> pin_memory_opt) {
  TORCH_CHECK(!pin_memory_opt.has_value() || !*pin_memory_opt,
              "ijrsdk does not support pinned memory");
  TORCH_CHECK(!layout_opt.has_value() || *layout_opt == at::kStrided,
              "ijrsdk only supports strided tensors");
  const auto dtype = c10::dtype_or_default(dtype_opt);
  return at::detail::empty_strided_symint_generic(
      size, stride, c10::GetAllocator(kDeviceType),
      c10::DispatchKeySet(c10::DispatchKey::PrivateUse1), dtype);
}

// ------------------------------------------------------------- generic glue

// A strided view over the same storage - the device-agnostic implementation
// of `as_strided` that CPU/CUDA provide in C++.  Without it, even `t()` and
// `contiguous()` cannot run on the device.
at::Tensor as_strided(
    const at::Tensor& self,
    c10::SymIntArrayRef size,
    c10::SymIntArrayRef stride,
    std::optional<c10::SymInt> storage_offset) {
  auto storage = self.unsafeGetTensorImpl()->storage();
  auto result = at::detail::make_tensor<at::TensorImpl>(
      std::move(storage), self.key_set(), self.dtype());
  // like ATen: a missing storage_offset means "keep the input's", not zero -
  // t() and friends rely on that for views of a sliced tensor
  result.unsafeGetTensorImpl()->set_sizes_and_strides(
      size, stride, storage_offset.value_or(self.sym_storage_offset()));
  return result;
}

namespace {

// Wrap a device tensor as a CPU tensor over the same bytes.  The device's
// memory is host memory today, so this is a zero-copy view.  The alias does
// not own the memory: the caller must keep `t` alive while it is used.
at::Tensor cpu_alias(const at::Tensor& t) {
  if (t.device().is_cpu()) {
    return t;
  }
  TORCH_CHECK(t.device().type() == kDeviceType,
              "ijrsdk: expected an ijrsdk or cpu tensor, got ", t.device());
  return at::from_blob(t.data_ptr(), t.sizes(), t.strides(),
                      t.options().device(at::kCPU));
}

}  // namespace

// `_copy_from(src, dst)` is what clone/copy_/.to()/.cpu() funnel into.  Copy
// on the CPU side (the CPU kernel handles strides, dtypes and non-blocking).
at::Tensor copy_from(
    const at::Tensor& self,
    const at::Tensor& dst,
    bool non_blocking) {
  at::Tensor src_cpu = cpu_alias(self);
  at::Tensor dst_cpu = cpu_alias(dst);
  dst_cpu.copy_(src_cpu, non_blocking);
  return dst;
}

// Grow/replace the storage of a device tensor.  Factory `out` kernels (e.g.
// `arange.start_out`) allocate an empty output and resize it inside the
// kernel; without this the resize would be lost for a device tensor.
const at::Tensor& resize_(
    const at::Tensor& self,
    c10::SymIntArrayRef size,
    std::optional<at::MemoryFormat> memory_format) {
  TORCH_CHECK(!memory_format.has_value() ||
                  *memory_format == at::MemoryFormat::Contiguous,
              "ijrsdk resize_ only supports contiguous memory format");
  auto* impl = self.unsafeGetTensorImpl();
  auto int_size = C10_AS_INTARRAYREF_SLOW(size);
  // like ATen: resizing to the same shape is a no-op and keeps strides
  if (impl->sizes() == int_size) {
    return self;
  }
  size_t nbytes = at::detail::computeStorageNbytesContiguous(
      int_size, impl->itemsize(), impl->storage_offset());
  if (static_cast<size_t>(impl->storage().nbytes()) < nbytes) {
    auto storage = c10::Storage(c10::make_intrusive<c10::StorageImpl>(
        c10::StorageImpl::use_byte_size_t(), nbytes,
        c10::GetAllocator(kDeviceType), /*resizable=*/true));
    impl->set_storage_keep_dtype(std::move(storage));
  }
  impl->set_sizes_contiguous(int_size);
  return self;
}

// -------------------------------------------------------- IjrSDK kernels
//
// The hot elementwise ops and matmul live here instead of in Python
// (real_device.py), so a call goes dispatcher -> this function -> the
// ijrsdk_* C entry point, with no Python hop.  The device memory is host
// memory, so the kernel maps it to a cpu view of the same bytes and hands
// those pointers to IjrSDK.  Half dtypes run the float32 kernels on float32
// copies; anything else (another dtype, a mixed device, an alpha/rounding
// argument the C ABI cannot express) runs the ordinary ATen CPU kernel on the
// aliases and gives the result its device identity back.

extern "C" {
int ijrsdk_vecadd(float*, float*, float*, int);
int ijrsdk_vecadd_f64(double*, double*, double*, int);
int ijrsdk_mul(float*, float*, float*, int);
int ijrsdk_mul_f64(double*, double*, double*, int);
int ijrsdk_sub(float*, float*, float*, int);
int ijrsdk_sub_f64(double*, double*, double*, int);
int ijrsdk_div(float*, float*, float*, int);
int ijrsdk_div_f64(double*, double*, double*, int);
int ijrsdk_relu(float*, float*, int);
int ijrsdk_relu_f64(double*, double*, int);
int ijrsdk_sqrt(float*, float*, int);
int ijrsdk_sqrt_f64(double*, double*, int);
int ijrsdk_exp(float*, float*, int);
int ijrsdk_exp_f64(double*, double*, int);
int ijrsdk_neg(float*, float*, int);
int ijrsdk_neg_f64(double*, double*, int);
int ijrsdk_matmul(float*, float*, float*, int, int, int);
int ijrsdk_matmul_f64(double*, double*, double*, int, int, int);
int ijrsdk_log(float*, float*, int);
int ijrsdk_log_f64(double*, double*, int);
int ijrsdk_abs(float*, float*, int);
int ijrsdk_abs_f64(double*, double*, int);
int ijrsdk_tanh(float*, float*, int);
int ijrsdk_sigmoid(float*, float*, int);
int ijrsdk_max(float*, float*, float*, int);
int ijrsdk_max_f64(double*, double*, double*, int);
int ijrsdk_min(float*, float*, float*, int);
int ijrsdk_min_f64(double*, double*, double*, int);
int ijrsdk_scale(float*, float*, int, float);
int ijrsdk_scale_f64(double*, double*, int, double);
int ijrsdk_softmax(float*, float*, int);
int ijrsdk_softmax_f64(double*, double*, int);
float ijrsdk_sum(float*, int);
double ijrsdk_sum_f64(double*, int);
float ijrsdk_dot(float*, float*, int);
double ijrsdk_dot_f64(double*, double*, int);
// one entry point for every f32 op, dispatching from the caller's buffers
int ijrsdk_bulk(int, float*, float*, float*, int);
int ijrsdk_bulk_f64(int, double*, double*, double*, int);
// comparison / select / log-softmax / gather (the training-loss pieces)
int ijrsdk_cmp(int, float*, float*, float*, int);
int ijrsdk_select(float*, float*, float*, float*, int);
int ijrsdk_log_softmax(float*, float*, int, int);
int ijrsdk_log_softmax_backward(float*, float*, float*, int, int);
int ijrsdk_gather1(float*, int64_t*, float*, int, int);
int ijrsdk_gather_vec(float*, int64_t*, float*, int, int);
int ijrsdk_cmp_f64(int, double*, double*, double*, int);
int ijrsdk_select_f64(double*, double*, double*, double*, int);
int ijrsdk_log_softmax_f64(double*, double*, int, int);
int ijrsdk_log_softmax_backward_f64(double*, double*, double*, int, int);
int ijrsdk_gather1_f64(double*, int64_t*, double*, int, int);
int ijrsdk_gather_vec_f64(double*, int64_t*, double*, int, int);
}

namespace {

// Per-op counters of the C ABI calls actually made, for the tests (the
// Python kernels have ROUTE_LOG; these have no Python left to append to it).
enum Route {
  kAdd, kMul, kSub, kDiv, kRelu, kSqrt, kExp, kNeg, kMatmul,
  kLog, kAbs, kTanh, kSigmoid, kMax, kMin, kSum, kSoftmax, kDot, kScale,
  kCmp, kSelect, kLogSoftmax, kLogSoftmaxBwd, kGather,
  kThresholdBwd, kAddInplace, kMulInplace, kDivInplace, kAddcmul, kAddcdiv,
  kLerp,
  kRouteCount
};

const char* const kRouteNames[kRouteCount] = {
    "vecadd", "mul", "sub", "div", "relu", "sqrt", "exp", "neg", "matmul",
    "log", "abs", "tanh", "sigmoid", "max", "min", "sum", "softmax", "dot",
    "scale", "cmp", "select", "log_softmax", "log_softmax_bwd", "gather",
    "threshold_backward", "add_", "mul_", "div_", "addcmul_", "addcdiv_",
    "lerp_"};

// The kinds of ijrsdk_bulk (torch_ijrsdk/bridge.ijr): the same op set, but the
// bridge runs the kernel on borrowed views of the caller's buffers instead of
// copying them into an owned Tensor and back.
enum BulkKind : int {
  kBulkAdd = 0, kBulkMul, kBulkSub, kBulkDiv, kBulkMax, kBulkMin,
  kBulkRelu, kBulkExp, kBulkNeg, kBulkSqrt, kBulkLog, kBulkAbs,
  kBulkTanh, kBulkSigmoid, kBulkDot, kBulkSum,
  kBulkFloor = 16, kBulkCeil, kBulkRound, kBulkTrunc,
};

std::atomic<uint64_t> g_routes[kRouteCount];

inline void count(Route r) {
  g_routes[r].fetch_add(1, std::memory_order_relaxed);
}

bool sdk_dtype(at::ScalarType t) {
  return t == at::kFloat || t == at::kDouble ||
         t == at::kHalf || t == at::kBFloat16;
}

// The dtype the IjrSDK kernel runs in (half computes in float32).
at::ScalarType work_type(at::ScalarType t) {
  return (t == at::kHalf || t == at::kBFloat16) ? at::kFloat : t;
}

bool fits(const at::Tensor& t) {
  return t.numel() <= std::numeric_limits<int>::max();
}

// On-device, same dtype, a dtype the bridge can compute and an int-sized
// buffer.
bool sdk_ok(const at::Tensor& a) {
  return a.device().type() == kDeviceType && sdk_dtype(a.scalar_type()) &&
         fits(a);
}

bool sdk_ok(const at::Tensor& a, const at::Tensor& b) {
  return sdk_ok(a) && sdk_ok(b) && a.scalar_type() == b.scalar_type();
}

// The cpu buffer the SDK reads: a view of the device memory for f32/f64, a
// float32 copy for the half dtypes, contiguous either way.
at::Tensor sdk_input(const at::Tensor& t, at::ScalarType w) {
  at::Tensor c = cpu_alias(t);
  if (c.scalar_type() != w) {
    c = c.to(w);
  }
  if (!c.is_contiguous()) {
    c = c.contiguous();
  }
  return c;
}

// The output: the device tensor to return, and the cpu buffer the SDK writes
// into (the same memory for f32/f64, a float32 temporary for the half dtypes).
struct SdkOut {
  at::Tensor result;
  at::Tensor buffer;
  bool convert = false;

  at::Tensor finish() {
    if (convert) {
      cpu_alias(result).copy_(buffer.to(result.scalar_type()));
    }
    return result;
  }
};

SdkOut sdk_out(at::IntArrayRef shape, const at::TensorOptions& options,
               at::ScalarType w) {
  SdkOut o;
  o.result = at::empty(shape, options);
  if (w == options.dtype().toScalarType()) {
    o.buffer = cpu_alias(o.result);
  } else {
    o.buffer = at::empty(shape, at::TensorOptions().dtype(w));
    o.convert = true;
  }
  return o;
}

// Give a cpu result its device identity back (the stopgap of _generic, in C++).
at::Tensor to_device(const at::Tensor& y, const at::Tensor& like) {
  if (!y.device().is_cpu() || like.device().type() != kDeviceType) {
    return y;
  }
  at::Tensor out = at::empty_strided(
      y.sizes(), y.strides(), y.options().device(like.device()));
  cpu_alias(out).copy_(y);
  return out;
}

using UnaryF32 = int (*)(float*, float*, int);
using UnaryF64 = int (*)(double*, double*, int);
using BinaryF32 = int (*)(float*, float*, float*, int);
using BinaryF64 = int (*)(double*, double*, double*, int);

at::Tensor sdk_unary(const at::Tensor& a, UnaryF32 f32, UnaryF64 f64,
                     Route route, int bulk = -1) {
  const at::ScalarType w = work_type(a.scalar_type());
  at::Tensor in = sdk_input(a, w);
  SdkOut o = sdk_out(in.sizes(), a.options(), w);
  const int n = static_cast<int>(in.numel());
  int rc;
  if (w == at::kFloat && bulk >= 0) {
    rc = ijrsdk_bulk(bulk, in.data_ptr<float>(), nullptr,
                     o.buffer.data_ptr<float>(), n);
  } else if (w == at::kDouble && bulk >= 0) {
    rc = ijrsdk_bulk_f64(bulk, in.data_ptr<double>(), nullptr,
                         o.buffer.data_ptr<double>(), n);
  } else if (w == at::kDouble) {
    rc = f64(in.data_ptr<double>(), o.buffer.data_ptr<double>(), n);
  } else {
    rc = f32(in.data_ptr<float>(), o.buffer.data_ptr<float>(), n);
  }
  TORCH_CHECK(rc == 0, "ijrsdk kernel failed: ", rc);
  count(route);
  return o.finish();
}

// For the ops that only have an f32 SDK kernel (tanh, sigmoid): f32 stays
// f32, half is computed in f32; f64 is handled by the caller's cpu path.
at::Tensor sdk_unary_f32(const at::Tensor& a, UnaryF32 f32, Route route,
                         int bulk = -1) {
  at::Tensor in = sdk_input(a, at::kFloat);
  SdkOut o = sdk_out(in.sizes(), a.options(), at::kFloat);
  const int n = static_cast<int>(in.numel());
  const int rc = bulk >= 0
      ? ijrsdk_bulk(bulk, in.data_ptr<float>(), nullptr,
                    o.buffer.data_ptr<float>(), n)
      : f32(in.data_ptr<float>(), o.buffer.data_ptr<float>(), n);
  TORCH_CHECK(rc == 0, "ijrsdk kernel failed: ", rc);
  count(route);
  return o.finish();
}

at::Tensor sdk_binary(const at::Tensor& a, const at::Tensor& b,
                      BinaryF32 f32, BinaryF64 f64, Route route,
                      int bulk = -1) {
  const at::ScalarType w = work_type(a.scalar_type());
  at::Tensor ac = sdk_input(a, w);
  at::Tensor bc = sdk_input(b, w);
  const auto shape = at::infer_size(ac.sizes(), bc.sizes());
  ac = ac.expand(shape).contiguous();
  bc = bc.expand(shape).contiguous();
  SdkOut o = sdk_out(shape, a.options(), w);
  const int n = static_cast<int>(ac.numel());
  int rc;
  if (w == at::kFloat && bulk >= 0) {
    rc = ijrsdk_bulk(bulk, ac.data_ptr<float>(), bc.data_ptr<float>(),
                     o.buffer.data_ptr<float>(), n);
  } else if (w == at::kDouble && bulk >= 0) {
    rc = ijrsdk_bulk_f64(bulk, ac.data_ptr<double>(), bc.data_ptr<double>(),
                         o.buffer.data_ptr<double>(), n);
  } else if (w == at::kDouble) {
    rc = f64(ac.data_ptr<double>(), bc.data_ptr<double>(),
             o.buffer.data_ptr<double>(), n);
  } else {
    rc = f32(ac.data_ptr<float>(), bc.data_ptr<float>(),
             o.buffer.data_ptr<float>(), n);
  }
  TORCH_CHECK(rc == 0, "ijrsdk kernel failed: ", rc);
  count(route);
  return o.finish();
}

template <typename F>
at::Tensor unary_op(const at::Tensor& a, F cpu, UnaryF32 f32, UnaryF64 f64,
                    Route route, int bulk = -1) {
  if (sdk_ok(a)) {
    return sdk_unary(a, f32, f64, route, bulk);
  }
  return to_device(cpu(cpu_alias(a)), a);
}

// The operand that carries the device (a cpu scalar tensor may be mixed in).
const at::Tensor& device_operand(const at::Tensor& a, const at::Tensor& b) {
  return a.device().type() == kDeviceType ? a : b;
}

template <typename F>
at::Tensor binary_op(const at::Tensor& a, const at::Tensor& b, F cpu,
                     BinaryF32 f32, BinaryF64 f64, Route route,
                     int bulk = -1) {
  if (sdk_ok(a, b)) {
    return sdk_binary(a, b, f32, f64, route, bulk);
  }
  return to_device(cpu(cpu_alias(a), cpu_alias(b)), device_operand(a, b));
}

}  // namespace

at::Tensor add_tensor(const at::Tensor& self, const at::Tensor& other,
                      const at::Scalar& alpha) {
  if (!alpha.isComplex() && alpha.toDouble() == 1.0) {
    return binary_op(self, other,
                     [](const at::Tensor& a, const at::Tensor& b) {
                       return at::add(a, b);
                     },
                     ijrsdk_vecadd, ijrsdk_vecadd_f64, kAdd, kBulkAdd);
  }
  return to_device(at::add(cpu_alias(self), cpu_alias(other), alpha),
                   device_operand(self, other));
}

at::Tensor sub_tensor(const at::Tensor& self, const at::Tensor& other,
                      const at::Scalar& alpha) {
  if (!alpha.isComplex() && alpha.toDouble() == 1.0) {
    return binary_op(self, other,
                     [](const at::Tensor& a, const at::Tensor& b) {
                       return at::sub(a, b);
                     },
                     ijrsdk_sub, ijrsdk_sub_f64, kSub, kBulkSub);
  }
  return to_device(at::sub(cpu_alias(self), cpu_alias(other), alpha),
                   device_operand(self, other));
}

at::Tensor mul_tensor(const at::Tensor& self, const at::Tensor& other) {
  return binary_op(self, other,
                   [](const at::Tensor& a, const at::Tensor& b) {
                     return at::mul(a, b);
                   },
                   ijrsdk_mul, ijrsdk_mul_f64, kMul, kBulkMul);
}

at::Tensor div_tensor(const at::Tensor& self, const at::Tensor& other) {
  return binary_op(self, other,
                   [](const at::Tensor& a, const at::Tensor& b) {
                     return at::div(a, b);
                   },
                   ijrsdk_div, ijrsdk_div_f64, kDiv, kBulkDiv);
}

at::Tensor relu(const at::Tensor& self) {
  return unary_op(self, [](const at::Tensor& a) { return at::relu(a); },
                  ijrsdk_relu, ijrsdk_relu_f64, kRelu, kBulkRelu);
}

at::Tensor sqrt(const at::Tensor& self) {
  return unary_op(self, [](const at::Tensor& a) { return at::sqrt(a); },
                  ijrsdk_sqrt, ijrsdk_sqrt_f64, kSqrt, kBulkSqrt);
}

at::Tensor exp(const at::Tensor& self) {
  return unary_op(self, [](const at::Tensor& a) { return at::exp(a); },
                  ijrsdk_exp, ijrsdk_exp_f64, kExp, kBulkExp);
}

at::Tensor neg(const at::Tensor& self) {
  return unary_op(self, [](const at::Tensor& a) { return at::neg(a); },
                  ijrsdk_neg, ijrsdk_neg_f64, kNeg, kBulkNeg);
}

at::Tensor mm(const at::Tensor& self, const at::Tensor& mat2) {
  if (sdk_ok(self, mat2) && self.dim() == 2 && mat2.dim() == 2 &&
      self.size(1) == mat2.size(0) &&
      self.size(0) * mat2.size(1) <= std::numeric_limits<int>::max()) {
    const at::ScalarType w = work_type(self.scalar_type());
    at::Tensor a = sdk_input(self, w);
    at::Tensor b = sdk_input(mat2, w);
    const int rows = static_cast<int>(a.size(0));
    const int inner = static_cast<int>(a.size(1));
    const int cols = static_cast<int>(b.size(1));
    SdkOut o = sdk_out({rows, cols}, self.options(), w);
    const int rc = (w == at::kDouble)
        ? ijrsdk_matmul_f64(a.data_ptr<double>(), b.data_ptr<double>(),
                            o.buffer.data_ptr<double>(), rows, inner, cols)
        : ijrsdk_matmul(a.data_ptr<float>(), b.data_ptr<float>(),
                        o.buffer.data_ptr<float>(), rows, inner, cols);
    TORCH_CHECK(rc == 0, "ijrsdk matmul failed: ", rc);
    count(kMatmul);
    return o.finish();
  }
  return to_device(at::mm(cpu_alias(self), cpu_alias(mat2)),
                   device_operand(self, mat2));
}

at::Tensor mv(const at::Tensor& self, const at::Tensor& vec) {
  if (sdk_ok(self, vec) && self.dim() == 2 && vec.dim() == 1 &&
      self.size(1) == vec.size(0) &&
      self.size(0) <= std::numeric_limits<int>::max()) {
    const at::ScalarType w = work_type(self.scalar_type());
    at::Tensor a = sdk_input(self, w);
    at::Tensor b = sdk_input(vec, w);
    const int rows = static_cast<int>(a.size(0));
    const int inner = static_cast<int>(a.size(1));
    SdkOut o = sdk_out({rows}, self.options(), w);
    const int rc = (w == at::kDouble)
        ? ijrsdk_matmul_f64(a.data_ptr<double>(), b.data_ptr<double>(),
                            o.buffer.data_ptr<double>(), rows, inner, 1)
        : ijrsdk_matmul(a.data_ptr<float>(), b.data_ptr<float>(),
                        o.buffer.data_ptr<float>(), rows, inner, 1);
    TORCH_CHECK(rc == 0, "ijrsdk matmul failed: ", rc);
    count(kMatmul);
    return o.finish();
  }
  return to_device(at::mv(cpu_alias(self), cpu_alias(vec)),
                   device_operand(self, vec));
}

at::Tensor log(const at::Tensor& self) {
  return unary_op(self, [](const at::Tensor& a) { return at::log(a); },
                  ijrsdk_log, ijrsdk_log_f64, kLog, kBulkLog);
}

at::Tensor abs(const at::Tensor& self) {
  return unary_op(self, [](const at::Tensor& a) { return at::abs(a); },
                  ijrsdk_abs, ijrsdk_abs_f64, kAbs, kBulkAbs);
}

at::Tensor tanh(const at::Tensor& self) {
  if (sdk_ok(self) && self.scalar_type() != at::kDouble) {
    return sdk_unary_f32(self, ijrsdk_tanh, kTanh, kBulkTanh);
  }
  return to_device(at::tanh(cpu_alias(self)), self);
}

at::Tensor sigmoid(const at::Tensor& self) {
  if (sdk_ok(self) && self.scalar_type() != at::kDouble) {
    return sdk_unary_f32(self, ijrsdk_sigmoid, kSigmoid, kBulkSigmoid);
  }
  return to_device(at::sigmoid(cpu_alias(self)), self);
}

at::Tensor maximum(const at::Tensor& self, const at::Tensor& other) {
  return binary_op(self, other,
                   [](const at::Tensor& a, const at::Tensor& b) {
                     return at::maximum(a, b);
                   },
                   ijrsdk_max, ijrsdk_max_f64, kMax, kBulkMax);
}

at::Tensor minimum(const at::Tensor& self, const at::Tensor& other) {
  return binary_op(self, other,
                   [](const at::Tensor& a, const at::Tensor& b) {
                     return at::minimum(a, b);
                   },
                   ijrsdk_min, ijrsdk_min_f64, kMin, kBulkMin);
}

at::Tensor clamp(const at::Tensor& self, const std::optional<at::Scalar>& min,
                 const std::optional<at::Scalar>& max) {
  const bool scalar_bounds =
      (!min || (!min->isComplex() && !min->isBoolean())) &&
      (!max || (!max->isComplex() && !max->isBoolean()));
  if (sdk_ok(self) && scalar_bounds) {
    // clamp is maximum then minimum against constant tensors; both are SDK
    // kernels on the device, so this stays one dispatcher entry with no cpu
    // detour.
    at::Tensor out = self;
    if (min.has_value()) {
      out = torch_ijrsdk::maximum(out,
                                 at::scalar_tensor(*min, self.options()));
    }
    if (max.has_value()) {
      out = torch_ijrsdk::minimum(out,
                                 at::scalar_tensor(*max, self.options()));
    }
    return out;
  }
  return to_device(at::clamp(cpu_alias(self), min, max), self);
}

// ------------------------------------------------ comparison / select

enum CmpKind { kCmpLt = 0, kCmpLe, kCmpGt, kCmpGe, kCmpEq, kCmpNe };

at::Tensor cmp_cpu(const at::Tensor& a, const at::Tensor& b, int kind) {
  switch (kind) {
    case kCmpLt: return at::lt(a, b);
    case kCmpLe: return at::le(a, b);
    case kCmpGt: return at::gt(a, b);
    case kCmpGe: return at::ge(a, b);
    case kCmpEq: return at::eq(a, b);
    default:     return at::ne(a, b);
  }
}

// Elementwise comparison on the device; the SDK writes 1.0/0.0 into a float
// buffer that is then read as the aten bool result.
at::Tensor cmp_tensor(const at::Tensor& a, const at::Tensor& b, int kind) {
  if (sdk_ok(a, b)) {
    const at::ScalarType w = work_type(a.scalar_type());
    if (w == at::kFloat || w == at::kDouble) {
      at::Tensor ac = sdk_input(a, w);
      at::Tensor bc = sdk_input(b, w);
      const auto shape = at::infer_size(ac.sizes(), bc.sizes());
      ac = ac.expand(shape).contiguous();
      bc = bc.expand(shape).contiguous();
      at::Tensor out = at::empty(shape, a.options().dtype(at::kBool));
      const int n = static_cast<int>(ac.numel());
      int rc;
      if (w == at::kDouble) {
        at::Tensor buf =
            at::empty(shape, at::TensorOptions().dtype(at::kDouble));
        rc = ijrsdk_cmp_f64(kind, ac.data_ptr<double>(),
                            bc.data_ptr<double>(), buf.data_ptr<double>(), n);
        cpu_alias(out).copy_(buf);
      } else {
        at::Tensor buf =
            at::empty(shape, at::TensorOptions().dtype(at::kFloat));
        rc = ijrsdk_cmp(kind, ac.data_ptr<float>(), bc.data_ptr<float>(),
                        buf.data_ptr<float>(), n);
        cpu_alias(out).copy_(buf);
      }
      TORCH_CHECK(rc == 0, "ijrsdk cmp failed: ", rc);
      count(kCmp);
      return out;
    }
  }
  return to_device(cmp_cpu(cpu_alias(a), cpu_alias(b), kind),
                   device_operand(a, b));
}

at::Tensor lt_tensor(const at::Tensor& self, const at::Tensor& other) {
  return cmp_tensor(self, other, kCmpLt);
}
at::Tensor le_tensor(const at::Tensor& self, const at::Tensor& other) {
  return cmp_tensor(self, other, kCmpLe);
}
at::Tensor gt_tensor(const at::Tensor& self, const at::Tensor& other) {
  return cmp_tensor(self, other, kCmpGt);
}
at::Tensor ge_tensor(const at::Tensor& self, const at::Tensor& other) {
  return cmp_tensor(self, other, kCmpGe);
}
at::Tensor eq_tensor(const at::Tensor& self, const at::Tensor& other) {
  return cmp_tensor(self, other, kCmpEq);
}
at::Tensor ne_tensor(const at::Tensor& self, const at::Tensor& other) {
  return cmp_tensor(self, other, kCmpNe);
}

at::Tensor where_self(const at::Tensor& cond, const at::Tensor& a,
                      const at::Tensor& b) {
  if (cond.device().type() == kDeviceType &&
      cond.scalar_type() == at::kBool && sdk_ok(a, b)) {
    const at::ScalarType w = work_type(a.scalar_type());
    if (w == at::kFloat || w == at::kDouble) {
      at::Tensor ac = sdk_input(a, w);
      at::Tensor bc = sdk_input(b, w);
      const auto shape = at::infer_size(ac.sizes(), bc.sizes());
      ac = ac.expand(shape).contiguous();
      bc = bc.expand(shape).contiguous();
      SdkOut o = sdk_out(shape, a.options(), w);
      const int n = static_cast<int>(ac.numel());
      int rc;
      // the condition as a 0/1 buffer, broadcast to the result shape
      if (w == at::kDouble) {
        at::Tensor cf =
            cpu_alias(cond).to(at::kDouble).expand(shape).contiguous();
        rc = ijrsdk_select_f64(cf.data_ptr<double>(), ac.data_ptr<double>(),
                               bc.data_ptr<double>(),
                               o.buffer.data_ptr<double>(), n);
      } else {
        at::Tensor cf =
            cpu_alias(cond).to(at::kFloat).expand(shape).contiguous();
        rc = ijrsdk_select(cf.data_ptr<float>(), ac.data_ptr<float>(),
                           bc.data_ptr<float>(), o.buffer.data_ptr<float>(),
                           n);
      }
      TORCH_CHECK(rc == 0, "ijrsdk select failed: ", rc);
      count(kSelect);
      return o.finish();
    }
  }
  return to_device(at::where(cpu_alias(cond), cpu_alias(a), cpu_alias(b)),
                   device_operand(a, b));
}

at::Tensor where_scalar_self(const at::Tensor& cond, const at::Scalar& self,
                             const at::Tensor& other) {
  return where_self(cond, at::scalar_tensor(self, other.options()), other);
}

at::Tensor where_scalar_other(const at::Tensor& cond, const at::Tensor& self,
                             const at::Scalar& other) {
  return where_self(cond, self, at::scalar_tensor(other, self.options()));
}

// ------------------------------------------- log-softmax / nll_loss

// The same tensor with `dim` moved to the last position (a view when it is
// already there) and back - the SDK log-softmax kernel works on rows x cols.
static at::Tensor to_last_dim(const at::Tensor& t, int64_t dim) {
  const int64_t d = dim < 0 ? dim + t.dim() : dim;
  return d == t.dim() - 1 ? t : t.movedim(d, -1);
}

static at::Tensor from_last_dim(const at::Tensor& t, int64_t dim) {
  const int64_t d = dim < 0 ? dim + t.dim() : dim;
  return d == t.dim() - 1 ? t : t.movedim(-1, d);
}

at::Tensor _log_softmax(const at::Tensor& self, int64_t dim,
                        bool half_to_float) {
  const at::ScalarType w = work_type(self.scalar_type());
  if (!half_to_float && sdk_ok(self) && self.dim() >= 1 &&
      self.numel() > 0 &&
      self.numel() <= std::numeric_limits<int>::max() &&
      (w == at::kFloat || w == at::kDouble)) {
    at::Tensor in = sdk_input(self, w);
    at::Tensor src = to_last_dim(in, dim).contiguous();
    const int cols = static_cast<int>(src.size(-1));
    if (cols > 0) {
      const int rows = static_cast<int>(src.numel() / cols);
      SdkOut o = sdk_out(src.sizes(), self.options(), w);
      const int rc = w == at::kDouble
          ? ijrsdk_log_softmax_f64(src.data_ptr<double>(),
                                   o.buffer.data_ptr<double>(), rows, cols)
          : ijrsdk_log_softmax(src.data_ptr<float>(),
                               o.buffer.data_ptr<float>(), rows, cols);
      TORCH_CHECK(rc == 0, "ijrsdk log_softmax failed: ", rc);
      count(kLogSoftmax);
      return from_last_dim(o.finish(), dim);
    }
  }
  return to_device(at::_log_softmax(cpu_alias(self), dim, half_to_float), self);
}

at::Tensor _log_softmax_backward_data(const at::Tensor& grad_output,
                                     const at::Tensor& output, int64_t dim,
                                     at::ScalarType input_dtype) {
  const at::ScalarType w = work_type(grad_output.scalar_type());
  if (sdk_ok(grad_output) && sdk_ok(output) &&
      grad_output.scalar_type() == output.scalar_type() &&
      grad_output.dim() >= 1 && grad_output.numel() > 0 &&
      grad_output.numel() <= std::numeric_limits<int>::max() &&
      (w == at::kFloat || w == at::kDouble)) {
    at::Tensor g = to_last_dim(sdk_input(grad_output, w), dim).contiguous();
    at::Tensor y = to_last_dim(sdk_input(output, w), dim).contiguous();
    const int cols = static_cast<int>(g.size(-1));
    if (cols > 0 && g.sizes() == y.sizes()) {
      const int rows = static_cast<int>(g.numel() / cols);
      SdkOut o = sdk_out(g.sizes(), grad_output.options(), w);
      const int rc = w == at::kDouble
          ? ijrsdk_log_softmax_backward_f64(
                g.data_ptr<double>(), y.data_ptr<double>(),
                o.buffer.data_ptr<double>(), rows, cols)
          : ijrsdk_log_softmax_backward(
                g.data_ptr<float>(), y.data_ptr<float>(),
                o.buffer.data_ptr<float>(), rows, cols);
      TORCH_CHECK(rc == 0, "ijrsdk log_softmax backward failed: ", rc);
      count(kLogSoftmaxBwd);
      return from_last_dim(o.finish(), dim);
    }
  }
  return to_device(
      at::_log_softmax_backward_data(cpu_alias(grad_output),
                                     cpu_alias(output), dim, input_dtype),
      grad_output);
}

// The class of every row, as a device float tensor, and the count of rows
// that are not ignore_index.  `in_range` is false when a counted row's class
// is outside [0, cols) - the caller then falls back so ATen can raise.
static at::Tensor target_as_float(const at::Tensor& target,
                                 const at::Tensor& like, int64_t ignore_index,
                                 int cols, int64_t& valid, bool& in_range) {
  at::Tensor idx = cpu_alias(target).contiguous();
  const int64_t* p = idx.data_ptr<int64_t>();
  valid = 0;
  in_range = true;
  for (int64_t i = 0; i < idx.numel(); ++i) {
    if (p[i] == ignore_index) continue;
    ++valid;
    if (p[i] < 0 || p[i] >= cols) in_range = false;
  }
  at::Tensor out = at::empty({idx.numel()}, like.options());
  cpu_alias(out).copy_(idx.to(at::kFloat));
  return out;
}

// defined below this block
at::Tensor sum(const at::Tensor& self, std::optional<at::ScalarType> dtype);
at::Tensor mul_scalar(const at::Tensor& self, const at::Scalar& other);

// The native nll_loss of a 2-D [rows, classes] input and a 1-D target.
// Returns nothing when the configuration is not supported (the caller then
// runs the cpu kernel).  weight may be undefined (the common case) or a
// [classes] float tensor.
static std::optional<std::tuple<at::Tensor, at::Tensor>> nll_forward_native(
    const at::Tensor& self, const at::Tensor& target,
    const std::optional<at::Tensor>& weight, int64_t reduction,
    int64_t ignore_index) {
  // half computes in f32, like the other kernels
  if (self.scalar_type() == at::kHalf ||
      self.scalar_type() == at::kBFloat16) {
    std::optional<at::Tensor> w32;
    if (weight.has_value() && weight->defined()) {
      w32 = weight->to(at::kFloat);
    }
    auto r = nll_forward_native(self.to(at::kFloat), target, w32, reduction,
                               ignore_index);
    if (!r) return std::nullopt;
    return std::make_tuple(std::get<0>(*r).to(self.scalar_type()),
                           std::get<1>(*r).to(self.scalar_type()));
  }
  const bool reduction_ok = reduction == 0 || reduction == 1 || reduction == 2;
  const bool has_weight = weight.has_value() && weight->defined();
  if (!(target.defined() && reduction_ok &&
        self.device().type() == kDeviceType &&
        (self.scalar_type() == at::kFloat ||
         self.scalar_type() == at::kDouble) && self.dim() == 2 &&
        self.size(1) > 0 && self.numel() <= std::numeric_limits<int>::max() &&
        target.device().type() == kDeviceType &&
        target.scalar_type() == at::kLong && target.dim() == 1 &&
        target.size(0) == self.size(0))) {
    return std::nullopt;
  }
  if (has_weight &&
      !(weight->device().type() == kDeviceType &&
        weight->scalar_type() == self.scalar_type() && weight->dim() == 1 &&
        weight->size(0) == self.size(1))) {
    return std::nullopt;
  }
  const int rows = static_cast<int>(self.size(0));
  const int cols = static_cast<int>(self.size(1));
  const at::ScalarType w = self.scalar_type();
  int64_t valid = 0;
  bool in_range = true;
  at::Tensor idxf = target_as_float(target, self, ignore_index, cols, valid,
                                   in_range);
  // an out-of-range class is ATen's error to raise; mean of nothing is nan
  if (!in_range || (reduction == 1 && valid == 0)) return std::nullopt;

  // ignored / out-of-range rows gather class 0 and are masked below
  at::Tensor idx = cpu_alias(target).contiguous();
  at::Tensor safe = idx.clone();
  int64_t* sp = safe.data_ptr<int64_t>();
  for (int i = 0; i < rows; ++i) {
    if (sp[i] == ignore_index || sp[i] < 0 || sp[i] >= cols) sp[i] = 0;
  }
  at::Tensor in = sdk_input(self, w);
  at::Tensor picked = at::empty({rows}, self.options());
  int rc = w == at::kDouble
      ? ijrsdk_gather1_f64(in.data_ptr<double>(), sp,
                           picked.data_ptr<double>(), rows, cols)
      : ijrsdk_gather1(in.data_ptr<float>(), sp, picked.data_ptr<float>(),
                       rows, cols);
  TORCH_CHECK(rc == 0, "ijrsdk gather failed: ", rc);
  count(kGather);

  at::Tensor ignore_t = at::scalar_tensor(ignore_index, self.options());
  at::Tensor valid_mask = cmp_tensor(idxf, ignore_t, kCmpNe);
  // the per-row weight, zero for ignored rows (ones when no weight is given)
  at::Tensor wg;
  if (has_weight) {
    at::Tensor wsrc = sdk_input(*weight, w);
    at::Tensor wraw = at::empty({rows}, self.options());
    rc = w == at::kDouble
        ? ijrsdk_gather_vec_f64(wsrc.data_ptr<double>(), sp,
                                wraw.data_ptr<double>(), rows, cols)
        : ijrsdk_gather_vec(wsrc.data_ptr<float>(), sp,
                            wraw.data_ptr<float>(), rows, cols);
    TORCH_CHECK(rc == 0, "ijrsdk gather_vec failed: ", rc);
    wg = where_self(valid_mask, wraw, at::zeros_like(wraw));
  } else {
    wg = where_self(valid_mask, at::ones_like(idxf), at::zeros_like(idxf));
  }
  at::Tensor term = mul_tensor(torch_ijrsdk::neg(picked), wg);

  at::Tensor total = at::empty({}, self.options());
  at::Tensor out;
  if (reduction == 0) {
    out = term;
    cpu_alias(total).fill_(0.0);
  } else {
    at::Tensor s = torch_ijrsdk::sum(term, std::nullopt);
    at::Tensor tw = torch_ijrsdk::sum(wg, std::nullopt);
    out = reduction == 2 ? s : div_tensor(s, tw);
    cpu_alias(total).fill_(cpu_alias(tw).item<double>());
  }
  return std::make_tuple(out, total);
}

static std::optional<at::Tensor> nll_backward_native(
    const at::Tensor& grad_output, const at::Tensor& self,
    const at::Tensor& target, const std::optional<at::Tensor>& weight,
    int64_t reduction, int64_t ignore_index,
    const at::Tensor& total_weight) {
  // half computes in f32, like the other kernels
  if (self.scalar_type() == at::kHalf ||
      self.scalar_type() == at::kBFloat16) {
    std::optional<at::Tensor> w32;
    if (weight.has_value() && weight->defined()) {
      w32 = weight->to(at::kFloat);
    }
    auto g = nll_backward_native(
        grad_output.to(at::kFloat), self.to(at::kFloat), target, w32,
        reduction, ignore_index, total_weight.to(at::kFloat));
    if (!g) return std::nullopt;
    return g->to(self.scalar_type());
  }
  const bool reduction_ok = reduction == 0 || reduction == 1 || reduction == 2;
  const bool has_weight = weight.has_value() && weight->defined();
  if (!(target.defined() && reduction_ok &&
        self.device().type() == kDeviceType &&
        (self.scalar_type() == at::kFloat ||
         self.scalar_type() == at::kDouble) && self.dim() == 2 &&
        self.size(1) > 0 && self.numel() <= std::numeric_limits<int>::max() &&
        target.device().type() == kDeviceType &&
        target.scalar_type() == at::kLong && target.dim() == 1 &&
        target.size(0) == self.size(0) &&
        grad_output.device().type() == kDeviceType &&
        grad_output.scalar_type() == self.scalar_type() &&
        total_weight.device().type() == kDeviceType)) {
    return std::nullopt;
  }
  if (has_weight &&
      !(weight->device().type() == kDeviceType &&
        weight->scalar_type() == self.scalar_type() && weight->dim() == 1 &&
        weight->size(0) == self.size(1))) {
    return std::nullopt;
  }
  const int rows = static_cast<int>(self.size(0));
  const int cols = static_cast<int>(self.size(1));
  const at::ScalarType w = self.scalar_type();
  int64_t valid = 0;
  bool in_range = true;
  at::Tensor idxf = target_as_float(target, self, ignore_index, cols, valid,
                                   in_range);
  const double tw = cpu_alias(total_weight).item<double>();
  if (!in_range || (reduction == 1 && tw == 0.0)) return std::nullopt;

  at::Tensor ignore_t = at::scalar_tensor(ignore_index, self.options());
  at::Tensor valid_mask = cmp_tensor(idxf, ignore_t, kCmpNe);
  at::Tensor wg;
  if (has_weight) {
    at::Tensor idx = cpu_alias(target).contiguous();
    at::Tensor safe = idx.clone();
    int64_t* sp = safe.data_ptr<int64_t>();
    for (int i = 0; i < rows; ++i) {
      if (sp[i] == ignore_index || sp[i] < 0 || sp[i] >= cols) sp[i] = 0;
    }
    at::Tensor wsrc = sdk_input(*weight, w);
    at::Tensor wraw = at::empty({rows}, self.options());
    const int rc = w == at::kDouble
        ? ijrsdk_gather_vec_f64(wsrc.data_ptr<double>(), sp,
                                wraw.data_ptr<double>(), rows, cols)
        : ijrsdk_gather_vec(wsrc.data_ptr<float>(), sp,
                            wraw.data_ptr<float>(), rows, cols);
    TORCH_CHECK(rc == 0, "ijrsdk gather_vec failed: ", rc);
    wg = where_self(valid_mask, wraw, at::zeros_like(wraw));
  } else {
    wg = where_self(valid_mask, at::ones_like(idxf), at::zeros_like(idxf));
  }

  // ignored rows get class -1, so the one-hot matches nothing
  at::Tensor tf = where_self(valid_mask, idxf, at::full_like(idxf, -1.0));
  at::Tensor classes = at::arange(self.size(1), self.options());
  at::Tensor onehot = cmp_tensor(tf.unsqueeze(1), classes.unsqueeze(0),
                                kCmpEq);
  at::Tensor rowscale;
  if (reduction == 0) {
    at::Tensor g = where_self(valid_mask, torch_ijrsdk::neg(grad_output),
                              at::zeros_like(grad_output));
    rowscale = mul_tensor(g, wg).unsqueeze(1);
  } else {
    const double go = cpu_alias(grad_output).item<double>();
    const double scale = reduction == 1 ? -go / tw : -go;
    rowscale = mul_scalar(wg, at::Scalar(scale)).unsqueeze(1);
  }
  return where_self(onehot, rowscale, at::zeros_like(self));
}

std::tuple<at::Tensor, at::Tensor> nll_loss_forward(
    const at::Tensor& self, const at::Tensor& target,
    const std::optional<at::Tensor>& weight, int64_t reduction,
    int64_t ignore_index) {
  if (auto r = nll_forward_native(self, target, weight, reduction,
                                 ignore_index)) {
    return *r;
  }
  at::Tensor t = target.defined() ? cpu_alias(target) : at::Tensor();
  std::optional<at::Tensor> w;
  if (weight && weight->defined()) w = cpu_alias(*weight);
  auto r = at::nll_loss_forward(cpu_alias(self), t, w, reduction,
                               ignore_index);
  return {to_device(std::get<0>(r), self), to_device(std::get<1>(r), self)};
}

at::Tensor nll_loss_backward(const at::Tensor& grad_output,
                             const at::Tensor& self,
                             const at::Tensor& target,
                             const std::optional<at::Tensor>& weight,
                             int64_t reduction, int64_t ignore_index,
                             const at::Tensor& total_weight) {
  if (auto g = nll_backward_native(grad_output, self, target, weight,
                                  reduction, ignore_index, total_weight)) {
    return *g;
  }
  at::Tensor t = target.defined() ? cpu_alias(target) : at::Tensor();
  std::optional<at::Tensor> w;
  if (weight && weight->defined()) w = cpu_alias(*weight);
  return to_device(at::nll_loss_backward(cpu_alias(grad_output),
                                         cpu_alias(self), t, w, reduction,
                                         ignore_index,
                                         cpu_alias(total_weight)),
                   self);
}

// The 4-D form flattens [N, C, H, W] to [N*H*W, C] and reuses the 2-D kernels.
std::tuple<at::Tensor, at::Tensor> nll_loss2d_forward(
    const at::Tensor& self, const at::Tensor& target,
    const std::optional<at::Tensor>& weight, int64_t reduction,
    int64_t ignore_index) {
  if (self.device().type() == kDeviceType && self.dim() == 4 &&
      target.defined() && target.dim() == 3 &&
      self.numel() <= std::numeric_limits<int>::max()) {
    const int64_t n = self.size(0), c = self.size(1);
    const int64_t h = self.size(2), width = self.size(3);
    at::Tensor inp = self.permute({0, 2, 3, 1}).reshape({n * h * width, c});
    at::Tensor tgt = target.reshape({n * h * width});
    if (auto r = nll_forward_native(inp, tgt, weight, reduction,
                                   ignore_index)) {
      at::Tensor out = std::get<0>(*r);
      if (reduction == 0) out = out.reshape({n, h, width});
      return {out, std::get<1>(*r)};
    }
  }
  at::Tensor t = target.defined() ? cpu_alias(target) : at::Tensor();
  std::optional<at::Tensor> w;
  if (weight && weight->defined()) w = cpu_alias(*weight);
  auto r = at::nll_loss2d_forward(cpu_alias(self), t, w, reduction,
                                 ignore_index);
  return {to_device(std::get<0>(r), self), to_device(std::get<1>(r), self)};
}

at::Tensor nll_loss2d_backward(const at::Tensor& grad_output,
                               const at::Tensor& self,
                               const at::Tensor& target,
                               const std::optional<at::Tensor>& weight,
                               int64_t reduction, int64_t ignore_index,
                               const at::Tensor& total_weight) {
  if (self.device().type() == kDeviceType && self.dim() == 4 &&
      target.defined() && target.dim() == 3 &&
      self.numel() <= std::numeric_limits<int>::max()) {
    const int64_t n = self.size(0), c = self.size(1);
    const int64_t h = self.size(2), width = self.size(3);
    at::Tensor inp = self.permute({0, 2, 3, 1}).reshape({n * h * width, c});
    at::Tensor tgt = target.reshape({n * h * width});
    // reduction "none" hands the grad back as [N, H, W]
    at::Tensor go = reduction == 0 ? grad_output.reshape({n * h * width})
                                  : grad_output;
    if (auto g = nll_backward_native(go, inp, tgt, weight, reduction,
                                    ignore_index, total_weight)) {
      return g->reshape({n, h, width, c}).permute({0, 3, 1, 2});
    }
  }
  at::Tensor t = target.defined() ? cpu_alias(target) : at::Tensor();
  std::optional<at::Tensor> w;
  if (weight && weight->defined()) w = cpu_alias(*weight);
  return to_device(at::nll_loss2d_backward(cpu_alias(grad_output),
                                          cpu_alias(self), t, w, reduction,
                                          ignore_index,
                                          cpu_alias(total_weight)),
                   self);
}

at::Tensor sum(const at::Tensor& self, std::optional<at::ScalarType> dtype) {
  if (sdk_ok(self) && (!dtype.has_value() || *dtype == self.scalar_type()) &&
      self.numel() > 0) {
    const at::ScalarType w = work_type(self.scalar_type());
    at::Tensor in = sdk_input(self, w);
    at::Tensor out = at::empty({}, self.options());
    at::Tensor oc = cpu_alias(out);
    const int n = static_cast<int>(in.numel());
    if (w == at::kDouble) {
      const int rc = ijrsdk_bulk_f64(kBulkSum, in.data_ptr<double>(),
                                    nullptr, oc.data_ptr<double>(), n);
      TORCH_CHECK(rc == 0, "ijrsdk sum failed: ", rc);
    } else {
      // the bulk entry writes float32; the result may be a half scalar
      at::Tensor tmp = at::empty({}, at::TensorOptions().dtype(at::kFloat));
      const int rc = ijrsdk_bulk(kBulkSum, in.data_ptr<float>(), nullptr,
                                 tmp.data_ptr<float>(), n);
      TORCH_CHECK(rc == 0, "ijrsdk sum failed: ", rc);
      oc.fill_(tmp.item<float>());
    }
    count(kSum);
    return out;
  }
  return to_device(at::sum(cpu_alias(self), dtype), self);
}

at::Tensor _softmax(const at::Tensor& self, int64_t dim, bool half_to_float) {
  if (!half_to_float && sdk_ok(self) && self.dim() == 1 &&
      (dim == 0 || dim == -1) && self.numel() > 0) {
    const at::ScalarType w = work_type(self.scalar_type());
    at::Tensor in = sdk_input(self, w);
    SdkOut o = sdk_out(in.sizes(), self.options(), w);
    const int n = static_cast<int>(in.numel());
    const int rc = (w == at::kDouble)
        ? ijrsdk_softmax_f64(in.data_ptr<double>(),
                             o.buffer.data_ptr<double>(), n)
        : ijrsdk_softmax(in.data_ptr<float>(), o.buffer.data_ptr<float>(), n);
    TORCH_CHECK(rc == 0, "ijrsdk softmax failed: ", rc);
    count(kSoftmax);
    return o.finish();
  }
  return to_device(at::_softmax(cpu_alias(self), dim, half_to_float), self);
}

at::Tensor dot(const at::Tensor& self, const at::Tensor& other) {
  if (sdk_ok(self, other) && self.dim() == 1 && other.dim() == 1 &&
      self.numel() == other.numel() && self.numel() > 0) {
    const at::ScalarType w = work_type(self.scalar_type());
    at::Tensor a = sdk_input(self, w);
    at::Tensor b = sdk_input(other, w);
    at::Tensor out = at::empty({}, self.options());
    at::Tensor oc = cpu_alias(out);
    const int n = static_cast<int>(a.numel());
    if (w == at::kDouble) {
      const int rc = ijrsdk_bulk_f64(kBulkDot, a.data_ptr<double>(),
                                    b.data_ptr<double>(),
                                    oc.data_ptr<double>(), n);
      TORCH_CHECK(rc == 0, "ijrsdk dot failed: ", rc);
    } else {
      at::Tensor tmp = at::empty({}, at::TensorOptions().dtype(at::kFloat));
      const int rc = ijrsdk_bulk(kBulkDot, a.data_ptr<float>(),
                                 b.data_ptr<float>(), tmp.data_ptr<float>(),
                                 n);
      TORCH_CHECK(rc == 0, "ijrsdk dot failed: ", rc);
      oc.fill_(tmp.item<float>());
    }
    count(kDot);
    return out;
  }
  return to_device(at::dot(cpu_alias(self), cpu_alias(other)), self);
}

at::Tensor mul_scalar(const at::Tensor& self, const at::Scalar& other) {
  if (sdk_ok(self) && !other.isComplex() && !other.isBoolean()) {
    const at::ScalarType w = work_type(self.scalar_type());
    at::Tensor in = sdk_input(self, w);
    SdkOut o = sdk_out(in.sizes(), self.options(), w);
    const int n = static_cast<int>(in.numel());
    const double s = other.toDouble();
    const int rc = (w == at::kDouble)
        ? ijrsdk_scale_f64(in.data_ptr<double>(),
                           o.buffer.data_ptr<double>(), n, s)
        : ijrsdk_scale(in.data_ptr<float>(), o.buffer.data_ptr<float>(), n,
                       static_cast<float>(s));
    TORCH_CHECK(rc == 0, "ijrsdk scale failed: ", rc);
    count(kScale);
    return o.finish();
  }
  return to_device(at::mul(cpu_alias(self), other), self);
}

// ------------------------------------------------ in-place (optimizer) ops
// The in-place kernels write the SDK result straight back into `self`'s
// memory, so an optimizer step never leaves the device.  They only take the
// native path for a contiguous f32/f64 self (the C ABI writes into that
// storage); half needs a conversion back and stays on the fallback.

// self = op(self, other) elementwise, with other broadcast to self's shape.
// `round` (a bulk kind) optionally rounds the quotient in the same buffer -
// that is what div_ with a rounding mode needs.
static bool inplace_bulk(const at::Tensor& self, const at::Tensor& other,
                         int bulk, int round = -1) {
  if (!sdk_ok(self) || !self.is_contiguous()) return false;
  // a python number arrives as a 0-dim cpu tensor: promote it to a device
  // constant so the kernel still runs (add_(eps) in Adam does exactly this)
  if (other.device().type() != kDeviceType) {
    if (other.device().type() == at::kCPU && other.numel() == 1) {
      return inplace_bulk(self, at::full_like(self, other.item()), bulk,
                         round);
    }
    return false;
  }
  if (!sdk_ok(self, other)) return false;
  const at::ScalarType w = work_type(self.scalar_type());
  at::Tensor oc = sdk_input(other, w).expand(self.sizes()).contiguous();
  const int n = static_cast<int>(self.numel());
  if (w != self.scalar_type()) {
    // half: compute in f32 into a temporary and convert the result back
    at::Tensor a32 = sdk_input(self, w);
    at::Tensor tmp = at::empty(self.sizes(), self.options().dtype(w));
    int rc = ijrsdk_bulk(bulk, a32.data_ptr<float>(),
                         oc.data_ptr<float>(), tmp.data_ptr<float>(), n);
    TORCH_CHECK(rc == 0, "ijrsdk in-place kernel failed: ", rc);
    if (round >= 0) {
      rc = ijrsdk_bulk(round, tmp.data_ptr<float>(), nullptr,
                       tmp.data_ptr<float>(), n);
      TORCH_CHECK(rc == 0, "ijrsdk in-place rounding failed: ", rc);
    }
    cpu_alias(self).copy_(tmp);
    return true;
  }
  at::Tensor sc = cpu_alias(self);
  int rc = w == at::kDouble
      ? ijrsdk_bulk_f64(bulk, sc.data_ptr<double>(), oc.data_ptr<double>(),
                        sc.data_ptr<double>(), n)
      : ijrsdk_bulk(bulk, sc.data_ptr<float>(), oc.data_ptr<float>(),
                    sc.data_ptr<float>(), n);
  TORCH_CHECK(rc == 0, "ijrsdk in-place kernel failed: ", rc);
  if (round >= 0) {
    rc = w == at::kDouble
        ? ijrsdk_bulk_f64(round, sc.data_ptr<double>(), nullptr,
                          sc.data_ptr<double>(), n)
        : ijrsdk_bulk(round, sc.data_ptr<float>(), nullptr,
                      sc.data_ptr<float>(), n);
    TORCH_CHECK(rc == 0, "ijrsdk in-place rounding failed: ", rc);
  }
  return true;
}

// self = self * s, in place (the mul_.Scalar / div_.Scalar kernel).
static bool inplace_scale(const at::Tensor& self, double s) {
  if (!sdk_ok(self) || !self.is_contiguous()) return false;
  const at::ScalarType w = work_type(self.scalar_type());
  const int n = static_cast<int>(self.numel());
  if (w != self.scalar_type()) {
    // half: scale the f32 copy and convert it back
    at::Tensor a32 = sdk_input(self, w);
    at::Tensor tmp = at::empty(self.sizes(), self.options().dtype(w));
    const int rc = ijrsdk_scale(a32.data_ptr<float>(), tmp.data_ptr<float>(),
                               n, static_cast<float>(s));
    TORCH_CHECK(rc == 0, "ijrsdk scale failed: ", rc);
    cpu_alias(self).copy_(tmp);
    return true;
  }
  at::Tensor sc = cpu_alias(self);
  const int rc = w == at::kDouble
      ? ijrsdk_scale_f64(sc.data_ptr<double>(), sc.data_ptr<double>(), n, s)
      : ijrsdk_scale(sc.data_ptr<float>(), sc.data_ptr<float>(), n,
                     static_cast<float>(s));
  TORCH_CHECK(rc == 0, "ijrsdk scale failed: ", rc);
  return true;
}

at::Tensor& add_inplace(at::Tensor& self, const at::Tensor& other,
                       const at::Scalar& alpha) {
  if (!alpha.isComplex() && !alpha.isBoolean()) {
    at::Tensor o = other;
    if (alpha.toDouble() != 1.0) o = mul_scalar(other, alpha);
    if (inplace_bulk(self, o, kBulkAdd)) {
      count(kAddInplace);
      return self;
    }
  }
  cpu_alias(self).copy_(at::add(cpu_alias(self), cpu_alias(other), alpha));
  return self;
}

at::Tensor& add_scalar_inplace(at::Tensor& self, const at::Scalar& other,
                             const at::Scalar& alpha) {
  if (sdk_ok(self) && self.is_contiguous() && !other.isComplex() &&
      !alpha.isComplex()) {
    at::Tensor full = at::full_like(self, other);
    if (!alpha.isBoolean() && alpha.toDouble() != 1.0) {
      full = mul_scalar(full, alpha);
    }
    if (inplace_bulk(self, full, kBulkAdd)) {
      count(kAddInplace);
      return self;
    }
  }
  cpu_alias(self).copy_(at::add(cpu_alias(self), other, alpha));
  return self;
}

at::Tensor& mul_inplace(at::Tensor& self, const at::Tensor& other) {
  if (inplace_bulk(self, other, kBulkMul)) {
    count(kMulInplace);
    return self;
  }
  cpu_alias(self).copy_(at::mul(cpu_alias(self), cpu_alias(other)));
  return self;
}

at::Tensor& mul_scalar_inplace(at::Tensor& self, const at::Scalar& other) {
  if (!other.isComplex() && !other.isBoolean() &&
      inplace_scale(self, other.toDouble())) {
    count(kMulInplace);
    return self;
  }
  cpu_alias(self).copy_(at::mul(cpu_alias(self), other));
  return self;
}

at::Tensor& div_inplace(at::Tensor& self, const at::Tensor& other) {
  if (inplace_bulk(self, other, kBulkDiv)) {
    count(kDivInplace);
    return self;
  }
  cpu_alias(self).copy_(at::div(cpu_alias(self), cpu_alias(other)));
  return self;
}

at::Tensor& div_scalar_inplace(at::Tensor& self, const at::Scalar& other) {
  if (!other.isComplex() && !other.isBoolean() && other.toDouble() != 0.0 &&
      inplace_scale(self, 1.0 / other.toDouble())) {
    count(kDivInplace);
    return self;
  }
  cpu_alias(self).copy_(at::div(cpu_alias(self), other));
  return self;
}

at::Tensor& addcmul_inplace(at::Tensor& self, const at::Tensor& t1,
                           const at::Tensor& t2, const at::Scalar& value) {
  if (sdk_ok(self, t1) && sdk_ok(self, t2) && self.is_contiguous()) {
    at::Tensor tmp = mul_tensor(t1, t2);
    if (!value.isComplex() && value.toDouble() != 1.0) {
      tmp = mul_scalar(tmp, value);
    }
    if (inplace_bulk(self, tmp, kBulkAdd)) {
      count(kAddcmul);
      return self;
    }
  }
  cpu_alias(self).copy_(
      at::addcmul(cpu_alias(self), cpu_alias(t1), cpu_alias(t2), value));
  return self;
}

at::Tensor& addcdiv_inplace(at::Tensor& self, const at::Tensor& t1,
                           const at::Tensor& t2, const at::Scalar& value) {
  if (sdk_ok(self, t1) && sdk_ok(self, t2) && self.is_contiguous()) {
    at::Tensor tmp = div_tensor(t1, t2);
    if (!value.isComplex() && value.toDouble() != 1.0) {
      tmp = mul_scalar(tmp, value);
    }
    if (inplace_bulk(self, tmp, kBulkAdd)) {
      count(kAddcdiv);
      return self;
    }
  }
  cpu_alias(self).copy_(
      at::addcdiv(cpu_alias(self), cpu_alias(t1), cpu_alias(t2), value));
  return self;
}

at::Tensor& lerp_inplace(at::Tensor& self, const at::Tensor& end,
                        const at::Tensor& weight) {
  if (sdk_ok(self, end) && sdk_ok(self, weight) && self.is_contiguous()) {
    at::Tensor d = mul_tensor(sub_tensor(end, self, at::Scalar(1)), weight);
    if (inplace_bulk(self, d, kBulkAdd)) {
      count(kLerp);
      return self;
    }
  }
  cpu_alias(self).copy_(
      at::lerp(cpu_alias(self), cpu_alias(end), cpu_alias(weight)));
  return self;
}

at::Tensor& lerp_scalar_inplace(at::Tensor& self, const at::Tensor& end,
                              const at::Scalar& weight) {
  if (sdk_ok(self, end) && self.is_contiguous() && !weight.isComplex()) {
    at::Tensor d = mul_scalar(sub_tensor(end, self, at::Scalar(1)), weight);
    if (inplace_bulk(self, d, kBulkAdd)) {
      count(kLerp);
      return self;
    }
  }
  cpu_alias(self).copy_(
      at::lerp(cpu_alias(self), cpu_alias(end), weight));
  return self;
}

// relu backward: grad * (self > threshold), from the comparison and select
// kernels.
at::Tensor threshold_backward(const at::Tensor& grad_output,
                              const at::Tensor& self,
                              const at::Scalar& threshold) {
  if (sdk_ok(self) && sdk_ok(grad_output) &&
      self.scalar_type() == grad_output.scalar_type()) {
    at::Tensor thr = at::scalar_tensor(threshold, self.options());
    at::Tensor mask = cmp_tensor(self, thr, kCmpGt);
    count(kThresholdBwd);
    return where_self(mask, grad_output, at::zeros_like(grad_output));
  }
  return to_device(at::threshold_backward(cpu_alias(grad_output),
                                          cpu_alias(self), threshold),
                   self);
}

at::Tensor& threshold_backward_grad_input(const at::Tensor& grad_output,
                                         const at::Tensor& self,
                                         const at::Scalar& threshold,
                                         at::Tensor& grad_input) {
  grad_input.copy_(torch_ijrsdk::threshold_backward(grad_output, self, threshold));
  return grad_input;
}

// div_ with a rounding mode: divide natively, then round the quotient in the
// same buffer with the SDK's floor/trunc kernel.
at::Tensor& div_inplace_mode(at::Tensor& self, const at::Tensor& other,
                            std::optional<c10::string_view> mode) {
  if (!mode.has_value()) return div_inplace(self, other);
  const bool floor = *mode == "floor";
  if ((floor || *mode == "trunc") &&
      inplace_bulk(self, other, kBulkDiv,
                   floor ? kBulkFloor : kBulkTrunc)) {
    count(kDivInplace);
    return self;
  }
  cpu_alias(self).copy_(at::div(cpu_alias(self), cpu_alias(other), mode));
  return self;
}

at::Tensor& div_scalar_inplace_mode(
    at::Tensor& self, const at::Scalar& other,
    std::optional<c10::string_view> mode) {
  if (!mode.has_value()) return div_scalar_inplace(self, other);
  const bool floor = *mode == "floor";
  if ((floor || *mode == "trunc") && !other.isComplex() &&
      !other.isBoolean() && sdk_ok(self) && self.is_contiguous()) {
    // a constant denominator, so div-by-zero gives inf/nan like ATen
    at::Tensor den = at::full_like(self, other);
    if (inplace_bulk(self, den, kBulkDiv,
                     floor ? kBulkFloor : kBulkTrunc)) {
      count(kDivInplace);
      return self;
    }
  }
  cpu_alias(self).copy_(at::div(cpu_alias(self), other, mode));
  return self;
}

// Registration runs when the extension shared object is loaded.  The
// allocator registry and the guard registry live inside libtorch, so this is
// safe regardless of static-init order between this .so and libtorch.
struct IjrRegistration {
  IjrRegistration() {
    c10::SetAllocator(kDeviceType, &g_allocator);
    at::RegisterPrivateUse1HooksInterface(&g_hooks);
  }
};

IjrRegistration g_registration;

}  // namespace
}  // namespace torch_ijrsdk

C10_REGISTER_GUARD_IMPL(PrivateUse1, torch_ijrsdk::IjrDeviceGuardImpl);

TORCH_LIBRARY_IMPL(aten, PrivateUse1, m) {
  m.impl("empty.memory_format", TORCH_FN(torch_ijrsdk::empty_memory_format));
  m.impl("empty_strided", TORCH_FN(torch_ijrsdk::empty_strided));
  m.impl("as_strided", TORCH_FN(torch_ijrsdk::as_strided));
  m.impl("_copy_from", TORCH_FN(torch_ijrsdk::copy_from));
  m.impl("resize_", TORCH_FN(torch_ijrsdk::resize_));
  // the hot compute kernels: C++ straight to the IjrSDK C ABI
  m.impl("add.Tensor", TORCH_FN(torch_ijrsdk::add_tensor));
  m.impl("sub.Tensor", TORCH_FN(torch_ijrsdk::sub_tensor));
  m.impl("mul.Tensor", TORCH_FN(torch_ijrsdk::mul_tensor));
  m.impl("div.Tensor", TORCH_FN(torch_ijrsdk::div_tensor));
  m.impl("relu", TORCH_FN(torch_ijrsdk::relu));
  m.impl("sqrt", TORCH_FN(torch_ijrsdk::sqrt));
  m.impl("exp", TORCH_FN(torch_ijrsdk::exp));
  m.impl("neg", TORCH_FN(torch_ijrsdk::neg));
  m.impl("mm", TORCH_FN(torch_ijrsdk::mm));
  m.impl("mv", TORCH_FN(torch_ijrsdk::mv));
  m.impl("log", TORCH_FN(torch_ijrsdk::log));
  m.impl("abs", TORCH_FN(torch_ijrsdk::abs));
  m.impl("tanh", TORCH_FN(torch_ijrsdk::tanh));
  m.impl("sigmoid", TORCH_FN(torch_ijrsdk::sigmoid));
  m.impl("maximum", TORCH_FN(torch_ijrsdk::maximum));
  m.impl("minimum", TORCH_FN(torch_ijrsdk::minimum));
  m.impl("clamp", TORCH_FN(torch_ijrsdk::clamp));
  // comparisons, where/select, log-softmax and the nll loss
  m.impl("lt.Tensor", TORCH_FN(torch_ijrsdk::lt_tensor));
  m.impl("le.Tensor", TORCH_FN(torch_ijrsdk::le_tensor));
  m.impl("gt.Tensor", TORCH_FN(torch_ijrsdk::gt_tensor));
  m.impl("ge.Tensor", TORCH_FN(torch_ijrsdk::ge_tensor));
  m.impl("eq.Tensor", TORCH_FN(torch_ijrsdk::eq_tensor));
  m.impl("ne.Tensor", TORCH_FN(torch_ijrsdk::ne_tensor));
  m.impl("where.self", TORCH_FN(torch_ijrsdk::where_self));
  m.impl("where.ScalarSelf", TORCH_FN(torch_ijrsdk::where_scalar_self));
  m.impl("where.ScalarOther", TORCH_FN(torch_ijrsdk::where_scalar_other));
  m.impl("_log_softmax", TORCH_FN(torch_ijrsdk::_log_softmax));
  m.impl("_log_softmax_backward_data",
         TORCH_FN(torch_ijrsdk::_log_softmax_backward_data));
  m.impl("nll_loss_forward", TORCH_FN(torch_ijrsdk::nll_loss_forward));
  m.impl("nll_loss_backward", TORCH_FN(torch_ijrsdk::nll_loss_backward));
  m.impl("nll_loss2d_forward", TORCH_FN(torch_ijrsdk::nll_loss2d_forward));
  m.impl("nll_loss2d_backward", TORCH_FN(torch_ijrsdk::nll_loss2d_backward));
  // optimizer / relu-backward kernels
  m.impl("threshold_backward", TORCH_FN(torch_ijrsdk::threshold_backward));
  m.impl("threshold_backward.grad_input",
         TORCH_FN(torch_ijrsdk::threshold_backward_grad_input));
  m.impl("add_.Tensor", TORCH_FN(torch_ijrsdk::add_inplace));
  m.impl("add_.Scalar", TORCH_FN(torch_ijrsdk::add_scalar_inplace));
  m.impl("mul_.Tensor", TORCH_FN(torch_ijrsdk::mul_inplace));
  m.impl("mul_.Scalar", TORCH_FN(torch_ijrsdk::mul_scalar_inplace));
  m.impl("div_.Tensor", TORCH_FN(torch_ijrsdk::div_inplace));
  m.impl("div_.Scalar", TORCH_FN(torch_ijrsdk::div_scalar_inplace));
  m.impl("div_.Tensor_mode", TORCH_FN(torch_ijrsdk::div_inplace_mode));
  m.impl("div_.Scalar_mode", TORCH_FN(torch_ijrsdk::div_scalar_inplace_mode));
  m.impl("addcmul_", TORCH_FN(torch_ijrsdk::addcmul_inplace));
  m.impl("addcdiv_", TORCH_FN(torch_ijrsdk::addcdiv_inplace));
  m.impl("lerp_.Tensor", TORCH_FN(torch_ijrsdk::lerp_inplace));
  m.impl("lerp_.Scalar", TORCH_FN(torch_ijrsdk::lerp_scalar_inplace));
  m.impl("sum", TORCH_FN(torch_ijrsdk::sum));
  m.impl("_softmax", TORCH_FN(torch_ijrsdk::_softmax));
  m.impl("dot", TORCH_FN(torch_ijrsdk::dot));
  m.impl("mul.Scalar", TORCH_FN(torch_ijrsdk::mul_scalar));
}

PYBIND11_MODULE(TORCH_EXTENSION_NAME, m) {
  m.doc() = "the ijrsdk device layer (allocator, device guard, generator, kernels)";

  // device RNG, used by real_device.py's torch.ijrsdk module
  m.def("manual_seed_all", [](uint64_t seed) {
    torch_ijrsdk::default_generator().set_current_seed(seed);
  });
  m.def("initial_seed", []() {
    return torch_ijrsdk::default_generator().current_seed();
  });
  m.def("get_rng_state", []() {
    return torch_ijrsdk::default_generator().get_state();
  });
  m.def("set_rng_state", [](const at::Tensor& state) {
    torch_ijrsdk::default_generator().set_state(state);
  });
  m.def("uniform_", [](at::Tensor& t, double from, double to) {
    torch_ijrsdk::default_generator()
        .get<torch_ijrsdk::IjrGeneratorImpl>()
        ->uniform(t, from, to);
  });
  m.def("normal_", [](at::Tensor& t, double mean, double stddev) {
    torch_ijrsdk::default_generator()
        .get<torch_ijrsdk::IjrGeneratorImpl>()
        ->normal(t, mean, stddev);
  });

  // route counters of the C++ compute kernels (the Python kernels have
  // ROUTE_LOG; this is the same information for the C++ ones, for the tests)
  m.def("route_counts", []() {
    std::map<std::string, uint64_t> counts;
    for (int i = 0; i < torch_ijrsdk::kRouteCount; ++i) {
      counts[torch_ijrsdk::kRouteNames[i]] =
          torch_ijrsdk::g_routes[i].load();
    }
    return counts;
  });
  m.def("reset_routes", []() {
    for (auto& counter : torch_ijrsdk::g_routes) {
      counter.store(0);
    }
  });
}
