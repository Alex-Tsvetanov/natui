# Security Audit Record & `natui` Security Architecture

This document records why the prior C++ MAUI port (`port/cpp`) was retired via a clean-slate rewrite into `natui`, summarizing the verified findings from our 6-phase adversarial security & engineering audit (modeled on Cloudflare's `security-audit-skill`: Reconnaissance → Isolated Multi-Unit Hunting → Independent Adversarial Verification → Structured Reporting).

## 1. Summary of Confirmed Critical/High Vulnerabilities in Retired Port

1. **Keychain Cross-Key Disclosure & Full-Service Wipe (`essentials_keychain.hpp`)**: Unchecked `NSString` UTF-8 conversion returning `nil` caused Objective-C keyed subscripting to silently drop `kSecAttrAccount`, turning `get_async(bad_key)` into arbitrary secret disclosure and `remove`/`set_async(bad_key)` into `SecItemDelete` across the entire app service. Unbundled macOS apps also collided on empty `package_name()`.
2. **Release-Enabled DevFlow HTTP Server (`agent.cpp`, `CMakeLists.txt`, `CMakePresets.json`)**: `MAUI_DEVFLOW` defaulted `ON` in all Release presets and exported `PUBLIC`, exposing an unauthenticated HTTP server vulnerable to browser CSRF (`/tap`, `/shutdown`), DNS rebinding (`/tree`), `Content-Length` `size_t` wraparound + OOM DoS, single-threaded Slowloris hangs, and `std::terminate()` via self-`thread.join()` on `POST /shutdown`.
3. **SVG & Path Heap Corruption / Infinite-Loop DoS (`path_f.cpp`, `path_builder.cpp`)**: `"Z"` caused heap underflow `erase(begin() - 1)`, `"A 10 20 0"` popped an empty `command_stack_`, `"Q 1 2 3 4".bounds()` read `points_[-1]`, `remove_all_segments_after()` erased `end()`, and `"0"` / `>=1e11F` triggered infinite loops.
4. **App Package & File Path Traversal (`file_system.cpp`, `uri_bytes.cpp`, `windows/image_source_services.cpp`)**: `root / path` allowed leading `/` to discard `root` and `../` to escape bundle boundaries without canonical confinement or regular-file checks.
5. **Windows WebView2 Permanent `appdir` CORS Exposure (`windows/web_view_handler.cpp`)**: Mapped `https://appdir/` with `Allow` CORS without MAUI's `NavigationStarting` unmap guard (`ClearVirtualHostNameToFolderMapping`).
6. **HybridWebView Cross-Origin/Iframe Bridge Exposure + Raw JS Injection**: Injected bridge into all frames (`forMainFrameOnly:NO`) with no origin/frame checks and interpolated unvalidated `method_name`/`param_values` into `evaluateJavaScript:`.
7. **Codegen C++ Injection (`tools/xaml_codegen/main.cpp`)**: 10+ unsanitized interpolation sites and incomplete `quote()` escaping allowed arbitrary C++ injection from untrusted XAML.
8. **Apple `WKWebView` & Android `WebView` Defaults**: Parent-dir `file://` read exposure + iframe alert origin spoofing on Apple; `setAllowContentAccess` enabled on Android.
9. **Unrestricted `browser::open_async` URI Launch**: Executed local macOS `file://` apps via `NSWorkspace` and crashed `SFSafariViewController` on non-HTTP(S) schemes.
10. **Remote GIF 22,000× OOM Amplification & Overflow (`ios/image_source_services.mm`)**: Coprime frame delays expanded ~230 KB GIFs into 5.24 GB arrays; >32,768 frames overflowed signed `int total`.
11. **Android `MauiUriFetch` `https→http` Downgrade & Uncapped OOM (`MauiUriFetch.java`)**.
12. **XAML Unbounded Recursion Stack-Overflow DoS + `mc:Ignorable` `SIGSEGV` (`xaml_parser.cpp`, `xaml_visitors.cpp`)**.
13. **Windows Predictable `%TEMP%` Race & Release Env-Var File Writes**.
14. **Tooling Shell/PowerShell Injection, Unauth RCE & Unverified Downloads (`recapture.py`, `vm_agent_windows.py`, `session1.py`, `provision_dotnet.ps1`, `e2e.py`)**.
15. **25+ Systemic UAF / Double-Free / OOB Classes**: `event::raise()` mid-dispatch disconnect UAF, base-vs-derived destruction-order UAF, `gradient_stop_collection::clear()` UAF, `~resource_dictionary()` iterator-invalidation UAF, `observable_collection` wraparound/underflow, AppKit `NSWindow` double-free, 16-control dangling `i_shape*`, raw `jlong` JNI UAFs + 141 unchecked JNI pairs, and unrevoked WinRT `Loaded` UAFs.

## 2. Structural Mitigations Built into `natui`

Every vulnerability class above is prevented by construction in `natui` and explicitly guarded by dedicated security & sanitizer regression tests in `tests/`. See `AGENTS.md` for the binding invariants.
