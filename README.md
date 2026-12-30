# `natui` — Native Cross-Platform C++ UI Framework

**`natui`** is a high-performance, low-overhead C++26/23 native UI framework featuring:

- **100% Native OS Rendering** across **iOS & Mac Catalyst (UIKit)**, **Android (JNI/NDK)**, **Windows (WinUI 3 / C++/WinRT)**, and **Linux (GTK4)**, plus an isolated **Headless** test backend.
- **Zero-Overhead Declarative + Reconciled Core**: single-source `.rodata` schema, sparse typed property storage (`<= 1` heap allocation per unstyled `button`), `uint64_t` dirty-mask native dispatch, single-owner `std::unique_ptr` UI tree, generation-indexed `handle_table` OS callbacks, and coroutine `task<T>`.
- **`coroute`-Ready**: pure `blueprint` / `screen` UI trees cleanly separated from OS mounting so coroutine web/app routes can construct and diff native screens cleanly.
- **Real AOT MAUI-Compatible XAML (`natui-xamlc`)**: compiles `.xaml` at build time into strongly-typed C++ with compiled `x:DataType` bindings (zero runtime XML parser in shipping apps).
- **Security-Hardened Core & Debug-Only DevFlow**: token-authenticated loopback automation agent for fast cross-platform testing.

## Cross-Platform Visual Parity (vs `.NET MAUI 10.0.130`)

`195` canonical XAML pages × Light/Dark × 4 platforms = **`1,560` scored pairs** (mean SSIM **`0.999985`**, min **`0.991750`**, **`0`** pairs `< 0.990`):

| Platform | Scored | Mean SSIM | Min SSIM | `1.000` | `L1=0` | Full 3-Column Comparison |
|---|---:|---:|---:|---:|---:|---|
| **Mac Catalyst** | 390 | 1.000000 | 0.999981 | 388 | 150 | [maccatalyst.md](docs/parity/maccatalyst.md) |
| **iOS Simulator** | 390 | 1.000000 | 0.999926 | 388 | 168 | [ios.md](docs/parity/ios.md) |
| **Android** | 390 | 0.999998 | 0.999279 | 386 | 261 | [android.md](docs/parity/android.md) |
| **Windows** | 390 | 0.999942 | 0.991750 | 381 | 206 | [windows.md](docs/parity/windows.md) |
| **Total** | **1,560** | **0.999985** | **0.991750** | **1,543** (98.91%) | **785** (50.32%) | **[Overview (MAUI / NATUI / DIFF)](docs/parity/README.md)** |

See [docs/parity/README.md](docs/parity/README.md) for the side-by-side **MAUI / NATUI / DIFF** comparison tables and root-cause breakdown of all 17 remaining `< 1.000` pairs. The accompanying Master's thesis (with source and compiled PDF) is in [docs/thesis/build/Main.pdf](docs/thesis/build/Main.pdf).

## Quick Start (macOS / Linux / Android / Windows)

```bash
# Fast incremental headless build + unit tests
./tools/dev.sh

# Sanitizers & static analysis
./tools/dev.sh -p asan-ubsan
./tools/dev.sh -p tsan
./tools/dev.sh -p tidy

# Native Mac Catalyst (UIKit on macOS) & iOS Simulator
./tools/dev.sh -p maccatalyst
./tools/dev.sh -p ios

# Android NDK + Instrumentation APK
./tools/dev.sh -p android

# Linux GTK4 + Clang MSan (via Lima VM `natui-linux`)
./tools/runners/linux-lima-run.sh gtk4
./tools/runners/linux-lima-run.sh msan

# Windows portability (mingw-w64) & headless UTM WinUI 3
./tools/dev.sh -p windows-mingw
python3 tools/runners/windows-utm-run.py --check
```

## License

GNU General Public License v3.0 — see [LICENSE](LICENSE).
