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
#include <ATen/EmptyTensor.h>
#include <ATen/core/Generator.h>
#include <ATen/core/GeneratorForPrivateuseone.h>
#include <ATen/detail/PrivateUse1HooksInterface.h>
#include <c10/core/Allocator.h>
#include <c10/core/GeneratorImpl.h>
#include <c10/core/Stream.h>
#include <c10/core/TensorOptions.h>
#include <c10/core/impl/DeviceGuardImplInterface.h>

#include <cstdlib>
#include <cstring>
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
}
