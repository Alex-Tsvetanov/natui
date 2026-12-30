# AGENTS.md — `natui` Engineering & Security Invariants

`natui` (`namespace natui::`) is a clean-slate, high-performance, low-overhead native cross-platform C++ UI framework (C++26 preview where supported, C++23 floor) targeting **iOS + Mac Catalyst (UIKit)**, **Android (JNI/NDK)**, **Windows (WinUI 3 / C++/WinRT)**, **Linux (GTK4)**, and **Headless**, with MAUI-compatible AOT XAML (`natui-xamlc`) and `coroute`-ready declarative UI trees.

## Non-Negotiable Architecture Rules

1. **Single-Source Schema**: Every control, property, default, flag, and event is defined once in `include/natui/ui/schema_defs.hpp`. Static `.rodata` tables, the C++ fluent API, integer `prop_id` native dispatch, and `natui-xamlc` codegen all consume that single schema.
2. **Low-Overhead Allocation Budget**:
   - Constructing an unstyled `button` (or `node`) must perform **at most 1 heap allocation**.
   - Never use `std::any` or per-property heap lambdas in `node` or `sparse_property_store`. Use `prop_value` (`std::variant`) + sparse sorted vector + `uint64_t dirty_mask`.
   - Zero `dynamic_cast` or string hashing on property/layout hot paths.
3. **Pure Core = Zero Backend `#ifdef`s**:
   - `natui_core`, `natui_gfx`, `natui_layout`, and `natui_ui` must NEVER `#ifdef NATUI_BACKEND_*` or include OS UI headers.
   - Declarative `blueprint` / `screen` value trees are decoupled from native mounting so `coroute` server routes can construct, return, or diff UI trees cleanly.
4. **Zero Test Mirrors in Production Backends**:
   - Production platform handlers (`apple_uikit`, `android`, `windows`, `linux_gtk4`) must NEVER allocate or maintain shadow test vectors/booleans (`eval_scripts`, `events`, etc.). All test assertions inspect real OS widgets or headless test doubles.
   - Never fit magic pixel constants or special-case branches to specific gallery/test pages.

## Memory & Ownership Doctrine

- **Visual tree (`parent -> child`)**: `std::unique_ptr<natui::ui::node>` (strict single ownership; parent<->child cycles are impossible).
- **Cross-tree & OS callback handles**: Always pass opaque 64-bit `node_handle` (`slot + generation` in `handle_table<node>`) across Obj-C++/JNI/WinRT/GTK boundaries — **never raw pointers**.
- **Shared assets/ViewModels**: `std::shared_ptr` owned by caller/app; bindings and observers hold `std::weak_ptr`.
- **Two-phase native teardown**: `node::~node()` / `native_peer::~native_peer()` guarantees `detach()` invalidates handles and disconnects OS delegates/tokens (`releasedWhenClosed=NO`, `DeleteGlobalRef`, WinRT token revoke + `make_weak`, `g_signal_handler_disconnect`).
- **Disconnect-safe signals**: `signal<Args...>` checks per-slot atomic `alive` state before invoking snapshotted callbacks.
- **No `static`/global `shared_ptr`s** owning UI, COM, Obj-C, or JNI objects.

## Security-by-Default Invariants

- **`NATUI_DEVFLOW` is Debug-only**: Forced `OFF` in all Release builds; never `PUBLIC` in installed targets; loopback `127.0.0.1` only; CSPRNG bearer token with constant-time compare; `Host` validation; `Origin` header rejected (`403`); `Content-Type: application/json` enforced on `POST`; strict header/body caps + socket timeouts; graceful UI-thread shutdown.
- **Parsers (`natui_gfx`, `natui-xamlc`)**: Explicit depth caps (`128` XML, `32` markup), finite float validation (`std::isfinite`), `std::from_chars` numeric parsing, strict identifier/keyword allowlisting and full string escaping in `natui-xamlc`.
- **OS Boundaries**: Strict UTF-8 validation before Keychain/NSString/WinRT calls; canonical bundle-confined paths in `file_system`; `http`/`https`-only `browser`; WebView2 `ClearVirtualHostNameToFolderMapping` on external navigation; HybridWebView main-frame + origin enforcement; checked JNI (`PushLocalFrame`/`PopLocalFrame` + `ExceptionCheck()`/`ExceptionClear()`).
- **Build Hygiene**: `-Wall -Wextra -Wpedantic -Werror` (Clang/GCC) and `/W4 /WX` (MSVC); sanitizers applied to both `CXX` and `OBJCXX`; `clang-tidy` gated on both `CXX` and `OBJCXX` with `WarningsAsErrors: '*'`.

## Local Reference

- `.reference/maui/src` and `.reference/maui-reference` (git-ignored) serve as a read-only behavioral oracle when porting layout, binding, or platform control nuances. Never modify `.reference/`.
