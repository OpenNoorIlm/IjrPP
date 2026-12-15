CXX      = g++
VERSION  = $(shell cat VERSION)
CXXFLAGS = -std=c++17 -Wall -Wextra -O2 -Isrc -DIJR_VERSION=\"$(VERSION)\"
SRC      = src/lexer/lexer.cpp src/parser/ast.cpp src/parser/parser.cpp \
           src/sema/sema.cpp src/codegen/codegen.cpp src/module/module.cpp \
           src/qt/qtproject.cpp src/interp/interp.cpp src/interp/kernel.cpp src/main.cpp
# The embedding API only needs the front end + interpreter (no main.cpp).
EMBED_SRC = src/lexer/lexer.cpp src/parser/ast.cpp src/parser/parser.cpp \
            src/interp/interp.cpp src/embed/ijr_embed.cpp
OUT      = ijr-parse

.DEFAULT_GOAL := all

all: ijr-compile

ijr-compile: $(OUT)
	ln -sf $(OUT) ijr-compile
	ln -sf $(OUT) ijr-interpreter

$(OUT): $(SRC) VERSION
	$(CXX) $(CXXFLAGS) -o $@ $(SRC)

# jip is written in Ijr++ too: the compiler builds it.
jip: ijr-compile src/jip/jip.ijr
	./ijr-compile src/jip/jip.ijr -o jip

clean:
	rm -f $(OUT) ijr-compile ijr-interpreter jip embed_test

test: $(OUT)
	@set -e; for f in tests/grammar/*.ijr; do \
	  echo "--- $$f"; \
	  ./$(OUT) "$$f"; \
	done
	@echo "ALL TESTS PASSED"

ast: $(OUT)
	@set -e; for f in tests/grammar/*.ijr; do \
	  echo "===== $$f"; \
	  ./$(OUT) --dump-ast "$$f"; \
	done

sema: $(OUT)
	@set -e; \
	for f in tests/grammar/*.ijr; do \
	  echo "----- $$f"; \
	  ./$(OUT) --check "$$f" || exit 1; \
	done; \
	for f in tests/sema/*.ijr; do \
	  echo "----- $$f"; \
	  if ./$(OUT) --check "$$f" 2>/dev/null; then echo "ERROR: should have failed: $$f"; exit 1; fi; \
	  echo "rejected as expected"; \
	done; \
	for f in tests/compile_fail/*.ijr; do \
	  echo "----- $$f"; \
	  if ./ijr-compile "$$f" -o /tmp/ijr_compile_fail_out > /dev/null 2>&1; then echo "ERROR: should have failed to compile: $$f"; exit 1; fi; \
	  echo "rejected as expected"; \
	done; \
	echo "SEMA TESTS PASSED"

# The generated C++ runtime must match the documented ABI inventory.
runtime-abi-test: ijr-compile
	@python3 tests/runtime_abi/check_runtime_abi.py

codegen: $(OUT) runtime-abi-test
	@set -e; \
	for f in tests/grammar/*.ijr; do \
	  b=$$(basename "$$f" .ijr); \
	  { echo '#include "tests/codegen_stubs.hpp"'; ./$(OUT) --emit-cpp "$$f"; } > /tmp/$$b.cpp; \
	  echo "--- /tmp/$$b.cpp"; \
	  std=c++17; if grep -q 'co_await\|co_return' /tmp/$$b.cpp; then std=c++20; fi; \
	  g++ -std=$$std -fsyntax-only -I$(CURDIR) /tmp/$$b.cpp || exit 1; \
	done; \
	echo "CODEGEN SYNTAX OK"

module: $(OUT)
	./$(OUT) --resolve tests/module/imports.ijr
	./$(OUT) --check tests/module/cycle_a.ijr
	./$(OUT) --module-path tests/module/pkg --check tests/module/usepkg.ijr
	@set -e; for f in tests/module/header_*.ijr; do \
	  b=$$(basename "$$f" .ijr); \
	  echo "--- $$f"; \
	  link=""; \
	  case $$b in \
	    *zlib*) if [ ! -f /usr/include/zlib.h ]; then echo "skipped (no zlib.h)"; continue; fi; link="--link -lz";; \
	  esac; \
	  ./$(OUT) --compile "$$f" -o /tmp/$$b $$link >/dev/null; \
	  /tmp/$$b; \
	done
	@set -e; \
	echo "--- native asm import (compiled + linked)"; \
	./$(OUT) --compile tests/module/native_asm.ijr -o /tmp/native_asm >/dev/null; \
	/tmp/native_asm; \
	echo "--- native rust import"; \
	./$(OUT) --resolve tests/module/native_rust.ijr | grep 'native_rust.rs'; \
	if command -v rustc >/dev/null 2>&1; then \
	  ./$(OUT) --compile tests/module/native_rust.ijr -o /tmp/native_rust >/dev/null; \
	  /tmp/native_rust; \
	else echo "skipped rust build (no rustc)"; fi; \
	echo "--- native zig/d/go resolution + declarations"; \
	for f in native_zig native_d native_go; do \
	  ./$(OUT) --resolve tests/module/$$f.ijr; \
	  ./$(OUT) --emit-cpp tests/module/$$f.ijr | grep 'extern "C"'; \
	done; \
	if command -v zig >/dev/null 2>&1; then \
	  ./$(OUT) --compile tests/module/native_zig.ijr -o /tmp/native_zig >/dev/null; /tmp/native_zig; \
	else echo "skipped zig build (no zig)"; fi; \
	if command -v ldc2 >/dev/null 2>&1 || command -v dmd >/dev/null 2>&1; then \
	  ./$(OUT) --compile tests/module/native_d.ijr -o /tmp/native_d >/dev/null; /tmp/native_d; \
	else echo "skipped d build (no ldc2/dmd)"; fi; \
	if command -v go >/dev/null 2>&1; then \
	  ./$(OUT) --compile tests/module/native_go.ijr -o /tmp/native_go >/dev/null; /tmp/native_go; \
	else echo "skipped go build (no go)"; fi; \
	echo "--- native --module-path resolution"; \
	./$(OUT) --module-path tests/module/native_pkg --resolve tests/module/native_modpath.ijr | grep 'mod_helper.rs'; \
	echo "--- native missing import error"; \
	if ./$(OUT) --resolve tests/module/native_missing.ijr >/dev/null 2>/tmp/native_missing.err; then \
	  echo "ERROR: native_missing.ijr should have failed"; exit 1; fi; \
	grep 'module not found: import rust::nope' /tmp/native_missing.err; \
	echo "NATIVE IMPORTS OK"
	@echo "MODULE RESOLUTION OK"

importmerge: $(OUT)
	@set -e; \
	echo "=== resolve imports of app.ijr ==="; \
	./$(OUT) --resolve tests/module/app.ijr; \
	echo "=== merge + check (Math must be included) ==="; \
	./$(OUT) --check tests/module/app.ijr; \
	echo "=== merge + emit (grep for 'struct Math') ==="; \
	./$(OUT) --emit-cpp tests/module/app.ijr | grep "struct Math"; \
	echo "=== mutual imports (a <-> b) ==="; \
	./ijr-compile tests/module/cycle_main.ijr -o /tmp/ijr_cycle >/dev/null; \
	/tmp/ijr_cycle; \
	echo "IMPORT MERGE OK"

e2e: $(OUT)
	@set -e; \
	echo "=== transpile tests/e2e/main.ijr ==="; \
	./$(OUT) --emit-cpp tests/e2e/main.ijr > /tmp/e2e.cpp; \
	g++ -std=c++17 -I$(CURDIR) /tmp/e2e.cpp -o /tmp/ijr_e2e; \
	echo "=== run ==="; \
	if /tmp/ijr_e2e; then rc=0; else rc=$$?; fi; \
	echo "exit code: $$rc"; \
	if [ "$$rc" != "7" ]; then echo "FAIL: expected exit 7"; exit 1; fi; \
	echo "E2E OK"

internal-error: $(OUT)
	./$(OUT) --internal-error tests/tb/counter_tb.ijr
	@echo "INTERNAL-ERROR (ASan+UBSan) RUN OK"

external-error: $(OUT)
	./$(OUT) --external-error tests/tb/counter_tb.ijr
	@echo "EXTERNAL-ERROR (testbench under sanitizers) RUN OK"

compile: ijr-compile
	@set -e; \
	./ijr-compile tests/e2e/multi_inherit.ijr -o /tmp/ijr_mi; \
	if /tmp/ijr_mi; then rc=0; else rc=$$?; fi; \
	echo "exit code: $$rc"; \
	if [ "$$rc" != "6" ]; then echo "FAIL: expected exit 6"; exit 1; fi; \
	echo "--- second run should hit the cache ---"; \
	./ijr-compile tests/e2e/multi_inherit.ijr -o /tmp/ijr_mi; \
	echo "COMPILE OK"

testbench: ijr-compile
	@set -e; \
	echo "=== external-error: run the .rsijr testbench under detection ==="; \
	./ijr-compile test tests/tb/counter.ijr tests/tb/counter_tb.rsijr --external-error; \
	echo "=== internal-error pass as well ==="; \
	./ijr-compile test tests/tb/counter.ijr tests/tb/counter_tb.rsijr --internal-error; \
	echo "TESTBENCH OK"

fromimport: $(OUT)
	@set -e; \
	./$(OUT) --emit-cpp tests/module/use_alias.ijr > /tmp/fi.cpp; \
	g++ -std=c++17 -I$(CURDIR) /tmp/fi.cpp -o /tmp/fi; \
	if /tmp/fi; then rc=0; else rc=$$?; fi; \
	echo "exit code: $$rc"; \
	if [ "$$rc" != "42" ]; then echo "FAIL: expected exit 42"; exit 1; fi; \
	echo "FROM-IMPORT OK"

brute: ijr-compile
	@set -e; \
	echo "=== brute test: every feature via .rsijr testbench (external detection) ==="; \
	./ijr-compile test tests/brute/brute.ijr tests/brute/brute_tb.rsijr --external-error; \
	echo "=== brute test: internal detection ==="; \
	./ijr-compile test tests/brute/brute.ijr tests/brute/brute_tb.rsijr --internal-error; \
	echo "BRUTE OK"

leak-check: ijr-compile
	@set -e; \
	echo "=== an intentional leak MUST be caught by --external-error (.rsijr path) ==="; \
	if ./ijr-compile test tests/brute/leak.ijr tests/brute/leak_tb.rsijr --external-error 2>&1 | grep -q "detected memory leaks"; then \
	  echo "LEAK DETECTED (as expected) -- external-error works"; \
	else \
	  echo "FAIL: leak was NOT detected"; exit 1; \
	fi

leak-check-internal: $(OUT)
	@set -e; \
	echo "=== the same leak, no .rsijr, via --internal-error on a plain program ==="; \
	if ./$(OUT) --internal-error tests/brute/leak_main.ijr 2>&1 | grep -q "detected memory leaks"; then \
	  echo "LEAK DETECTED (as expected) -- internal-error works"; \
	else \
	  echo "FAIL: leak was NOT detected"; exit 1; \
	fi

clean-check: ijr-compile
	@set -e; \
	echo "=== a leak-free program must PASS in every mode (same .rsijr) ==="; \
	echo "--- no flag ---";  ./ijr-compile test tests/brute/clean.ijr tests/brute/clean_tb.rsijr; \
	echo "--- --internal-error ---"; ./ijr-compile test tests/brute/clean.ijr tests/brute/clean_tb.rsijr --internal-error; \
	echo "--- --external-error ---"; ./ijr-compile test tests/brute/clean.ijr tests/brute/clean_tb.rsijr --external-error; \
	echo "CLEAN OK"

bench: ijr-compile
	./benchmarks/run.sh

jip-test: jip $(OUT)
	@set -e; \
	rm -rf /tmp/jiptest; mkdir -p /tmp/jiptest/pkg; \
	printf 'func hi() -> int:\n    return 7\n' > /tmp/jiptest/pkg/p.ijr; \
	printf 'ijr::p /tmp/jiptest/pkg\n' > /tmp/jiptest/reg.txt; \
	./jip init --target /tmp/jiptest/proj; \
	./jip install ijr::p --target /tmp/jiptest/proj --registry /tmp/jiptest/reg.txt; \
	./jip list --target /tmp/jiptest/proj | grep ijr::p; \
	printf 'import ijr::p\nfunc main() -> int:\n    return hi()\n' > /tmp/jiptest/proj/app.ijr; \
	./$(OUT) --check /tmp/jiptest/proj/app.ijr; \
	./jip remove ijr::p --target /tmp/jiptest/proj; \
	./jip list --target /tmp/jiptest/proj | grep -q "no packages"; \
	mkdir -p /tmp/jiptest/urltest; printf 'int X;\n' > /tmp/jiptest/urltest/lib.h; \
	./jip install url::cpp::/tmp/jiptest/urltest --target /tmp/jiptest/proj; \
	test -f /tmp/jiptest/proj/libs/cpp/urltest/lib.h; \
	./jip remove cpp::urltest --target /tmp/jiptest/proj; \
	echo "JIP OK"

# Compile and run every package's *_test.ijr in the Ijr++ standard library catalog.
libraries-test: ijr-compile
	@set -e; \
	for f in libraries/*/*_test.ijr libraries/web/web_fuzz.ijr libraries/web/web_load.ijr; do \
	  echo "=== $$f"; \
	  extra=""; \
	  case "$$f" in libraries/web/*|libraries/integration/*) extra="--link -lssl --link -lcrypto";; esac; \
	  ./ijr-compile "$$f" --module-path libraries -o /tmp/ijr_libtest $$extra >/dev/null; \
	  /tmp/ijr_libtest; \
	done; \
	echo "LIBRARIES OK"

# Native Qt support: outbuild emits a CMake project, inbuilt compiles with Qt.
qt-test: ijr-compile
	@set -e; \
	rm -rf /tmp/ijr_qt_test; mkdir -p /tmp/ijr_qt_test; \
	printf 'func main() -> int:\n    printl("qt ok")\n    return 0\n' > /tmp/ijr_qt_test/app.ijr; \
	echo "=== outbuild: emit a Qt Creator project"; \
	./ijr-compile /tmp/ijr_qt_test/app.ijr --outbuild-qt -o /tmp/ijr_qt_test/proj >/dev/null; \
	test -f /tmp/ijr_qt_test/proj/CMakeLists.txt; \
	test -f /tmp/ijr_qt_test/proj/src/generated.cpp; \
	test -f /tmp/ijr_qt_test/proj/include/generated.hpp; \
	grep -q "find_package" /tmp/ijr_qt_test/proj/CMakeLists.txt; \
	echo "=== inbuilt: build with Qt (QT_FOLDER or /usr)"; \
	./ijr-compile /tmp/ijr_qt_test/app.ijr --inbuilt-qt --qt-console --qt-folder "$${QT_FOLDER:-/usr}" -o /tmp/ijr_qt_test/app >/dev/null; \
	/tmp/ijr_qt_test/app | grep -q "qt ok"; \
	echo "=== qml outbuild: Qt Quick project"; \
	./ijr-compile /tmp/ijr_qt_test/app.ijr --outbuild-qt --qt-qml -o /tmp/ijr_qt_test/qmlproj >/dev/null; \
	test -f /tmp/ijr_qt_test/qmlproj/qml/main.qml; \
	test -f /tmp/ijr_qt_test/qmlproj/resources.qrc; \
	grep -q "Quick" /tmp/ijr_qt_test/qmlproj/CMakeLists.txt; \
	echo "=== generic --cmake project"; \
	./ijr-compile /tmp/ijr_qt_test/app.ijr --cmake -o /tmp/ijr_qt_test/cmakeproj >/dev/null; \
	test -f /tmp/ijr_qt_test/cmakeproj/CMakeLists.txt; \
	cmake -S /tmp/ijr_qt_test/cmakeproj -B /tmp/ijr_qt_test/cmakeproj/build >/dev/null; \
	cmake --build /tmp/ijr_qt_test/cmakeproj/build -j >/dev/null; \
	echo "QT OK"

# Ijr-Installer: the GUI app (written in Ijr++, Qt Widgets) and its core test.
installer: ijr-compile
	./ijr-compile installer/app.ijr --inbuilt-qt --qt-folder "$${QT_FOLDER:-/usr}" --qt-name IjrInstaller -o ijr-installer
	@echo "INSTALLER OK (./ijr-installer)"

installer-test: installer
	@set -e; rm -rf /tmp/ijr_installer_home; \
	./ijr-compile installer/core_test.ijr -o /tmp/ijr_installer_test >/dev/null; \
	IJR_TEST_SRC="$(CURDIR)" /tmp/ijr_installer_test; \
	test -x /tmp/ijr_installer_home/bin/ijr; \
	test -f /tmp/ijr_installer_home/libs/registry/ijr.txt; \
	test -d /tmp/ijr_installer_home/libraries/math; \
	/tmp/ijr_installer_home/bin/ijr --check installer/core_test.ijr; \
	test -x /tmp/ijr_installer_home/bin/ijr-interpreter; \
	./ijr-compile installer/remove_test.ijr -o /tmp/ijr_remove_test >/dev/null; \
	/tmp/ijr_remove_test; \
	echo "=== GUI installer (headless autorun)"; \
	rm -rf /tmp/ijr_gui_home; \
	IJR_INSTALLER_AUTORUN=/tmp/ijr_gui_home QT_QPA_PLATFORM=offscreen ./ijr-installer >/dev/null 2>&1; \
	test -x /tmp/ijr_gui_home/bin/ijr; \
	test -f /tmp/ijr_gui_home/env.sh; \
	test -f /tmp/ijr_gui_home/.ver/version; \
	echo "INSTALLER TEST OK"

# Verify that SIMD types lower to real hardware instructions on x86.
simd-test: ijr-compile
	@set -e; mkdir -p /tmp/ijr_simd_test; \
	printf 'func addv(SIMD::int(a), SIMD::int(b)) -> SIMD::int:\n    return a + b\n\nfunc main() -> int:\n    SIMD::int x = 3\n    SIMD::int y = 5\n    return addv(x, y)[0] - 8\n' > /tmp/ijr_simd_test/s.ijr; \
	./ijr-compile /tmp/ijr_simd_test/s.ijr --simd-sdk amd -o /tmp/ijr_simd_test/s --no-cache >/dev/null; \
	/tmp/ijr_simd_test/s; \
	if [ "$$(uname -m)" = "x86_64" ]; then \
	  objdump -d /tmp/ijr_simd_test/s | grep -q "vpaddd"; \
	  echo "SIMD OK (AVX2 vpaddd emitted)"; \
	else \
	  echo "SIMD OK (portable path; no x86 asm check)"; \
	fi

# Ijr-Teacher: the learning GUI (Ijr++ backend + QML UI).
teacher: ijr-compile
	@set -e; rm -rf /tmp/ijr_teacher_proj; \
	./ijr-compile teacher/app.ijr --outbuild-qt --qt-qml --qt-version 5 --qt-name IjrTeacher -o /tmp/ijr_teacher_proj >/dev/null; \
	cp teacher/main.qml /tmp/ijr_teacher_proj/qml/main.qml; \
	cmake -S /tmp/ijr_teacher_proj -B /tmp/ijr_teacher_proj/build >/dev/null; \
	cmake --build /tmp/ijr_teacher_proj/build -j; \
	cp /tmp/ijr_teacher_proj/build/IjrTeacher ijr-teacher; \
	echo "TEACHER OK (./ijr-teacher)"

teacher-test: ijr-compile
	@set -e; ./ijr-compile teacher/teacher_test.ijr -o /tmp/ijr_teacher_test >/dev/null; \
	IJR_COMPILER="$(CURDIR)/ijr-compile" /tmp/ijr_teacher_test; \
	echo "TEACHER TEST OK"

vulkan: ijr-compile
	@set -e; \
	echo "=== build C++ Vulkan testbench ==="; \
	g++ -std=c++17 benchmarks/vk_tb.cpp -o /tmp/vk_tb_cpp $$(pkg-config --cflags --libs vulkan 2>/dev/null || echo -lvulkan); \
	echo "=== build Ijr++ Vulkan testbench ==="; \
	./ijr-compile benchmarks/vk_tb.ijr -o /tmp/vk_tb_ijr --no-cache --link -lvulkan >/dev/null; \
	export VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.json; \
	if /tmp/vk_tb_cpp > /tmp/vk_cpp.out; then rc_cpp=0; else rc_cpp=$$?; fi; \
	if /tmp/vk_tb_ijr > /tmp/vk_ijr.out; then rc_ijr=0; else rc_ijr=$$?; fi; \
	echo "cpp exit=$$rc_cpp  ijr exit=$$rc_ijr"; \
	echo "--- C++ output ---"; cat /tmp/vk_cpp.out; \
	echo "--- diff (empty = identical) ---"; diff /tmp/vk_cpp.out /tmp/vk_ijr.out; \
	if [ "$$rc_cpp" != "0" ] || [ "$$rc_ijr" != "0" ]; then echo "FAIL: non-zero exit"; exit 1; fi; \
	echo "VULKAN TB OK (C++ and Ijr++, identical output)"

.PHONY: all clean test ast sema codegen module importmerge e2e internal-error external-error compile testbench fromimport brute leak-check leak-check-internal clean-check bench vulkan jip-test libraries-test qt-test installer installer-test simd-test teacher teacher-test interpreter interpreter-test host-await-test coop-await-test call-in-run-test debug-api-test embed-test notebook notebook-test sdk sdk-test amd-probe amd-mem amd-cs runtime-abi-test amd-userptr amd-matmul-bench

# ijr-interpreter: fast debug runs + REPL, no g++ involved.
interpreter: ijr-compile
	ln -sf $(OUT) ijr-interpreter
	@echo "INTERPRETER OK (./ijr-interpreter)"

# Host integration for await: a C++ host creates and completes awaitables.
host-await-test: $(OUT)
	$(CXX) $(CXXFLAGS) -o /tmp/ijr_host_await tests/interp/host_await.cpp \
	    src/lexer/lexer.cpp src/parser/ast.cpp src/parser/parser.cpp src/interp/interp.cpp
	/tmp/ijr_host_await

# Debugger surface: stack, frame locals and eval-in-frame from a pause hook.
debug-api-test: $(OUT)
	$(CXX) $(CXXFLAGS) -o /tmp/ijr_debug_api tests/interp/debug_api.cpp \
	    src/lexer/lexer.cpp src/parser/ast.cpp src/parser/parser.cpp src/interp/interp.cpp
	/tmp/ijr_debug_api

# Cooperative await: the host drives the suspended program across calls.
coop-await-test: $(OUT)
	$(CXX) $(CXXFLAGS) -o /tmp/ijr_coop_await tests/interp/coop_await.cpp \
	    src/lexer/lexer.cpp src/parser/ast.cpp src/parser/parser.cpp src/interp/interp.cpp
	/tmp/ijr_coop_await

call-in-run-test: $(OUT)
	$(CXX) $(CXXFLAGS) -o /tmp/ijr_call_in_run tests/interp/call_in_run.cpp \
	    src/lexer/lexer.cpp src/parser/ast.cpp src/parser/parser.cpp src/interp/interp.cpp
	/tmp/ijr_call_in_run

interpreter-test: ijr-compile host-await-test coop-await-test call-in-run-test debug-api-test
	@set -e; \
	for f in tests/interp/*.ijr; do \
	  echo "=== $$f"; \
	  ./ijr-interpreter --run "$$f"; \
	done; \
	echo "=== compiled backend agrees (dual-backend tests)"; \
	./ijr-compile tests/interp/string_escapes.ijr -o /tmp/ijr_string_escapes >/dev/null; \
	/tmp/ijr_string_escapes; \
	./ijr-compile tests/interp/div_zero.ijr -o /tmp/ijr_div_zero >/dev/null; \
	/tmp/ijr_div_zero; \
	./ijr-compile tests/interp/ptr_arith.ijr -o /tmp/ijr_ptr_arith >/dev/null; \
	/tmp/ijr_ptr_arith; \
	./ijr-compile tests/interp/slicing.ijr -o /tmp/ijr_slicing >/dev/null; \
	/tmp/ijr_slicing; \
	./ijr-compile tests/interp/else_value.ijr -o /tmp/ijr_else_value >/dev/null; \
	/tmp/ijr_else_value; \
	./ijr-compile tests/interp/await.ijr -o /tmp/ijr_await >/dev/null; \
	/tmp/ijr_await; \
	./ijr-compile tests/interp/await_user.ijr -o /tmp/ijr_await_user >/dev/null; \
	/tmp/ijr_await_user; \
	./ijr-compile tests/interp/await_prop.ijr -o /tmp/ijr_await_prop >/dev/null; \
	/tmp/ijr_await_prop; \
	./ijr-compile tests/interp/await_chain.ijr -o /tmp/ijr_await_chain >/dev/null; \
	/tmp/ijr_await_chain; \
	./ijr-compile tests/interp/await_else.ijr -o /tmp/ijr_await_else >/dev/null; \
	/tmp/ijr_await_else; \
	echo "=== await really suspends (compiled coroutine path)"; \
	./ijr-compile tests/e2e/await_suspend.ijr -o /tmp/ijr_await_suspend >/dev/null; \
	/tmp/ijr_await_suspend; \
	printf 'int a = 2\na * 21\n\n:quit\n' | ./ijr-interpreter --repl | grep -q 42; \
	echo "INTERPRETER TESTS PASSED"

# Embedding API (C ABI for host applications): build + run the self test.
embed-test: $(EMBED_SRC) src/embed/ijr_embed_test.cpp src/embed/ijr_embed.h
	$(CXX) $(CXXFLAGS) -o embed_test $(EMBED_SRC) src/embed/ijr_embed_test.cpp
	./embed_test

# Ijr-Notebook: Qt Quick notebook that runs cells with ijr-interpreter.
notebook: ijr-compile
	@set -e; rm -rf /tmp/ijr_notebook_proj; \
	./ijr-compile notebook/app.ijr --outbuild-qt --qt-qml --qt-version 5 --qt-name IjrNotebook --module-path $(CURDIR)/libraries -o /tmp/ijr_notebook_proj >/dev/null; \
	cp notebook/main.qml /tmp/ijr_notebook_proj/qml/main.qml; \
	cmake -S /tmp/ijr_notebook_proj -B /tmp/ijr_notebook_proj/build >/dev/null; \
	cmake --build /tmp/ijr_notebook_proj/build -j; \
	cp /tmp/ijr_notebook_proj/build/IjrNotebook ijr-notebook; \
	echo "NOTEBOOK OK (./ijr-notebook)"

notebook-test: ijr-compile
	@set -e; ./ijr-compile notebook/notebook_test.ijr --module-path $(CURDIR)/libraries -o /tmp/ijr_notebook_test >/dev/null; \
	IJR_INTERPRETER="$(CURDIR)/ijr-interpreter" IJR_COMPILER="$(CURDIR)/ijr-compile" /tmp/ijr_notebook_test; \
	echo "NOTEBOOK TEST OK"

# IjrSDK: AI compute SDK written in Ijr++ (CPU backend first).
# IjrSDK as a shared library (C ABI) + the Python bridge test.
torchsdk-bridge: ijr-compile sdk/gen_kernels.ijr
	@set -e; ./ijr-compile torch_ijrsdk/bridge.ijr -o torch_ijrsdk/libijrsdk.so \
		--module-path sdk -Xcc -fPIC -Xcc -I/usr/include/libdrm --link -shared >/dev/null; \
	python3 -m torch_ijrsdk.test_bridge; \
	echo "BRIDGE OK"

# The Python used by the torch targets: TORCH_PYTHON, a local .venv, or python3.
TORCH_PY = $(or $(TORCH_PYTHON),$(if $(wildcard .venv/bin/python),.venv/bin/python,python3))

# The Torch-side ops (needs PyTorch).
torch-ext-test: torchsdk-bridge
	@set -e; $(TORCH_PY) -m torch_ijrsdk.test_torch_ext; \
	echo "TORCH EXT OK"

# The pure-Python ijrsdk device (wrapper subclass over CPU storage).
torch-device-test: torchsdk-bridge
	@set -e; $(TORCH_PY) -m torch_ijrsdk.test_device; \
	echo "TORCH DEVICE OK"

# The Torch-style prototype written entirely in Ijr (fast tests).
torch-test: ijr-compile
	@set -e; for t in torch/torch_test.ijr torch/autograd_test.ijr; do \
		./ijr-compile $$t -o /tmp/ijr_torch_test --module-path . >/dev/null; \
		/tmp/ijr_torch_test; \
	done; \
	echo "TORCH OK"

# The prototype's training demos (slow: value-semantics autograd).
torch-proto: ijr-compile
	@set -e; ./ijr-compile torch/nn_test.ijr -o /tmp/ijr_torch_nn --module-path . >/dev/null; /tmp/ijr_torch_nn; \
	./ijr-compile torch/torch_train.ijr -o /tmp/ijr_torch_train --module-path . >/dev/null; /tmp/ijr_torch_train; \
	echo "TORCH PROTO OK"

sdk-test: ijr-compile
	@set -e; ./ijr-compile sdk/sdk_test.ijr -o /tmp/ijr_sdk_test >/dev/null; /tmp/ijr_sdk_test; \
	./ijr-compile sdk/ai_demo.ijr -o /tmp/ijr_ai_demo >/dev/null; /tmp/ijr_ai_demo; \
	echo "SDK OK"

# AMD GPU bring-up probe: talks to the kernel driver directly (no Vulkan/ROCm).
amd-probe: ijr-compile
	@set -e; ./ijr-compile sdk/amd_probe.ijr -o /tmp/ijr_amd_probe -Xcc -I/usr/include/libdrm >/dev/null; \
	/tmp/ijr_amd_probe; echo "AMD PROBE OK"

# AMD GPU memory bring-up: GEM alloc + CPU roundtrip + GPU VA map.
amd-cachepolicy: ijr-compile
	@set -e; ./ijr-compile sdk/amd_cachepolicy.ijr -o /tmp/ijr_amd_cachepolicy -Xcc -I/usr/include/libdrm >/dev/null; /tmp/ijr_amd_cachepolicy; echo "AMD CACHEPOLICY OK"

amd-memspace: ijr-compile
	@set -e; ./ijr-compile sdk/amd_memspace.ijr -o /tmp/ijr_amd_memspace -Xcc -I/usr/include/libdrm >/dev/null; /tmp/ijr_amd_memspace; echo "AMD MEMSPACE OK"

amd-mem: ijr-compile
	@set -e; ./ijr-compile sdk/amd_mem.ijr -o /tmp/ijr_amd_mem -Xcc -I/usr/include/libdrm >/dev/null; \
	/tmp/ijr_amd_mem; echo "AMD MEM OK"

# AMD GPU command submission: context + BO list + PM4 IB + fence wait.
amd-cs: ijr-compile
	@set -e; ./ijr-compile sdk/amd_cs.ijr -o /tmp/ijr_amd_cs -Xcc -I/usr/include/libdrm >/dev/null; \
	/tmp/ijr_amd_cs; echo "AMD CS OK"

# AMD GPU compute: first dispatch (shader writes a constant to memory).
amd-compute: ijr-compile
	@set -e; ./ijr-compile sdk/amd_dispatch.ijr -o /tmp/ijr_amd_dispatch -Xcc -I/usr/include/libdrm >/dev/null; \
	/tmp/ijr_amd_dispatch; echo "AMD COMPUTE OK"

# AMD GPU vecadd: one lane per element across the wavefront.
amd-vecadd: ijr-compile
	@set -e; ./ijr-compile sdk/amd_vecadd.ijr -o /tmp/ijr_amd_vecadd -Xcc -I/usr/include/libdrm >/dev/null; \
	/tmp/ijr_amd_vecadd; echo "AMD VECADD OK"

# A ~1K parameter AI: train from scratch, fine-tune after growing, run.
ai-1k: ijr-compile
	@set -e; ./ijr-compile sdk/ai_1k.ijr -o /tmp/ijr_ai_1k -Xcc -I/usr/include/libdrm >/dev/null; /tmp/ijr_ai_1k; echo "AI 1K OK"

# Generated shader module: an Ijr kernel lowered to ISA by the compiler.
# --no-cache: the compile cache is keyed on the source, so a rebuilt compiler
# would otherwise be served the shader it generated before a lowering change.
sdk/gen_kernels.ijr: tests/grammar/kernel.ijr ijr-compile
	./ijr-compile tests/grammar/kernel.ijr --emit-gpu --no-cache > $@

# Memory and cache controls (spaces, policies, aligned alloc, prefetch, fences).
memory-test: ijr-compile
	@set -e; ./ijr-compile sdk/memory_test.ijr -o /tmp/ijr_memory_test >/dev/null; /tmp/ijr_memory_test; echo "MEMORY OK"

# AMD GPU compute backend module (reusable GpuVecadd, 2 runs).
amd-gpu: ijr-compile sdk/gen_kernels.ijr
	@set -e; ./ijr-compile sdk/amd_gpu_test.ijr -o /tmp/ijr_amd_gpu -Xcc -I/usr/include/libdrm >/dev/null; \
	/tmp/ijr_amd_gpu; echo "AMD GPU OK"

# Matmul throughput on the GPU: f32 and f64 256x256, best of N dispatches.
amd-matmul-bench: ijr-compile sdk/gen_kernels.ijr
	@set -e; ./ijr-compile sdk/amd_matmul_bench.ijr -o /tmp/ijr_amd_matmul_bench -Xcc -I/usr/include/libdrm >/dev/null; \
	/tmp/ijr_amd_matmul_bench; echo "AMD MATMUL BENCH OK"

# Zero-copy buffers: GEM userptr over caller memory (inputs, and the output
# write target) vs the copy path (1M floats = 4 MiB, one dispatch per iteration).
amd-userptr: ijr-compile sdk/gen_kernels.ijr
	@set -e; ./ijr-compile sdk/amd_userptr_bench.ijr -o /tmp/ijr_amd_userptr -Xcc -I/usr/include/libdrm >/dev/null; \
	/tmp/ijr_amd_userptr; echo "AMD USERPTR OK"

# $kernel lowering: an Ijr++ kernel becomes backend ISA (no assembly source).
kernel-test: ijr-compile
	@set -e; out=$$(./ijr-compile tests/grammar/kernel.ijr --emit-gpu); \
	! echo "$$out" | grep -q "no GPU lowering"; \
	for k in vecadd copy scale relu matmul; do echo "$$out" | grep -q "func Isa_$$k("; done; \
	echo "$$out" | grep -q "global_store_dword"; \
	echo "$$out" | grep -q "s_endpgm"; \
	echo "KERNEL LOWERING OK"
# Attention forward/backward through torch_ijrsdk ops, checked against aten;
# then the same model on the ijrsdk device.
torch-attention-demo: torchsdk-bridge
	@set -e; $(TORCH_PY) -m torch_ijrsdk.attention_demo; \
	$(TORCH_PY) -m torch_ijrsdk.attention_demo --device ijrsdk; \
	echo "TORCH ATTENTION DEMO OK"

torch-real-device-test: torchsdk-bridge
	@set -e; $(TORCH_PY) -m torch_ijrsdk.test_real_device; \
	echo "TORCH REAL DEVICE OK"
