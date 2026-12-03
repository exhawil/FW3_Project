# PDFium runtime for FW3 TextView

This Windows x64 runtime is built from [PDFium Chromium 8179](https://pdfium.googlesource.com/pdfium/+/66ed17ef8fa00526ba3e2633361b6cc312321dc9). The DLL is 5,459,456 bytes. Its SHA-256 is `af40cec48fe28f7b06bed376319ccabd0ed2d284c1b7d9097ef3a2668b4e3a07`.

Sync that revision with Chromium depot_tools and use the included Clang and Ninja toolchain. Set `DEPOT_TOOLS_WIN_TOOLCHAIN=0` and point `vs2022_install` at the local Visual Studio installation. For this build, the available Windows SDK was 10.0.26100.0. The SDK constants in `build/vs_toolchain.py` and `build/toolchain/win/setup_toolchain.py` were set to that version, and `NTDDI_WIN11_BR` in `build/config/win/BUILD.gn` was changed to `NTDDI_WIN11_GE`. The debugger DLL staging call in `CopyDlls` was skipped because this build ships only the runtime. Set the standalone checkout's `chrome/VERSION` lines to `MAJOR=160`, `MINOR=0`, `BUILD=8179`, and `PATCH=0`.

Copy `fw3_pdfium.def` to the PDFium root and create an empty `fw3_pdfium.cc`. Add the following target next to PDFium's component in `BUILD.gn`.

```gn
shared_library("fw3_pdfium") {
  output_name = "pdfium"
  sources = [ "fw3_pdfium.cc" ]
  inputs = [ "fw3_pdfium.def" ]
  deps = [ ":pdfium" ]
  ldflags = [ "/DEF:" + rebase_path("fw3_pdfium.def", root_build_dir) ]
}
```

Use these `args.gn` settings and build the `fw3_pdfium` target.

```gn
is_debug = false
is_official_build = true
symbol_level = 0
optimize_for_size = true
is_component_build = false
pdf_enable_v8 = false
pdf_enable_xfa = false
pdf_use_partition_alloc = false
pdf_is_standalone = true
clang_use_chrome_plugins = false
target_cpu = "x64"
chrome_pgo_phase = 0
icu_copy_icudata_to_root_build_dir = false
```

The module definition exports the viewing API group, including AcroForm appearances, bookmark and link navigation, page dimensions, and text extraction. The linker retains Control Flow Guard and removes unreachable code. `PDFIUM-LICENSES.txt` includes the notices from the matching [Windows x64 distribution](https://github.com/bblanchon/pdfium-binaries/releases/tag/chromium%2F8179) and adds Brotli, LLVM libc++, and libyuv notices from the source checkout.
