#include "natui/hosting/backend.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#    define NOMINMAX
#endif
#include <windows.h>
#include <commctrl.h>
#include <d2d1_1.h>
#include <d2d1effects.h>
#include <d3d11.h>
#include <dwrite.h>
#include <dwrite_3.h>
#include <dxgi1_2.h>
#include <objbase.h>
#include <urlmon.h>
#include <wincodec.h>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxguid.lib")

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "natui/core/charconv_sv.hpp"
#include "natui/core/prop_value.hpp"
#include "natui/core/schema.hpp"
#include "natui/core/utf8.hpp"
#include "natui/gfx/color.hpp"
#include "natui/gfx/geometry.hpp"
#include "natui/gfx/paint.hpp"
#include "natui/gfx/path.hpp"
#include "natui/gfx/svg_document.hpp"
#include "natui/layout/layout_engine.hpp"
#include "natui/os/boundaries.hpp"
#include "natui/ui/node.hpp"

namespace natui::hosting
{
    namespace
    {
        constexpr UINT k_wm_post_callback = WM_APP + 101U;
        constexpr UINT_PTR k_frame_timer_id = 1U;
        constexpr wchar_t k_container_class[] = L"NatuiContainerWnd";
        constexpr wchar_t k_shape_class[] = L"NatuiShapeWnd";
        constexpr wchar_t k_msg_class[] = L"NatuiMsgWnd";
        constexpr wchar_t k_ctx_prop[] = L"NatuiCtx";

        thread_local bool g_suppress_text_changed = false;

        std::mutex g_ctx_mutex;
        std::atomic<std::uintptr_t> g_next_ctx_token{1U};
        std::unordered_map<std::uintptr_t, ui::ui_context*> g_ctx_registry;

        [[nodiscard]] std::uintptr_t register_context(ui::ui_context* ctx)
        {
            if (ctx == nullptr)
            {
                return 0U;
            }
            const std::uintptr_t tok = g_next_ctx_token.fetch_add(1U, std::memory_order_relaxed);
            const std::scoped_lock lock(g_ctx_mutex);
            g_ctx_registry.emplace(tok, ctx);
            return tok;
        }

        void unregister_context(std::uintptr_t tok) noexcept
        {
            if (tok == 0U)
            {
                return;
            }
            const std::scoped_lock lock(g_ctx_mutex);
            g_ctx_registry.erase(tok);
        }

        [[nodiscard]] ui::ui_context* resolve_context(std::uintptr_t tok)
        {
            if (tok == 0U)
            {
                return nullptr;
            }
            const std::scoped_lock lock(g_ctx_mutex);
            const auto it = g_ctx_registry.find(tok);
            return (it != g_ctx_registry.end()) ? it->second : nullptr;
        }

        template <class T>
        class com_ptr
        {
        public:
            com_ptr() noexcept = default;
            ~com_ptr()
            {
                reset();
            }
            com_ptr(const com_ptr&) = delete;
            com_ptr& operator=(const com_ptr&) = delete;
            com_ptr(com_ptr&& other) noexcept : ptr_(other.ptr_)
            {
                other.ptr_ = nullptr;
            }
            com_ptr& operator=(com_ptr&& other) noexcept
            {
                if (this != &other)
                {
                    reset();
                    ptr_ = other.ptr_;
                    other.ptr_ = nullptr;
                }
                return *this;
            }

            void reset() noexcept
            {
                if (ptr_ != nullptr)
                {
                    ptr_->Release();
                    ptr_ = nullptr;
                }
            }

            [[nodiscard]] T** put() noexcept
            {
                reset();
                return &ptr_;
            }

            [[nodiscard]] void** put_void() noexcept
            {
                reset();
                return reinterpret_cast<void**>(&ptr_);
            }

            [[nodiscard]] T* get() const noexcept
            {
                return ptr_;
            }

            T* operator->() const noexcept
            {
                return ptr_;
            }

            [[nodiscard]] explicit operator bool() const noexcept
            {
                return ptr_ != nullptr;
            }

        private:
            T* ptr_{nullptr};
        };

        class com_init_guard
        {
        public:
            com_init_guard() noexcept
            {
                const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
                should_uninit_ = (hr == S_OK || hr == S_FALSE);
            }
            ~com_init_guard()
            {
                if (should_uninit_)
                {
                    CoUninitialize();
                }
            }
            com_init_guard(const com_init_guard&) = delete;
            com_init_guard& operator=(const com_init_guard&) = delete;

        private:
            bool should_uninit_{false};
        };

        [[nodiscard]] std::wstring to_wide_checked(std::string_view utf8)
        {
            if (utf8.empty() || !core::is_valid_utf8(utf8) || core::contains_nul(utf8))
            {
                return {};
            }
            const int needed =
                MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
            if (needed <= 0)
            {
                return {};
            }
            std::wstring wide(static_cast<std::size_t>(needed), L'\0');
            if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), static_cast<int>(utf8.size()),
                                    wide.data(), needed) != needed)
            {
                return {};
            }
            return wide;
        }

        [[nodiscard]] std::string from_wide_utf8(std::wstring_view wide)
        {
            if (wide.empty())
            {
                return {};
            }
            const int needed = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(),
                                                   static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
            if (needed <= 0)
            {
                return {};
            }
            std::string utf8(static_cast<std::size_t>(needed), '\0');
            if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(), static_cast<int>(wide.size()),
                                    utf8.data(), needed, nullptr, nullptr) != needed)
            {
                return {};
            }
            return utf8;
        }

        [[nodiscard]] ui::node* resolve_node_from_hwnd(HWND hwnd)
        {
            if (hwnd == nullptr || IsWindow(hwnd) == FALSE)
            {
                return nullptr;
            }
            const auto raw_handle = static_cast<std::uint64_t>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            const auto tok = reinterpret_cast<std::uintptr_t>(GetPropW(hwnd, k_ctx_prop));
            const core::node_handle h{raw_handle};
            if (h.is_null() || tok == 0U)
            {
                return nullptr;
            }
            ui::ui_context* const ctx = resolve_context(tok);
            return (ctx != nullptr) ? ctx->resolve(h) : nullptr;
        }

        LRESULT CALLBACK container_wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
        {
            if (msg == WM_COMMAND)
            {
                const HWND child_hwnd = reinterpret_cast<HWND>(lparam);
                const WORD code = HIWORD(wparam);
                if (child_hwnd != nullptr)
                {
                    if (ui::node* const n = resolve_node_from_hwnd(child_hwnd))
                    {
                        if (code == BN_CLICKED)
                        {
                            n->send_clicked();
                        }
                        else if (code == EN_CHANGE && !g_suppress_text_changed)
                        {
                            const int len = GetWindowTextLengthW(child_hwnd);
                            std::wstring buf(static_cast<std::size_t>(std::max(0, len)) + 1U, L'\0');
                            const int copied = GetWindowTextW(child_hwnd, buf.data(), static_cast<int>(buf.size()));
                            if (copied >= 0)
                            {
                                buf.resize(static_cast<std::size_t>(copied));
                            }
                            n->send_text_changed_from_native(from_wide_utf8(buf));
                        }
                    }
                }
                return 0;
            }
            return DefWindowProcW(hwnd, msg, wparam, lparam);
        }

        LRESULT CALLBACK msg_wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
        {
            if (msg == k_wm_post_callback)
            {
                auto* const fn = reinterpret_cast<core::move_only_function<void()>*>(lparam);
                if (fn != nullptr)
                {
                    if (*fn)
                    {
                        (*fn)();
                    }
                    delete fn;
                }
                return 0;
            }
            if (msg == WM_TIMER && wparam == k_frame_timer_id)
            {
                auto* const clock = reinterpret_cast<core::frame_clock*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
                if (clock != nullptr && clock->is_running())
                {
                    const auto now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                        std::chrono::steady_clock::now().time_since_epoch());
                    clock->frame.emit(now_ns);
                }
                return 0;
            }
            return DefWindowProcW(hwnd, msg, wparam, lparam);
        }

        void ensure_window_classes_and_controls()
        {
            static const bool initialized = []() -> bool {
                INITCOMMONCONTROLSEX icc{};
                icc.dwSize = sizeof(icc);
                icc.dwICC = ICC_STANDARD_CLASSES | ICC_BAR_CLASSES | ICC_PROGRESS_CLASS | ICC_UPDOWN_CLASS |
                            ICC_DATE_CLASSES;
                InitCommonControlsEx(&icc);

                const HINSTANCE hinst = GetModuleHandleW(nullptr);
                auto register_cls = [hinst](const wchar_t* name, WNDPROC proc) {
                    WNDCLASSEXW wc{};
                    wc.cbSize = sizeof(wc);
                    wc.lpfnWndProc = proc;
                    wc.hInstance = hinst;
                    wc.lpszClassName = name;
                    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
                    RegisterClassExW(&wc);
                };
                register_cls(k_container_class, container_wnd_proc);
                register_cls(k_shape_class, DefWindowProcW);
                register_cls(k_msg_class, msg_wnd_proc);
                return true;
            }();
            (void)initialized;
        }

        [[nodiscard]] HWND get_parking_hwnd()
        {
            ensure_window_classes_and_controls();
            static HWND parking = CreateWindowExW(
                0, k_container_class, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr);
            return parking;
        }

        [[nodiscard]] std::optional<std::filesystem::path> resolve_asset_image_path(const ui::ui_context* ctx,
                                                                                  std::string_view raw_source)
        {
            if (raw_source.empty() || !core::is_valid_utf8(raw_source) || core::contains_nul(raw_source))
            {
                return std::nullopt;
            }
            if (os::browser::validate_http_url(raw_source))
            {
                std::uint64_t h = 14695981039346656037ULL;
                for (const unsigned char ch : raw_source)
                {
                    h ^= static_cast<std::uint64_t>(ch);
                    h *= 1099511628211ULL;
                }
                wchar_t temp_buf[MAX_PATH]{};
                const DWORD tlen = GetTempPathW(static_cast<DWORD>(std::size(temp_buf)), temp_buf);
                if (tlen == 0U || tlen >= std::size(temp_buf))
                {
                    return std::nullopt;
                }
                std::filesystem::path cache_dir = std::filesystem::path(temp_buf) / L"natui_url_cache";
                std::error_code ec;
                std::filesystem::create_directories(cache_dir, ec);
                std::string_view base_url = raw_source;
                if (const auto q = base_url.find_first_of("?#"); q != std::string_view::npos)
                {
                    base_url = base_url.substr(0, q);
                }
                const wchar_t* ext = (base_url.size() >= 4U &&
                                      (base_url.substr(base_url.size() - 4U) == ".svg" ||
                                       base_url.substr(base_url.size() - 4U) == ".SVG"))
                                         ? L".svg"
                                         : L".img";
                wchar_t fname[40]{};
                std::swprintf(fname, std::size(fname), L"%016llx%ls", static_cast<unsigned long long>(h), ext);
                const std::filesystem::path cache_path = cache_dir / fname;
                const bool exists_ok =
                    std::filesystem::is_regular_file(cache_path, ec) && std::filesystem::file_size(cache_path, ec) > 0U;
                if (!exists_ok)
                {
                    const std::wstring wurl = to_wide_checked(raw_source);
                    if (!wurl.empty())
                    {
                        (void)URLDownloadToFileW(nullptr, wurl.c_str(), cache_path.c_str(), 0, nullptr);
                    }
                }
                if (std::filesystem::is_regular_file(cache_path, ec) &&
                    std::filesystem::file_size(cache_path, ec) > 0U)
                {
                    return cache_path;
                }
                return std::nullopt;
            }
            if (ctx == nullptr || ctx->asset_root.empty())
            {
                return std::nullopt;
            }

            const std::filesystem::path root(ctx->asset_root);
            const std::filesystem::path images_root = root / "Images";
            static constexpr std::array<std::string_view, 6> k_exts{"", ".png", ".jpg", ".jpeg", ".bmp", ".svg"};

            auto try_candidate = [&](const std::string& cand) -> std::optional<std::filesystem::path> {
                std::error_code ec;
                if (auto resolved = os::file_system::resolve_bundle_path(images_root, cand);
                    resolved && std::filesystem::is_regular_file(*resolved, ec))
                {
                    return resolved;
                }
                if (auto resolved = os::file_system::resolve_bundle_path(root, cand);
                    resolved && std::filesystem::is_regular_file(*resolved, ec))
                {
                    return resolved;
                }
                return std::nullopt;
            };

            for (const auto ext : k_exts)
            {
                std::string cand(raw_source);
                cand.append(ext);
                if (auto resolved = try_candidate(cand))
                {
                    return resolved;
                }
            }
            // MAUI Resizetizer compiles .svg sources into .png references in XAML; fall back to .svg.
            if (raw_source.size() > 4 &&
                (raw_source.compare(raw_source.size() - 4, 4, ".png") == 0 ||
                 raw_source.compare(raw_source.size() - 4, 4, ".PNG") == 0))
            {
                std::string svg_cand(raw_source.substr(0, raw_source.size() - 4));
                svg_cand.append(".svg");
                if (auto resolved = try_candidate(svg_cand))
                {
                    return resolved;
                }
            }
            return std::nullopt;
        }

        [[nodiscard]] std::wstring label_display_text(const ui::node& owner)
        {
            const auto& spans = owner.get<core::formatted_text_spans>(core::prop_id::formatted_text);
            if (!spans.empty())
            {
                std::string combined;
                for (const auto& sp : spans)
                {
                    combined.append(sp.text);
                }
                return to_wide_checked(combined);
            }
            return to_wide_checked(owner.text());
        }

        [[nodiscard]] D2D1_COLOR_F to_d2d_color(gfx::color c) noexcept
        {
            return D2D1_COLOR_F{
                std::clamp(c.r, 0.0F, 1.0F),
                std::clamp(c.g, 0.0F, 1.0F),
                std::clamp(c.b, 0.0F, 1.0F),
                std::clamp(c.a, 0.0F, 1.0F),
            };
        }

        [[nodiscard]] com_ptr<ID2D1Brush> create_d2d_brush(ID2D1RenderTarget* rt, const gfx::paint& paint, FLOAT w,
                                                           FLOAT h, bool high_precision_stops = false)
        {
            com_ptr<ID2D1Brush> out;
            if (rt == nullptr)
            {
                return out;
            }
            if (const auto solid = gfx::try_solid_color(paint))
            {
                if (solid->a <= 0.0F)
                {
                    return out;
                }
                com_ptr<ID2D1SolidColorBrush> sb;
                if (SUCCEEDED(rt->CreateSolidColorBrush(to_d2d_color(*solid), sb.put())) && sb)
                {
                    sb->QueryInterface(__uuidof(ID2D1Brush), out.put_void());
                }
                return out;
            }
            if (const auto* lin = std::get_if<gfx::linear_gradient_paint>(&paint))
            {
                if (lin->stops.empty())
                {
                    return out;
                }
                std::vector<D2D1_GRADIENT_STOP> stops;
                stops.reserve(lin->stops.size());
                for (const auto& st : lin->stops)
                {
                    D2D1_GRADIENT_STOP gs{};
                    gs.position = std::clamp(st.offset, 0.0F, 1.0F);
                    gs.color = to_d2d_color(st.value);
                    stops.push_back(gs);
                }
                com_ptr<ID2D1GradientStopCollection> coll;
                if (high_precision_stops)
                {
                    com_ptr<ID2D1DeviceContext> dc;
                    com_ptr<ID2D1GradientStopCollection1> coll1;
                    if (SUCCEEDED(rt->QueryInterface(__uuidof(ID2D1DeviceContext), dc.put_void())) && dc &&
                        SUCCEEDED(dc->CreateGradientStopCollection(
                            stops.data(), static_cast<UINT32>(stops.size()), D2D1_COLOR_SPACE_SRGB,
                            D2D1_COLOR_SPACE_SRGB, D2D1_BUFFER_PRECISION_32BPC_FLOAT, D2D1_EXTEND_MODE_CLAMP,
                            D2D1_COLOR_INTERPOLATION_MODE_PREMULTIPLIED, coll1.put())) &&
                        coll1)
                    {
                        coll1->QueryInterface(__uuidof(ID2D1GradientStopCollection), coll.put_void());
                    }
                }
                if (!coll &&
                    (FAILED(rt->CreateGradientStopCollection(stops.data(), static_cast<UINT32>(stops.size()),
                                                             D2D1_GAMMA_2_2, D2D1_EXTEND_MODE_CLAMP, coll.put())) ||
                     !coll))
                {
                    return out;
                }
                D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES lgp{};
                lgp.startPoint = D2D1_POINT_2F{static_cast<FLOAT>(lin->start.x) * w,
                                               static_cast<FLOAT>(lin->start.y) * h};
                lgp.endPoint = D2D1_POINT_2F{static_cast<FLOAT>(lin->end.x) * w,
                                             static_cast<FLOAT>(lin->end.y) * h};
                com_ptr<ID2D1LinearGradientBrush> lb;
                if (SUCCEEDED(rt->CreateLinearGradientBrush(lgp, coll.get(), lb.put())) && lb)
                {
                    lb->QueryInterface(__uuidof(ID2D1Brush), out.put_void());
                }
                return out;
            }
            if (const auto* rad = std::get_if<gfx::radial_gradient_paint>(&paint))
            {
                if (rad->stops.empty())
                {
                    return out;
                }
                std::vector<D2D1_GRADIENT_STOP> stops;
                stops.reserve(rad->stops.size());
                for (const auto& st : rad->stops)
                {
                    D2D1_GRADIENT_STOP gs{};
                    gs.position = std::clamp(st.offset, 0.0F, 1.0F);
                    gs.color = to_d2d_color(st.value);
                    stops.push_back(gs);
                }
                com_ptr<ID2D1GradientStopCollection> coll;
                if (high_precision_stops)
                {
                    com_ptr<ID2D1DeviceContext> dc;
                    com_ptr<ID2D1GradientStopCollection1> coll1;
                    if (SUCCEEDED(rt->QueryInterface(__uuidof(ID2D1DeviceContext), dc.put_void())) && dc &&
                        SUCCEEDED(dc->CreateGradientStopCollection(
                            stops.data(), static_cast<UINT32>(stops.size()), D2D1_COLOR_SPACE_SRGB,
                            D2D1_COLOR_SPACE_SRGB, D2D1_BUFFER_PRECISION_32BPC_FLOAT, D2D1_EXTEND_MODE_CLAMP,
                            D2D1_COLOR_INTERPOLATION_MODE_PREMULTIPLIED, coll1.put())) &&
                        coll1)
                    {
                        coll1->QueryInterface(__uuidof(ID2D1GradientStopCollection), coll.put_void());
                    }
                }
                if (!coll &&
                    (FAILED(rt->CreateGradientStopCollection(stops.data(), static_cast<UINT32>(stops.size()),
                                                             D2D1_GAMMA_2_2, D2D1_EXTEND_MODE_CLAMP, coll.put())) ||
                     !coll))
                {
                    return out;
                }
                D2D1_RADIAL_GRADIENT_BRUSH_PROPERTIES rgp{};
                rgp.center = D2D1_POINT_2F{static_cast<FLOAT>(rad->center.x) * w,
                                            static_cast<FLOAT>(rad->center.y) * h};
                rgp.gradientOriginOffset = D2D1_POINT_2F{0.0F, 0.0F};
                const FLOAT r_px = std::max(1.0F, static_cast<FLOAT>(rad->radius) * std::max(w, h));
                rgp.radiusX = r_px;
                rgp.radiusY = r_px;
                com_ptr<ID2D1RadialGradientBrush> rb;
                if (SUCCEEDED(rt->CreateRadialGradientBrush(rgp, coll.get(), rb.put())) && rb)
                {
                    rb->QueryInterface(__uuidof(ID2D1Brush), out.put_void());
                }
                return out;
            }
            return out;
        }

        [[nodiscard]] com_ptr<ID2D1SolidColorBrush> create_solid_brush(ID2D1RenderTarget* rt, gfx::color c)
        {
            com_ptr<ID2D1SolidColorBrush> sb;
            if (rt != nullptr && c.a > 0.0F)
            {
                (void)rt->CreateSolidColorBrush(to_d2d_color(c), sb.put());
            }
            return sb;
        }

        [[nodiscard]] com_ptr<ID2D1StrokeStyle> create_stroke_style(ID2D1Factory* factory, const ui::node& n,
                                                                    FLOAT stroke_w)
        {
            com_ptr<ID2D1StrokeStyle> out;
            if (factory == nullptr)
            {
                return out;
            }
            const auto cap = n.get<core::pen_line_cap>(core::prop_id::stroke_line_cap);
            const auto join = n.get<core::pen_line_join>(core::prop_id::stroke_line_join);
            const auto& dashes = n.get<core::double_list>(core::prop_id::stroke_dash_array);
            const D2D1_CAP_STYLE d2d_cap = cap == core::pen_line_cap::round    ? D2D1_CAP_STYLE_ROUND
                                           : cap == core::pen_line_cap::square ? D2D1_CAP_STYLE_SQUARE
                                                                               : D2D1_CAP_STYLE_FLAT;
            const D2D1_LINE_JOIN d2d_join = join == core::pen_line_join::round   ? D2D1_LINE_JOIN_ROUND
                                            : join == core::pen_line_join::bevel ? D2D1_LINE_JOIN_BEVEL
                                                                                 : D2D1_LINE_JOIN_MITER;
            D2D1_STROKE_STYLE_PROPERTIES props{};
            props.startCap = d2d_cap;
            props.endCap = d2d_cap;
            props.dashCap = d2d_cap;
            props.lineJoin = d2d_join;
            props.miterLimit = 10.0F;
            props.dashStyle = dashes.empty() ? D2D1_DASH_STYLE_SOLID : D2D1_DASH_STYLE_CUSTOM;
            props.dashOffset = static_cast<FLOAT>(n.get<double>(core::prop_id::stroke_dash_offset));

            if (dashes.empty())
            {
                (void)factory->CreateStrokeStyle(props, nullptr, 0U, out.put());
            }
            else
            {
                std::vector<FLOAT> fd;
                fd.reserve(dashes.size());
                const double scale_d = std::max(1.0, static_cast<double>(stroke_w));
                for (const double d : dashes)
                {
                    fd.push_back(static_cast<FLOAT>(std::max(0.5, d * scale_d) / scale_d));
                }
                (void)factory->CreateStrokeStyle(props, fd.data(), static_cast<UINT32>(fd.size()), out.put());
            }
            return out;
        }

        [[nodiscard]] com_ptr<ID2D1Brush> create_elevation_border_brush(ID2D1RenderTarget* rt, FLOAT h, bool dark_theme)
        {
            com_ptr<ID2D1Brush> out;
            if (rt == nullptr)
            {
                return out;
            }
            const FLOAT safe_h = std::max(1.0F, h);
            const FLOAT grad_h = 32.0F;
            const FLOAT light_s1 = std::clamp((grad_h - 3.0F) / grad_h, 0.0F, 0.995F);
            const FLOAT light_s2 = std::clamp((grad_h - 1.0F) / grad_h, light_s1 + 0.001F, 0.999F);
            const D2D1_GRADIENT_STOP stops[4]{
                dark_theme ? D2D1_GRADIENT_STOP{0.0F, to_d2d_color(gfx::color::from_rgba_u8(255, 255, 255, 24))}
                           : D2D1_GRADIENT_STOP{0.0F, to_d2d_color(gfx::color::from_rgba_u8(0, 0, 0, 15))},
                dark_theme ? D2D1_GRADIENT_STOP{0.33F, to_d2d_color(gfx::color::from_rgba_u8(255, 255, 255, 24))}
                           : D2D1_GRADIENT_STOP{light_s1, to_d2d_color(gfx::color::from_rgba_u8(0, 0, 0, 15))},
                dark_theme ? D2D1_GRADIENT_STOP{1.0F, to_d2d_color(gfx::color::from_rgba_u8(255, 255, 255, 18))}
                           : D2D1_GRADIENT_STOP{light_s2, to_d2d_color(gfx::color::from_rgba_u8(0, 0, 0, 41))},
                dark_theme ? D2D1_GRADIENT_STOP{1.0F, to_d2d_color(gfx::color::from_rgba_u8(255, 255, 255, 18))}
                           : D2D1_GRADIENT_STOP{1.0F, to_d2d_color(gfx::color::from_rgba_u8(0, 0, 0, 41))},
            };
            com_ptr<ID2D1GradientStopCollection> coll;
            if (FAILED(rt->CreateGradientStopCollection(stops, 4U, D2D1_GAMMA_2_2, D2D1_EXTEND_MODE_CLAMP,
                                                        coll.put())) ||
                !coll)
            {
                return out;
            }
            D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES lgp{};
            lgp.startPoint = D2D1_POINT_2F{0.0F, dark_theme ? 0.0F : (safe_h - grad_h)};
            lgp.endPoint = D2D1_POINT_2F{0.0F, dark_theme ? 3.0F : safe_h};
            com_ptr<ID2D1LinearGradientBrush> lb;
            if (SUCCEEDED(rt->CreateLinearGradientBrush(lgp, coll.get(), lb.put())) && lb)
            {
                lb->QueryInterface(__uuidof(ID2D1Brush), out.put_void());
            }
            return out;
        }

        [[nodiscard]] com_ptr<ID2D1Brush> create_accent_elevation_border_brush(ID2D1RenderTarget* rt, FLOAT h,
                                                                               bool dark_theme)
        {
            com_ptr<ID2D1Brush> out;
            if (rt == nullptr)
            {
                return out;
            }
            const FLOAT safe_h = std::max(1.0F, h);
            const FLOAT s1 = std::clamp((safe_h - 3.0F) / safe_h, 0.0F, 0.995F);
            const FLOAT s2 = std::clamp((safe_h - 1.0F) / safe_h, s1 + 0.001F, 0.999F);
            const gfx::color top_c = gfx::color::from_rgba_u8(255, 255, 255, 20);
            const gfx::color bot_c =
                dark_theme ? gfx::color::from_rgba_u8(0, 0, 0, 36) : gfx::color::from_rgba_u8(0, 0, 0, 102);
            const D2D1_GRADIENT_STOP stops[4]{
                D2D1_GRADIENT_STOP{0.0F, to_d2d_color(top_c)},
                D2D1_GRADIENT_STOP{s1, to_d2d_color(top_c)},
                D2D1_GRADIENT_STOP{s2, to_d2d_color(bot_c)},
                D2D1_GRADIENT_STOP{1.0F, to_d2d_color(bot_c)},
            };
            com_ptr<ID2D1GradientStopCollection> coll;
            if (FAILED(rt->CreateGradientStopCollection(stops, 4U, D2D1_GAMMA_2_2, D2D1_EXTEND_MODE_CLAMP,
                                                        coll.put())) ||
                !coll)
            {
                return out;
            }
            D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES lgp{};
            lgp.startPoint = D2D1_POINT_2F{0.0F, 0.0F};
            lgp.endPoint = D2D1_POINT_2F{0.0F, safe_h};
            com_ptr<ID2D1LinearGradientBrush> lb;
            if (SUCCEEDED(rt->CreateLinearGradientBrush(lgp, coll.get(), lb.put())) && lb)
            {
                lb->QueryInterface(__uuidof(ID2D1Brush), out.put_void());
            }
            return out;
        }

        [[nodiscard]] com_ptr<ID2D1Brush> create_text_field_border_brush(ID2D1RenderTarget* rt, FLOAT fy, FLOAT fh,
                                                                         gfx::color side_col, gfx::color bottom_col,
                                                                         bool dark_theme)
        {
            com_ptr<ID2D1Brush> out;
            if (rt == nullptr)
            {
                return out;
            }
            const FLOAT safe_h = std::max(2.0F, fh);
            const FLOAT grad_h = std::min(safe_h, 32.0F);
            const FLOAT s1_off = dark_theme ? 1.71F : 1.61F;
            const FLOAT s1 = std::clamp((grad_h - s1_off) / grad_h, 0.0F, 0.995F);
            const FLOAT s2 = std::clamp((grad_h - 1.0F) / grad_h, s1 + 0.001F, 0.999F);
            const D2D1_GRADIENT_STOP stops[4]{
                D2D1_GRADIENT_STOP{0.0F, to_d2d_color(side_col)},
                D2D1_GRADIENT_STOP{s1, to_d2d_color(side_col)},
                D2D1_GRADIENT_STOP{s2, to_d2d_color(bottom_col)},
                D2D1_GRADIENT_STOP{1.0F, to_d2d_color(bottom_col)},
            };
            com_ptr<ID2D1GradientStopCollection> coll;
            if (FAILED(rt->CreateGradientStopCollection(stops, 4U, D2D1_GAMMA_2_2, D2D1_EXTEND_MODE_CLAMP,
                                                        coll.put())) ||
                !coll)
            {
                return out;
            }
            D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES lgp{};
            lgp.startPoint = D2D1_POINT_2F{0.0F, fy + safe_h - grad_h};
            lgp.endPoint = D2D1_POINT_2F{0.0F, fy + safe_h};
            com_ptr<ID2D1LinearGradientBrush> lb;
            if (SUCCEEDED(rt->CreateLinearGradientBrush(lgp, coll.get(), lb.put())) && lb)
            {
                lb->QueryInterface(__uuidof(ID2D1Brush), out.put_void());
            }
            return out;
        }

        [[nodiscard]] bool iequals_wide(std::wstring_view a, std::wstring_view b) noexcept;

        [[nodiscard]] std::wstring resolve_win_font_family(const std::wstring& fam)
        {
            if (iequals_wide(fam, L"Times"))
            {
                return L"Times New Roman";
            }
            if (iequals_wide(fam, L"Courier"))
            {
                return L"Courier New";
            }
            return fam;
        }

        [[nodiscard]] com_ptr<IDWriteTextFormat> create_winui_text_format(
            IDWriteFactory* dw, const std::wstring& custom_family, DWRITE_FONT_WEIGHT weight,
            DWRITE_FONT_STYLE style, FLOAT fs)
        {
            com_ptr<IDWriteTextFormat> fmt;
            if (dw == nullptr)
            {
                return fmt;
            }
            const std::wstring resolved_family = resolve_win_font_family(custom_family);
            if (resolved_family.empty() && style == DWRITE_FONT_STYLE_NORMAL)
            {
                com_ptr<IDWriteFactory6> dw6;
                if (SUCCEEDED(dw->QueryInterface(__uuidof(IDWriteFactory6), dw6.put_void())) && dw6)
                {
                    const FLOAT opsz = std::clamp(fs * 0.75F, 5.0F, 36.0F);
                    const DWRITE_FONT_AXIS_VALUE axes[2] = {
                        {DWRITE_FONT_AXIS_TAG_WEIGHT, static_cast<FLOAT>(weight)},
                        {DWRITE_FONT_AXIS_TAG_OPTICAL_SIZE, opsz},
                    };
                    com_ptr<IDWriteTextFormat3> fmt3;
                    if (SUCCEEDED(dw6->CreateTextFormat(L"Segoe UI Variable", nullptr, axes, 2U, fs, L"en-US",
                                                        fmt3.put())) &&
                        fmt3)
                    {
                        (void)fmt3->QueryInterface(__uuidof(IDWriteTextFormat), fmt.put_void());
                        if (fmt)
                        {
                            return fmt;
                        }
                    }
                }
            }
            const std::wstring fallback_fam =
                !resolved_family.empty()
                    ? resolved_family
                    : std::wstring((fs >= 28.0F) ? L"Segoe UI Variable Display"
                                                 : ((fs < 12.0F) ? L"Segoe UI Variable Small"
                                                                 : L"Segoe UI Variable Text"));
            (void)dw->CreateTextFormat(fallback_fam.c_str(), nullptr, weight, style, DWRITE_FONT_STRETCH_NORMAL, fs,
                                       L"en-US", fmt.put());
            if (!resolved_family.empty() && fmt)
            {
                com_ptr<IDWriteFontCollection> sys_coll;
                if (SUCCEEDED(dw->GetSystemFontCollection(sys_coll.put(), FALSE)) && sys_coll)
                {
                    UINT32 fidx = 0U;
                    BOOL fexists = FALSE;
                    if (SUCCEEDED(sys_coll->FindFamilyName(resolved_family.c_str(), &fidx, &fexists)) &&
                        fexists == FALSE)
                    {
                        (void)fmt->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, fs * 1.25F, fs * 0.93F);
                    }
                }
            }
            return fmt;
        }

        bool draw_fluent_icon_glyph(ID2D1RenderTarget* rt, IDWriteFactory* dw, wchar_t glyph, D2D1_RECT_F rect,
                                    FLOAT font_size, gfx::color col)
        {
            if (rt == nullptr || dw == nullptr)
            {
                return false;
            }
            const wchar_t* icon_font = nullptr;
            com_ptr<IDWriteFontCollection> sys_coll;
            if (SUCCEEDED(dw->GetSystemFontCollection(sys_coll.put(), FALSE)) && sys_coll)
            {
                UINT32 fidx = 0U;
                BOOL fexists = FALSE;
                if (SUCCEEDED(sys_coll->FindFamilyName(L"Segoe Fluent Icons", &fidx, &fexists)) && fexists != FALSE)
                {
                    icon_font = L"Segoe Fluent Icons";
                }
                else if (SUCCEEDED(sys_coll->FindFamilyName(L"Segoe MDL2 Assets", &fidx, &fexists)) && fexists != FALSE)
                {
                    icon_font = L"Segoe MDL2 Assets";
                }
            }
            if (icon_font == nullptr)
            {
                return false;
            }
            com_ptr<IDWriteTextFormat> ifmt;
            if (FAILED(dw->CreateTextFormat(icon_font, nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                            DWRITE_FONT_STRETCH_NORMAL, font_size, L"en-US", ifmt.put())) ||
                !ifmt)
            {
                return false;
            }
            (void)ifmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            (void)ifmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            auto ic = create_solid_brush(rt, col);
            if (!ic)
            {
                return false;
            }
            const wchar_t buf[2] = {glyph, L'\0'};
            rt->DrawText(buf, 1U, ifmt.get(), rect, ic.get());
            return true;
        }

        bool draw_fluent_glyph_outline(ID2D1Factory* factory, ID2D1RenderTarget* rt, IDWriteFactory* dw,
                                       wchar_t glyph, D2D1_POINT_2F center, FLOAT font_size, gfx::color col)
        {
            if (factory == nullptr || rt == nullptr || dw == nullptr)
            {
                return false;
            }
            com_ptr<IDWriteFontCollection> sys_coll;
            if (FAILED(dw->GetSystemFontCollection(sys_coll.put(), FALSE)) || !sys_coll)
            {
                return false;
            }
            const wchar_t* icon_font = nullptr;
            UINT32 fidx = 0U;
            BOOL fexists = FALSE;
            if (SUCCEEDED(sys_coll->FindFamilyName(L"Segoe Fluent Icons", &fidx, &fexists)) && fexists != FALSE)
            {
                icon_font = L"Segoe Fluent Icons";
            }
            else if (SUCCEEDED(sys_coll->FindFamilyName(L"Segoe MDL2 Assets", &fidx, &fexists)) && fexists != FALSE)
            {
                icon_font = L"Segoe MDL2 Assets";
            }
            if (icon_font == nullptr)
            {
                return false;
            }
            com_ptr<IDWriteFontFamily> fam;
            com_ptr<IDWriteFont> font;
            com_ptr<IDWriteFontFace> face;
            if (FAILED(sys_coll->GetFontFamily(fidx, fam.put())) || !fam ||
                FAILED(fam->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                                 DWRITE_FONT_STYLE_NORMAL, font.put())) ||
                !font || FAILED(font->CreateFontFace(face.put())) || !face)
            {
                return false;
            }
            const UINT32 cp = static_cast<UINT32>(glyph);
            UINT16 gidx = 0U;
            if (FAILED(face->GetGlyphIndices(&cp, 1U, &gidx)) || gidx == 0U)
            {
                return false;
            }
            com_ptr<ID2D1PathGeometry> pg;
            com_ptr<ID2D1GeometrySink> sink;
            if (FAILED(factory->CreatePathGeometry(pg.put())) || !pg || FAILED(pg->Open(sink.put())) || !sink)
            {
                return false;
            }
            const FLOAT adv = 0.0F;
            const DWRITE_GLYPH_OFFSET goff{0.0F, 0.0F};
            const HRESULT ohr = face->GetGlyphRunOutline(font_size, &gidx, &adv, &goff, 1U, FALSE, FALSE, sink.get());
            (void)sink->Close();
            if (FAILED(ohr))
            {
                return false;
            }
            D2D1_RECT_F bounds{};
            if (FAILED(pg->GetBounds(nullptr, &bounds)))
            {
                return false;
            }
            auto ic = create_solid_brush(rt, col);
            if (!ic)
            {
                return false;
            }
            const FLOAT cx = 0.5F * (bounds.left + bounds.right);
            const FLOAT cy = 0.5F * (bounds.top + bounds.bottom);
            D2D1_MATRIX_3X2_F prev_xf{};
            rt->GetTransform(&prev_xf);
            const D2D1_ANTIALIAS_MODE prev_aa = rt->GetAntialiasMode();
            rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
            rt->SetTransform(D2D1::Matrix3x2F::Translation(center.x - cx, center.y - cy) * prev_xf);
            rt->FillGeometry(pg.get(), ic.get());
            rt->SetTransform(&prev_xf);
            rt->SetAntialiasMode(prev_aa);
            return true;
        }

        class winui_text_dpi_renderer final : public IDWriteTextRenderer
        {
          public:
            winui_text_dpi_renderer(ID2D1RenderTarget* rt, ID2D1Brush* default_brush, bool measure_only = false) noexcept
                : rt_(rt), default_brush_(default_brush), measure_only_(measure_only)
            {
            }

            [[nodiscard]] long total_ideal() const noexcept { return total_ideal_; }

            HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override
            {
                if (ppv == nullptr)
                {
                    return E_POINTER;
                }
                if (riid == __uuidof(IUnknown) || riid == __uuidof(IDWritePixelSnapping) ||
                    riid == __uuidof(IDWriteTextRenderer))
                {
                    *ppv = static_cast<IDWriteTextRenderer*>(this);
                    return S_OK;
                }
                *ppv = nullptr;
                return E_NOINTERFACE;
            }

            ULONG STDMETHODCALLTYPE AddRef() override { return 1UL; }
            ULONG STDMETHODCALLTYPE Release() override { return 1UL; }

            HRESULT STDMETHODCALLTYPE IsPixelSnappingDisabled(void* /*ctx*/, BOOL* is_disabled) override
            {
                if (is_disabled != nullptr)
                {
                    *is_disabled = FALSE;
                }
                return S_OK;
            }

            HRESULT STDMETHODCALLTYPE GetCurrentTransform(void* /*ctx*/, DWRITE_MATRIX* transform) override
            {
                if (transform != nullptr && rt_ != nullptr)
                {
                    D2D1_MATRIX_3X2_F xf{};
                    rt_->GetTransform(&xf);
                    transform->m11 = xf.m11;
                    transform->m12 = xf.m12;
                    transform->m21 = xf.m21;
                    transform->m22 = xf.m22;
                    transform->dx = xf.dx;
                    transform->dy = xf.dy;
                }
                return S_OK;
            }

            HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void* /*ctx*/, FLOAT* pixels_per_dip) override
            {
                if (pixels_per_dip != nullptr)
                {
                    FLOAT dx = 96.0F;
                    FLOAT dy = 96.0F;
                    if (rt_ != nullptr)
                    {
                        rt_->GetDpi(&dx, &dy);
                    }
                    *pixels_per_dip = dx / 96.0F;
                }
                return S_OK;
            }

            HRESULT STDMETHODCALLTYPE DrawGlyphRun(void* /*ctx*/, FLOAT baseline_origin_x, FLOAT baseline_origin_y,
                                                   DWRITE_MEASURING_MODE measuring_mode,
                                                   const DWRITE_GLYPH_RUN* glyph_run,
                                                   const DWRITE_GLYPH_RUN_DESCRIPTION* /*desc*/,
                                                   IUnknown* client_effect) override
            {
                if (glyph_run == nullptr)
                {
                    return S_OK;
                }
                if (measure_only_)
                {
                    if (glyph_run->glyphCount > 0U && glyph_run->glyphAdvances != nullptr)
                    {
                        for (UINT32 i = 0U; i < glyph_run->glyphCount; ++i)
                        {
                            total_ideal_ += std::lround(glyph_run->glyphAdvances[i] * 300.0F);
                        }
                    }
                    return S_OK;
                }
                if (rt_ == nullptr)
                {
                    return S_OK;
                }
                if (!has_line_y_ || std::abs(baseline_origin_y - last_line_y_) > 0.5F)
                {
                    has_line_y_ = true;
                    last_line_y_ = baseline_origin_y;
                    line_x_delta_ = 0.0F;
                }
                const FLOAT adj_x = baseline_origin_x + line_x_delta_;
                ID2D1Brush* brush = default_brush_;
                ID2D1Brush* eff_brush = nullptr;
                if (client_effect != nullptr &&
                    SUCCEEDED(client_effect->QueryInterface(__uuidof(ID2D1Brush),
                                                            reinterpret_cast<void**>(&eff_brush))) &&
                    eff_brush != nullptr)
                {
                    brush = eff_brush;
                }
                DWRITE_GLYPH_RUN qrun = *glyph_run;
                FLOAT stack_adv[256];
                std::vector<FLOAT> heap_adv;
                if (glyph_run->glyphCount > 0U && glyph_run->glyphAdvances != nullptr)
                {
                    FLOAT* dst = stack_adv;
                    if (glyph_run->glyphCount > 256U)
                    {
                        heap_adv.resize(glyph_run->glyphCount);
                        dst = heap_adv.data();
                    }
                    for (UINT32 i = 0U; i < glyph_run->glyphCount; ++i)
                    {
                        dst[i] = std::round(glyph_run->glyphAdvances[i] * 300.0F) / 300.0F;
                        line_x_delta_ += (dst[i] - glyph_run->glyphAdvances[i]);
                    }
                    qrun.glyphAdvances = dst;
                }
                rt_->DrawGlyphRun(D2D1_POINT_2F{adj_x, baseline_origin_y}, &qrun, brush, measuring_mode);
                if (eff_brush != nullptr)
                {
                    eff_brush->Release();
                }
                return S_OK;
            }

            HRESULT STDMETHODCALLTYPE DrawUnderline(void* /*ctx*/, FLOAT ox, FLOAT oy,
                                                    const DWRITE_UNDERLINE* ul, IUnknown* effect) override
            {
                if (measure_only_ || rt_ == nullptr || ul == nullptr)
                {
                    return S_OK;
                }
                ID2D1Brush* brush = default_brush_;
                ID2D1Brush* eff_brush = nullptr;
                if (effect != nullptr &&
                    SUCCEEDED(effect->QueryInterface(__uuidof(ID2D1Brush),
                                                     reinterpret_cast<void**>(&eff_brush))) &&
                    eff_brush != nullptr)
                {
                    brush = eff_brush;
                }
                if (brush != nullptr)
                {
                    const FLOAT uth = std::max(0.0F, ul->thickness);
                    const FLOAT uy = std::ceil(std::ceil(oy) + ul->offset + uth);
                    rt_->FillRectangle(D2D1_RECT_F{ox, uy, ox + ul->width, uy + uth}, brush);
                }
                if (eff_brush != nullptr)
                {
                    eff_brush->Release();
                }
                return S_OK;
            }

            HRESULT STDMETHODCALLTYPE DrawStrikethrough(void* /*ctx*/, FLOAT ox, FLOAT oy,
                                                        const DWRITE_STRIKETHROUGH* st,
                                                        IUnknown* effect) override
            {
                if (measure_only_ || rt_ == nullptr || st == nullptr)
                {
                    return S_OK;
                }
                ID2D1Brush* brush = default_brush_;
                ID2D1Brush* eff_brush = nullptr;
                if (effect != nullptr &&
                    SUCCEEDED(effect->QueryInterface(__uuidof(ID2D1Brush),
                                                     reinterpret_cast<void**>(&eff_brush))) &&
                    eff_brush != nullptr)
                {
                    brush = eff_brush;
                }
                if (brush != nullptr)
                {
                    const FLOAT sy = std::ceil(oy + st->offset);
                    const FLOAT sth = std::max(0.75F, st->thickness);
                    rt_->FillRectangle(D2D1_RECT_F{ox, sy, ox + st->width, sy + sth}, brush);
                }
                if (eff_brush != nullptr)
                {
                    eff_brush->Release();
                }
                return S_OK;
            }

            HRESULT STDMETHODCALLTYPE DrawInlineObject(void* /*ctx*/, FLOAT /*ox*/, FLOAT /*oy*/,
                                                       IDWriteInlineObject* /*obj*/, BOOL /*is_sideways*/,
                                                       BOOL /*is_rtl*/, IUnknown* /*effect*/) override
            {
                return S_OK;
            }

          private:
            ID2D1RenderTarget* rt_{nullptr};
            ID2D1Brush* default_brush_{nullptr};
            bool measure_only_{false};
            long total_ideal_{0L};
            bool has_line_y_{false};
            FLOAT last_line_y_{0.0F};
            FLOAT line_x_delta_{0.0F};
        };

        void draw_dwrite_text(ID2D1RenderTarget* rt, IDWriteFactory* dw, const ui::node& n, const std::string& plain,
                              D2D1_RECT_F rect, gfx::color fallback_color, core::text_alignment h_align,
                              core::text_alignment v_align, double ui_scale, bool force_fallback_color = false,
                              bool semibold_override = false, bool force_small_opsz = false,
                              bool snap_center_x = false, D2D1_RECT_F* out_ink_rect = nullptr,
                              FLOAT* out_baseline_unsnap = nullptr, FLOAT* out_baseline_local_y = nullptr,
                              FLOAT subpixel_x = 0.0F)
        {
            if (rt == nullptr || dw == nullptr || rect.right <= rect.left || rect.bottom <= rect.top)
            {
                return;
            }
            const bool is_lbl = (n.kind() == core::control_kind::label || n.kind() == core::control_kind::text_cell);
            const auto& spans =
                is_lbl ? n.get<core::formatted_text_spans>(core::prop_id::formatted_text) : core::formatted_text_spans{};

            std::wstring full_text;
            struct span_range
            {
                UINT32 start{0U};
                UINT32 len{0U};
                core::text_span spec;
            };
            std::vector<span_range> ranges;

            if (!spans.empty())
            {
                for (const auto& sp : spans)
                {
                    const std::wstring w = to_wide_checked(sp.text);
                    const UINT32 start = static_cast<UINT32>(full_text.size());
                    const UINT32 len = static_cast<UINT32>(w.size());
                    full_text.append(w);
                    if (len > 0U)
                    {
                        ranges.push_back(span_range{start, len, sp});
                    }
                }
            }
            else
            {
                full_text = to_wide_checked(plain);
            }

            const double raw_fs = n.is_prop_set(core::prop_id::font_size) ? n.get<double>(core::prop_id::font_size) : 14.0;
            const FLOAT fs =
                static_cast<FLOAT>((std::isfinite(raw_fs) && raw_fs > 0.0 ? raw_fs : 14.0) * ui_scale);
            const auto attrs_bits = static_cast<std::uint8_t>(
                n.is_prop_set(core::prop_id::font_attributes)
                    ? n.get<core::font_attributes>(core::prop_id::font_attributes)
                    : core::font_attributes::none);
            const DWRITE_FONT_WEIGHT weight =
                semibold_override ? DWRITE_FONT_WEIGHT_SEMI_BOLD
                                  : ((attrs_bits & static_cast<std::uint8_t>(core::font_attributes::bold)) != 0U
                                         ? DWRITE_FONT_WEIGHT_BOLD
                                         : DWRITE_FONT_WEIGHT_NORMAL);
            const DWRITE_FONT_STYLE style =
                (attrs_bits & static_cast<std::uint8_t>(core::font_attributes::italic)) != 0U
                    ? DWRITE_FONT_STYLE_ITALIC
                    : DWRITE_FONT_STYLE_NORMAL;
            const std::wstring custom_family =
                n.is_prop_set(core::prop_id::font_family) && !n.get<std::string>(core::prop_id::font_family).empty()
                    ? to_wide_checked(n.get<std::string>(core::prop_id::font_family))
                    : std::wstring{};
            const std::wstring eff_family =
                (custom_family.empty() && force_small_opsz) ? std::wstring(L"Segoe UI Variable Small") : custom_family;

            com_ptr<IDWriteTextFormat> fmt = create_winui_text_format(dw, eff_family, weight, style, fs);
            if (!fmt)
            {
                return;
            }
            (void)fmt->SetTextAlignment(h_align == core::text_alignment::center    ? DWRITE_TEXT_ALIGNMENT_CENTER
                                        : h_align == core::text_alignment::end     ? DWRITE_TEXT_ALIGNMENT_TRAILING
                                        : h_align == core::text_alignment::justify ? DWRITE_TEXT_ALIGNMENT_JUSTIFIED
                                                                                   : DWRITE_TEXT_ALIGNMENT_LEADING);
            (void)fmt->SetParagraphAlignment(
                (is_lbl || v_align == core::text_alignment::start) ? DWRITE_PARAGRAPH_ALIGNMENT_NEAR
                : v_align == core::text_alignment::end             ? DWRITE_PARAGRAPH_ALIGNMENT_FAR
                                                                   : DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            const auto lbm = n.get<core::line_break_mode>(core::prop_id::line_break_mode_prop);
            const bool is_trunc =
                lbm == core::line_break_mode::head_truncation || lbm == core::line_break_mode::middle_truncation ||
                lbm == core::line_break_mode::tail_truncation;
            const bool no_wrap = (lbm == core::line_break_mode::no_wrap || is_trunc);
            (void)fmt->SetWordWrapping(no_wrap ? DWRITE_WORD_WRAPPING_NO_WRAP : DWRITE_WORD_WRAPPING_WRAP);

            com_ptr<IDWriteTextLayout> layout;
            const FLOAT max_w = std::max(1.0F, rect.right - rect.left +
                                                   (h_align == core::text_alignment::justify ? 1.0F : 0.0F));
            const FLOAT max_h = std::max(1.0F, rect.bottom - rect.top);
            const HRESULT layout_hr = dw->CreateTextLayout(full_text.c_str(), static_cast<UINT32>(full_text.size()),
                                                           fmt.get(), max_w, max_h, layout.put());
            if (FAILED(layout_hr) || !layout)
            {
                return;
            }
            if (!full_text.empty())
            {
                com_ptr<IDWriteTextLayout1> pk_layout1;
                if (SUCCEEDED(layout->QueryInterface(__uuidof(IDWriteTextLayout1), pk_layout1.put_void())) && pk_layout1)
                {
                    (void)pk_layout1->SetPairKerning(TRUE, DWRITE_TEXT_RANGE{0U, static_cast<UINT32>(full_text.size())});
                }
            }
            if (is_trunc)
            {
                com_ptr<IDWriteInlineObject> ellipsis;
                if (SUCCEEDED(dw->CreateEllipsisTrimmingSign(fmt.get(), ellipsis.put())) && ellipsis)
                {
                    const DWRITE_TRIMMING_GRANULARITY trim_gran =
                        (lbm == core::line_break_mode::tail_truncation)
                            ? DWRITE_TRIMMING_GRANULARITY_CHARACTER
                            : DWRITE_TRIMMING_GRANULARITY_WORD;
                    const DWRITE_TRIMMING trimming{trim_gran, 0U, 0U};
                    (void)layout->SetTrimming(&trimming, ellipsis.get());
                }
            }
            const double cs = (n.kind() != core::control_kind::radio_button &&
                               n.is_prop_set(core::prop_id::character_spacing))
                                  ? n.get<double>(core::prop_id::character_spacing)
                                  : 0.0;
            if (full_text.size() > 1U && cs > 0.0 && std::isfinite(cs))
            {
                com_ptr<IDWriteTextLayout1> layout1;
                if (SUCCEEDED(layout->QueryInterface(__uuidof(IDWriteTextLayout1), layout1.put_void())) && layout1)
                {
                    const DWRITE_TEXT_RANGE all{0U, static_cast<UINT32>(full_text.size() - 1U)};
                    (void)layout1->SetCharacterSpacing(0.0F, static_cast<FLOAT>(std::round(cs * 62.4) * 0.001 * fs),
                                                       0.0F, all);
                }
            }

            const std::uint8_t base_decs =
                is_lbl && n.is_prop_set(core::prop_id::text_decorations_prop)
                    ? static_cast<std::uint8_t>(n.get<core::text_decorations>(core::prop_id::text_decorations_prop))
                    : 0U;
            if (!full_text.empty() && base_decs != 0U)
            {
                const DWRITE_TEXT_RANGE all{0U, static_cast<UINT32>(full_text.size())};
                if ((base_decs & static_cast<std::uint8_t>(core::text_decorations::underline)) != 0U)
                {
                    (void)layout->SetUnderline(TRUE, all);
                }
                if ((base_decs & static_cast<std::uint8_t>(core::text_decorations::strikethrough)) != 0U)
                {
                    (void)layout->SetStrikethrough(TRUE, all);
                }
            }

            std::vector<com_ptr<ID2D1SolidColorBrush>> keep_brushes;
            for (const auto& rg : ranges)
            {
                const DWRITE_TEXT_RANGE dr{rg.start, rg.len};
                if (rg.spec.text_color.a > 0.0F)
                {
                    auto sb = create_solid_brush(rt, rg.spec.text_color);
                    if (sb)
                    {
                        (void)layout->SetDrawingEffect(sb.get(), dr);
                        keep_brushes.push_back(std::move(sb));
                    }
                }
                if (rg.spec.font_size > 0.0 && std::isfinite(rg.spec.font_size))
                {
                    (void)layout->SetFontSize(static_cast<FLOAT>(rg.spec.font_size * ui_scale), dr);
                }
                const auto sp_bits = static_cast<std::uint8_t>(rg.spec.font_attrs);
                if ((sp_bits & static_cast<std::uint8_t>(core::font_attributes::bold)) != 0U)
                {
                    (void)layout->SetFontWeight(DWRITE_FONT_WEIGHT_BOLD, dr);
                }
                if ((sp_bits & static_cast<std::uint8_t>(core::font_attributes::italic)) != 0U)
                {
                    (void)layout->SetFontStyle(DWRITE_FONT_STYLE_ITALIC, dr);
                }
                if (!rg.spec.font_family.empty())
                {
                    const std::wstring wf = resolve_win_font_family(to_wide_checked(rg.spec.font_family));
                    if (!wf.empty())
                    {
                        (void)layout->SetFontFamilyName(wf.c_str(), dr);
                    }
                }
                if (rg.spec.font_size > 0.0 && std::isfinite(rg.spec.font_size) && rg.spec.font_family.empty() &&
                    eff_family.empty() && style == DWRITE_FONT_STYLE_NORMAL &&
                    (sp_bits & static_cast<std::uint8_t>(core::font_attributes::italic)) == 0U)
                {
                    com_ptr<IDWriteTextLayout4> layout4;
                    if (SUCCEEDED(layout->QueryInterface(__uuidof(IDWriteTextLayout4), layout4.put_void())) && layout4)
                    {
                        const FLOAT sp_fs_f = static_cast<FLOAT>(rg.spec.font_size * ui_scale);
                        const FLOAT sp_opsz = std::clamp(sp_fs_f * 0.75F, 5.0F, 36.0F);
                        const DWRITE_FONT_WEIGHT sp_wt =
                            ((sp_bits & static_cast<std::uint8_t>(core::font_attributes::bold)) != 0U)
                                ? DWRITE_FONT_WEIGHT_BOLD
                                : weight;
                        const DWRITE_FONT_AXIS_VALUE sp_axes[2] = {
                            {DWRITE_FONT_AXIS_TAG_WEIGHT, static_cast<FLOAT>(sp_wt)},
                            {DWRITE_FONT_AXIS_TAG_OPTICAL_SIZE, sp_opsz},
                        };
                        (void)layout4->SetFontAxisValues(sp_axes, 2U, dr);
                    }
                }
                const auto eff_decs = static_cast<std::uint8_t>(rg.spec.decorations) | base_decs;
                if ((eff_decs & static_cast<std::uint8_t>(core::text_decorations::underline)) != 0U)
                {
                    (void)layout->SetUnderline(TRUE, dr);
                }
                if ((eff_decs & static_cast<std::uint8_t>(core::text_decorations::strikethrough)) != 0U)
                {
                    (void)layout->SetStrikethrough(TRUE, dr);
                }
                if (rg.len > 0U && std::abs(rg.spec.character_spacing) > 1e-6 &&
                    std::isfinite(rg.spec.character_spacing))
                {
                    com_ptr<IDWriteTextLayout1> layout1;
                    if (SUCCEEDED(layout->QueryInterface(__uuidof(IDWriteTextLayout1), layout1.put_void())) && layout1)
                    {
                        const double sp_fs = (rg.spec.font_size > 0.0 && std::isfinite(rg.spec.font_size))
                                                 ? (rg.spec.font_size * ui_scale)
                                                 : static_cast<double>(fs);
                        // WinUI 3 TextBlock.Inlines routes through RichTextServices/LineServices, which quantizes
                        // Run.CharacterSpacing to integer 1/300-DIP ideal units before adding to glyph advances.
                        const double sp_cs_dip = std::round(rg.spec.character_spacing * 62.4) * 0.001 * sp_fs;
                        const FLOAT sp_cs_ideal = static_cast<FLOAT>(std::round(sp_cs_dip * 300.0) / 300.0);
                        (void)layout1->SetCharacterSpacing(0.0F, sp_cs_ideal, 0.0F, dr);
                    }
                }
            }

            FLOAT draw_y_off = 0.0F;
            FLOAT slot_y_off = 0.0F;
            if (is_lbl)
            {
                DWRITE_TEXT_METRICS tm_draw{};
                if (SUCCEEDED(layout->GetMetrics(&tm_draw)))
                {
                    FLOAT base_y_off = 0.0F;
                    if (tm_draw.lineCount == 1U && spans.empty())
                    {
                        DWRITE_LINE_METRICS lm_draw{};
                        UINT32 lc_draw = 0U;
                        if (SUCCEEDED(layout->GetLineMetrics(&lm_draw, 1U, &lc_draw)) && lc_draw == 1U)
                        {
                            const FLOAT winui_base =
                                std::ceil(lm_draw.height) - std::round(lm_draw.height - lm_draw.baseline);
                            const FLOAT dwrite_base = std::round(lm_draw.baseline);
                            base_y_off = winui_base - dwrite_base;
                        }
                    }
                    else if (v_align == core::text_alignment::start && tm_draw.lineCount >= 2U)
                    {
                        if (max_h > tm_draw.height && (max_h - tm_draw.height) <= 2.5F)
                        {
                            base_y_off = std::min(0.45F, (max_h - tm_draw.height) * 0.6F);
                        }
                        else if (max_h < tm_draw.height &&
                                 !(n.is_prop_set(core::prop_id::max_lines) &&
                                   n.get<std::int32_t>(core::prop_id::max_lines) > 0))
                        {
                            base_y_off = 0.5F;
                        }
                    }
                    if (v_align == core::text_alignment::center || v_align == core::text_alignment::end)
                    {
                        FLOAT tb_h = std::ceil(tm_draw.height);
                        if (n.is_prop_set(core::prop_id::minimum_height_request))
                        {
                            const double mh = n.get<double>(core::prop_id::minimum_height_request);
                            if (std::isfinite(mh) && mh > 0.0)
                            {
                                tb_h = std::max(tb_h, static_cast<FLOAT>(mh * ui_scale));
                            }
                        }
                        slot_y_off = (v_align == core::text_alignment::center)
                                         ? std::round(std::max(0.0F, max_h - tb_h) * 0.5F)
                                         : std::max(0.0F, max_h - tb_h);
                    }
                    draw_y_off = slot_y_off + base_y_off;
                }
            }

            bool has_span_bg = false;
            for (const auto& rg : ranges)
            {
                if (rg.spec.background_color.a > 0.0F)
                {
                    has_span_bg = true;
                    break;
                }
            }
            if (has_span_bg)
            {
                struct line_y_span
                {
                    FLOAT y0{0.0F};
                    FLOAT y1{0.0F};
                };
                std::vector<line_y_span> line_spans;
                DWRITE_TEXT_METRICS tm_bg{};
                if (SUCCEEDED(layout->GetMetrics(&tm_bg)) && tm_bg.lineCount > 0U)
                {
                    std::vector<DWRITE_LINE_METRICS> lms_bg(tm_bg.lineCount);
                    UINT32 actual_lines = 0U;
                    if (SUCCEEDED(layout->GetLineMetrics(lms_bg.data(), tm_bg.lineCount, &actual_lines)) &&
                        actual_lines > 0U)
                    {
                        line_spans.reserve(actual_lines);
                        FLOAT cur_ly = rect.top + draw_y_off + tm_bg.top;
                        for (UINT32 li = 0U; li < actual_lines; ++li)
                        {
                            const FLOAT ly0 = cur_ly;
                            const FLOAT ly1 = cur_ly + lms_bg[li].height;
                            line_spans.push_back(line_y_span{ly0, ly1});
                            cur_ly = ly1;
                        }
                    }
                }
                for (const auto& rg : ranges)
                {
                    if (rg.spec.background_color.a <= 0.0F)
                    {
                        continue;
                    }
                    UINT32 actual_cnt = 0U;
                    (void)layout->HitTestTextRange(rg.start, rg.len, rect.left, rect.top + draw_y_off, nullptr, 0U,
                                                   &actual_cnt);
                    if (actual_cnt > 0U)
                    {
                        std::vector<DWRITE_HIT_TEST_METRICS> htm(actual_cnt);
                        if (SUCCEEDED(layout->HitTestTextRange(rg.start, rg.len, rect.left, rect.top + draw_y_off,
                                                               htm.data(), actual_cnt, &actual_cnt)))
                        {
                            if (auto bgb = create_solid_brush(rt, rg.spec.background_color))
                            {
                                for (UINT32 hi = 0U; hi < actual_cnt; ++hi)
                                {
                                    FLOAT ry0 = htm[hi].top;
                                    FLOAT ry1 = htm[hi].top + htm[hi].height;
                                    const FLOAT mid_y = htm[hi].top + htm[hi].height * 0.5F;
                                    for (const auto& ls : line_spans)
                                    {
                                        if (mid_y >= ls.y0 && mid_y <= ls.y1)
                                        {
                                            ry0 = std::floor(ls.y0);
                                            ry1 = std::ceil(ls.y1);
                                            break;
                                        }
                                    }
                                    const D2D1_RECT_F hr{std::floor(htm[hi].left), ry0,
                                                         std::ceil(htm[hi].left + htm[hi].width), ry1};
                                    rt->FillRectangle(hr, bgb.get());
                                }
                            }
                        }
                    }
                }
            }

            const DWRITE_TEXT_RANGE dummy_noop{};
            (void)dummy_noop;
            bool max_lines_clip_pushed = false;
            D2D1_RECT_F max_lines_clip_rect = rect;
            if (is_lbl && n.is_prop_set(core::prop_id::max_lines))
            {
                const std::int32_t ml = n.get<std::int32_t>(core::prop_id::max_lines);
                DWRITE_TEXT_METRICS tm_ml{};
                if (ml > 0 && SUCCEEDED(layout->GetMetrics(&tm_ml)) && tm_ml.lineCount > static_cast<UINT32>(ml))
                {
                    std::vector<DWRITE_LINE_METRICS> lms(tm_ml.lineCount);
                    UINT32 actual_lines = 0U;
                    if (SUCCEEDED(layout->GetLineMetrics(lms.data(), tm_ml.lineCount, &actual_lines)) &&
                        actual_lines >= static_cast<UINT32>(ml))
                    {
                        FLOAT sum_h = 0.0F;
                        for (UINT32 li = 0U; li < static_cast<UINT32>(ml); ++li)
                        {
                            sum_h += lms[li].height;
                        }
                        max_lines_clip_rect.bottom = std::min(rect.bottom, rect.top + slot_y_off + sum_h);
                    }
                }
            }
            const gfx::color tc =
                (!force_fallback_color && n.is_prop_set(core::prop_id::text_color) &&
                 n.get<gfx::color>(core::prop_id::text_color).a > 0.0F)
                    ? n.get<gfx::color>(core::prop_id::text_color)
                    : fallback_color;
            if (auto fg = create_solid_brush(rt, tc))
            {
                const D2D1_DRAW_TEXT_OPTIONS draw_opts =
                    (is_lbl && !is_trunc && lbm != core::line_break_mode::no_wrap &&
                     (attrs_bits & static_cast<std::uint8_t>(core::font_attributes::italic)) != 0U)
                        ? D2D1_DRAW_TEXT_OPTIONS_NONE
                        : D2D1_DRAW_TEXT_OPTIONS_CLIP;
                if (max_lines_clip_rect.bottom < rect.bottom)
                {
                    rt->PushAxisAlignedClip(max_lines_clip_rect, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                    max_lines_clip_pushed = true;
                }
                bool sb_italic_clip_pushed = false;
                if (n.kind() == core::control_kind::search_bar && !force_fallback_color &&
                    h_align == core::text_alignment::start &&
                    (attrs_bits & static_cast<std::uint8_t>(core::font_attributes::italic)) != 0U)
                {
                    DWRITE_TEXT_METRICS tm_sb{};
                    if (SUCCEEDED(layout->GetMetrics(&tm_sb)) && tm_sb.width > 0.0F)
                    {
                        const FLOAT sb_clip_r = std::min(rect.right, rect.left + std::ceil(tm_sb.width));
                        if (sb_clip_r < rect.right)
                        {
                            rt->PushAxisAlignedClip(D2D1_RECT_F{rect.left, rect.top, sb_clip_r, rect.bottom},
                                                    D2D1_ANTIALIAS_MODE_ALIASED);
                            sb_italic_clip_pushed = true;
                        }
                    }
                }
                const bool use_winui_300_quant =
                    (full_text.size() > 1U &&
                     ((base_decs == 0U && spans.empty() && n.kind() == core::control_kind::button && cs == 0.0 &&
                       snap_center_x) ||
                      (is_lbl && !n.is_prop_set(core::prop_id::max_lines) &&
                       (lbm == core::line_break_mode::no_wrap || cs > 0.0 || !spans.empty() || base_decs != 0U))));
                FLOAT draw_x_off = 0.0F;
                if (snap_center_x && h_align == core::text_alignment::center)
                {
                    DWRITE_TEXT_METRICS tm_snap{};
                    if (SUCCEEDED(layout->GetMetrics(&tm_snap)) && tm_snap.lineCount == 1U && tm_snap.left > 0.0F)
                    {
                        const FLOAT abs_left = rect.left + tm_snap.left;
                        if (use_winui_300_quant)
                        {
                            winui_text_dpi_renderer qmeas(nullptr, nullptr, true);
                            (void)layout->Draw(nullptr, &qmeas, 0.0F, 0.0F);
                            if (qmeas.total_ideal() > 0L)
                            {
                                const FLOAT q_w = static_cast<FLOAT>(qmeas.total_ideal()) / 300.0F;
                                const FLOAT abs_q = rect.left + (max_w - q_w) * 0.5F;
                                draw_x_off = std::round(abs_q) - abs_left;
                            }
                            else
                            {
                                draw_x_off = std::round(abs_left) - abs_left;
                            }
                        }
                        else
                        {
                            draw_x_off = std::round(abs_left) - abs_left;
                        }
                    }
                }
                draw_x_off += subpixel_x;
                if (out_ink_rect != nullptr)
                {
                    DWRITE_OVERHANG_METRICS om{};
                    if (SUCCEEDED(layout->GetOverhangMetrics(&om)))
                    {
                        *out_ink_rect = D2D1_RECT_F{
                            rect.left + draw_x_off - om.left,
                            rect.top + draw_y_off - om.top,
                            rect.left + draw_x_off + max_w + om.right,
                            rect.top + draw_y_off + max_h + om.bottom,
                        };
                    }
                }
                if (out_baseline_unsnap != nullptr || out_baseline_local_y != nullptr)
                {
                    DWRITE_TEXT_METRICS tm_bl{};
                    if (SUCCEEDED(layout->GetMetrics(&tm_bl)) && tm_bl.lineCount == 1U)
                    {
                        DWRITE_LINE_METRICS lm_bl{};
                        UINT32 lc_bl = 0U;
                        if (SUCCEEDED(layout->GetLineMetrics(&lm_bl, 1U, &lc_bl)) && lc_bl == 1U)
                        {
                            const FLOAT base_local = draw_y_off + tm_bl.top + lm_bl.baseline;
                            const FLOAT y_base = rect.top + base_local;
                            if (out_baseline_unsnap != nullptr)
                            {
                                *out_baseline_unsnap = y_base - std::round(y_base);
                            }
                            if (out_baseline_local_y != nullptr)
                            {
                                *out_baseline_local_y = base_local;
                            }
                        }
                    }
                }
                if (use_winui_300_quant)
                {
                    const bool push_clip = (draw_opts == D2D1_DRAW_TEXT_OPTIONS_CLIP);
                    if (push_clip)
                    {
                        rt->PushAxisAlignedClip(rect, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                    }
                    winui_text_dpi_renderer qrend(rt, fg.get());
                    (void)layout->Draw(nullptr, &qrend, rect.left + draw_x_off, rect.top + draw_y_off);
                    if (push_clip)
                    {
                        rt->PopAxisAlignedClip();
                    }
                }
                else
                {
                    const bool justify_clip =
                        (h_align == core::text_alignment::justify && draw_opts == D2D1_DRAW_TEXT_OPTIONS_CLIP);
                    if (justify_clip)
                    {
                        rt->PushAxisAlignedClip(rect, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                    }
                    rt->DrawTextLayout(D2D1_POINT_2F{rect.left + draw_x_off, rect.top + draw_y_off}, layout.get(),
                                       fg.get(), draw_opts);
                    if (justify_clip)
                    {
                        rt->PopAxisAlignedClip();
                    }
                }
                if (sb_italic_clip_pushed)
                {
                    rt->PopAxisAlignedClip();
                }
                if (max_lines_clip_pushed)
                {
                    rt->PopAxisAlignedClip();
                }
            }
        }

        [[nodiscard]] IDWriteFactory* shared_dwrite_factory() noexcept
        {
            static IDWriteFactory* s_dw = []() -> IDWriteFactory* {
                IDWriteFactory* raw = nullptr;
                if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                               reinterpret_cast<IUnknown**>(&raw))))
                {
                    return nullptr;
                }
                return raw;
            }();
            return s_dw;
        }

        [[nodiscard]] bool iequals_wide(std::wstring_view a, std::wstring_view b) noexcept
        {
            if (a.size() != b.size())
            {
                return false;
            }
            for (std::size_t i = 0; i < a.size(); ++i)
            {
                const wchar_t ca = (a[i] >= L'A' && a[i] <= L'Z') ? static_cast<wchar_t>(a[i] + 32) : a[i];
                const wchar_t cb = (b[i] >= L'A' && b[i] <= L'Z') ? static_cast<wchar_t>(b[i] + 32) : b[i];
                if (ca != cb)
                {
                    return false;
                }
            }
            return true;
        }

        [[nodiscard]] com_ptr<IDWriteFontCollection1> load_bundled_dwrite_fonts(IDWriteFactory* dw,
                                                                               const ui::ui_context* ctx)
        {
            com_ptr<IDWriteFontCollection1> coll;
            if (dw == nullptr || ctx == nullptr || ctx->asset_root.empty())
            {
                return coll;
            }
            com_ptr<IDWriteFactory5> dw5;
            if (FAILED(dw->QueryInterface(__uuidof(IDWriteFactory5), dw5.put_void())) || !dw5)
            {
                return coll;
            }
            com_ptr<IDWriteFontSetBuilder1> builder;
            if (FAILED(dw5->CreateFontSetBuilder(builder.put())) || !builder)
            {
                return coll;
            }
            bool any_font = false;
            std::error_code ec;
            const std::filesystem::path fonts_dir = std::filesystem::path(ctx->asset_root) / "Fonts";
            if (std::filesystem::is_directory(fonts_dir, ec))
            {
                for (const auto& entry : std::filesystem::directory_iterator(fonts_dir, ec))
                {
                    if (ec)
                    {
                        break;
                    }
                    if (!entry.is_regular_file(ec))
                    {
                        continue;
                    }
                    const std::wstring ext = entry.path().extension().wstring();
                    if (!iequals_wide(ext, L".ttf") && !iequals_wide(ext, L".otf"))
                    {
                        continue;
                    }
                    com_ptr<IDWriteFontFile> ff;
                    if (SUCCEEDED(dw5->CreateFontFileReference(entry.path().c_str(), nullptr, ff.put())) && ff &&
                        SUCCEEDED(builder->AddFontFile(ff.get())))
                    {
                        any_font = true;
                    }
                }
            }
            if (!any_font)
            {
                return coll;
            }
            com_ptr<IDWriteFontSet> fset;
            if (SUCCEEDED(builder->CreateFontSet(fset.put())) && fset)
            {
                (void)dw5->CreateFontCollectionFromFontSet(fset.get(), coll.put());
            }
            return coll;
        }

        [[nodiscard]] bool create_font_image_layout(IDWriteFactory* dw, const ui::ui_context* ctx,
                                                    const core::image_source_spec& sp,
                                                    com_ptr<IDWriteTextLayout>& out_layout, FLOAT& out_canvas_w,
                                                    FLOAT& out_canvas_h, FLOAT& out_offset_x, FLOAT& out_offset_y)
        {
            if (dw == nullptr || sp.font_glyph.empty())
            {
                return false;
            }
            const std::wstring glyph = to_wide_checked(sp.font_glyph);
            if (glyph.empty())
            {
                return false;
            }
            UINT32 first_cp = static_cast<UINT32>(glyph[0]);
            if (glyph.size() >= 2U && glyph[0] >= 0xD800U && glyph[0] <= 0xDBFFU && glyph[1] >= 0xDC00U &&
                glyph[1] <= 0xDFFFU)
            {
                first_cp = 0x10000U + ((static_cast<UINT32>(glyph[0]) - 0xD800U) << 10U) +
                           (static_cast<UINT32>(glyph[1]) - 0xDC00U);
            }

            std::wstring family = !sp.font_family.empty() ? to_wide_checked(sp.font_family)
                                                          : std::wstring(L"Segoe UI Variable Text");
            com_ptr<IDWriteFontCollection1> custom_coll = load_bundled_dwrite_fonts(dw, ctx);
            IDWriteFontCollection* use_coll = nullptr;
            com_ptr<IDWriteFontFamily> matched_family;

            if (custom_coll)
            {
                UINT32 fam_idx = 0U;
                BOOL exists = FALSE;
                if (SUCCEEDED(custom_coll->FindFamilyName(family.c_str(), &fam_idx, &exists)) && exists != FALSE)
                {
                    use_coll = custom_coll.get();
                    (void)custom_coll->GetFontFamily(fam_idx, matched_family.put());
                }
                else
                {
                    const UINT32 fcount = custom_coll->GetFontFamilyCount();
                    for (UINT32 idx = 0U; idx < fcount && use_coll == nullptr; ++idx)
                    {
                        com_ptr<IDWriteFontFamily> ff;
                        if (FAILED(custom_coll->GetFontFamily(idx, ff.put())) || !ff)
                        {
                            continue;
                        }
                        com_ptr<IDWriteLocalizedStrings> names;
                        if (FAILED(ff->GetFamilyNames(names.put())) || !names)
                        {
                            continue;
                        }
                        const UINT32 ncnt = names->GetCount();
                        for (UINT32 ni = 0U; ni < ncnt; ++ni)
                        {
                            UINT32 slen = 0U;
                            if (FAILED(names->GetStringLength(ni, &slen)) || slen == 0U)
                            {
                                continue;
                            }
                            std::wstring cand(static_cast<std::size_t>(slen) + 1U, L'\0');
                            if (SUCCEEDED(names->GetString(ni, cand.data(), slen + 1U)))
                            {
                                cand.resize(static_cast<std::size_t>(slen));
                                if (iequals_wide(cand, family))
                                {
                                    family = cand;
                                    use_coll = custom_coll.get();
                                    matched_family = std::move(ff);
                                    break;
                                }
                            }
                        }
                    }
                }
            }

            if (use_coll == nullptr && !sp.font_family.empty())
            {
                com_ptr<IDWriteFontCollection> sys_coll;
                if (SUCCEEDED(dw->GetSystemFontCollection(sys_coll.put(), FALSE)) && sys_coll)
                {
                    UINT32 fam_idx = 0U;
                    BOOL exists = FALSE;
                    if (SUCCEEDED(sys_coll->FindFamilyName(family.c_str(), &fam_idx, &exists)) && exists != FALSE)
                    {
                        (void)sys_coll->GetFontFamily(fam_idx, matched_family.put());
                    }
                }
            }

            if (!sp.font_family.empty() && matched_family)
            {
                com_ptr<IDWriteFont> font;
                BOOL has_char = FALSE;
                if (SUCCEEDED(matched_family->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                                                   DWRITE_FONT_STYLE_NORMAL, font.put())) &&
                    font && SUCCEEDED(font->HasCharacter(first_cp, &has_char)) && has_char == FALSE)
                {
                    return false;
                }
            }

            const FLOAT fsize = static_cast<FLOAT>(sp.font_size > 0.0 ? sp.font_size : 30.0);
            com_ptr<IDWriteTextFormat> fmt;
            if (FAILED(dw->CreateTextFormat(family.c_str(), use_coll, DWRITE_FONT_WEIGHT_NORMAL,
                                            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, fsize, L"en-US",
                                            fmt.put())) ||
                !fmt)
            {
                return false;
            }
            (void)fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            (void)fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

            if (FAILED(dw->CreateTextLayout(glyph.c_str(), static_cast<UINT32>(glyph.size()), fmt.get(), fsize, fsize,
                                            out_layout.put())) ||
                !out_layout)
            {
                return false;
            }

            DWRITE_TEXT_METRICS tm{};
            if (FAILED(out_layout->GetMetrics(&tm)))
            {
                return false;
            }
            DWRITE_OVERHANG_METRICS ov{};
            if (SUCCEEDED(out_layout->GetOverhangMetrics(&ov)))
            {
                const FLOAT ink_left = -ov.left;
                const FLOAT ink_top = -ov.top;
                const FLOAT ink_w = fsize + ov.left + ov.right;
                const FLOAT ink_h = fsize + ov.top + ov.bottom;
                if (ink_w > 0.5F && ink_h > 0.5F)
                {
                    out_canvas_w = ink_w + 2.0F;
                    out_canvas_h = ink_h;
                    out_offset_x = -ink_left + 1.0F;
                    out_offset_y = -ink_top;
                    return true;
                }
            }
            out_canvas_w = std::max(1.0F, tm.widthIncludingTrailingWhitespace + 2.0F);
            out_canvas_h = std::max(1.0F, tm.height + 2.0F);
            out_offset_x = -tm.left + 1.0F;
            out_offset_y = -tm.top + 1.0F;
            return true;
        }

        [[nodiscard]] std::string format_maui_date_win(std::string_view date_text, std::string_view min_date,
                                                       std::string_view max_date, std::string_view fmt)
        {
            auto parse_ymd = [](std::string_view sv, int& y, int& m, int& d) -> bool {
                if (sv.empty())
                {
                    return false;
                }
                const std::size_t s1 = sv.find('/');
                const std::size_t d1 = sv.find('-');
                auto parse_i = [](std::string_view p, int& out) -> bool {
                    std::int32_t v = 0;
                    if (!core::parse_exact_sv(p, v))
                    {
                        return false;
                    }
                    out = v;
                    return true;
                };
                if (s1 != std::string_view::npos)
                {
                    const std::size_t s2 = sv.find('/', s1 + 1);
                    return s2 != std::string_view::npos && parse_i(sv.substr(0, s1), m) &&
                           parse_i(sv.substr(s1 + 1, s2 - s1 - 1), d) && parse_i(sv.substr(s2 + 1), y);
                }
                if (d1 != std::string_view::npos)
                {
                    const std::size_t d2 = sv.find('-', d1 + 1);
                    return d2 != std::string_view::npos && parse_i(sv.substr(0, d1), y) &&
                           parse_i(sv.substr(d1 + 1, d2 - d1 - 1), m) && parse_i(sv.substr(d2 + 1), d);
                }
                return false;
            };
            int y = 0;
            int m = 0;
            int d = 0;
            if (!parse_ymd(date_text, y, m, d))
            {
                const std::time_t now = std::time(nullptr);
                std::tm local_tm{};
                if (localtime_s(&local_tm, &now) == 0)
                {
                    y = local_tm.tm_year + 1900;
                    m = local_tm.tm_mon + 1;
                    d = local_tm.tm_mday;
                }
                else
                {
                    y = 2026;
                    m = 1;
                    d = 1;
                }
            }
            const int key = y * 10000 + m * 100 + d;
            int min_y = 0;
            int min_m = 0;
            int min_d = 0;
            if (parse_ymd(min_date, min_y, min_m, min_d) && key < (min_y * 10000 + min_m * 100 + min_d))
            {
                y = min_y;
                m = min_m;
                d = min_d;
            }
            int max_y = 0;
            int max_m = 0;
            int max_d = 0;
            if (parse_ymd(max_date, max_y, max_m, max_d) &&
                (y * 10000 + m * 100 + d) > (max_y * 10000 + max_m * 100 + max_d))
            {
                y = max_y;
                m = max_m;
                d = max_d;
            }
            char buf[64]{};
            if (fmt == "yyyy/MM/dd")
            {
                std::snprintf(buf, sizeof(buf), "%04d/%02d/%02d", y, m, d);
            }
            else if (fmt == "MM/dd/yyyy")
            {
                std::snprintf(buf, sizeof(buf), "%02d/%02d/%04d", m, d, y);
            }
            else
            {
                std::snprintf(buf, sizeof(buf), "%d/%d/%04d", m, d, y);
            }
            return std::string(buf);
        }

        [[nodiscard]] std::string format_maui_time_win(std::string_view time_text, std::string_view fmt)
        {
            int h = 0;
            int m = 0;
            int s = 0;
            if (!time_text.empty())
            {
                const std::size_t c1 = time_text.find(':');
                if (c1 != std::string_view::npos)
                {
                    std::int32_t vh = 0;
                    std::int32_t vm = 0;
                    std::int32_t vs = 0;
                    const std::size_t c2 = time_text.find(':', c1 + 1);
                    if (core::parse_exact_sv(time_text.substr(0, c1), vh))
                    {
                        h = std::clamp(static_cast<int>(vh), 0, 23);
                    }
                    if (c2 != std::string_view::npos)
                    {
                        if (core::parse_exact_sv(time_text.substr(c1 + 1, c2 - c1 - 1), vm))
                        {
                            m = std::clamp(static_cast<int>(vm), 0, 59);
                        }
                        if (core::parse_exact_sv(time_text.substr(c2 + 1), vs))
                        {
                            s = std::clamp(static_cast<int>(vs), 0, 59);
                        }
                    }
                    else if (core::parse_exact_sv(time_text.substr(c1 + 1), vm))
                    {
                        m = std::clamp(static_cast<int>(vm), 0, 59);
                    }
                }
            }
            char buf[64]{};
            if (fmt == "HH:mm")
            {
                std::snprintf(buf, sizeof(buf), "%02d:%02d", h, m);
            }
            else if (fmt == "T")
            {
                const int h12 = (h % 12 == 0) ? 12 : (h % 12);
                std::snprintf(buf, sizeof(buf), "%d:%02d:%02d %s", h12, m, s, h >= 12 ? "PM" : "AM");
            }
            else
            {
                const int h12 = (h % 12 == 0) ? 12 : (h % 12);
                std::snprintf(buf, sizeof(buf), "%d:%02d %s", h12, m, h >= 12 ? "PM" : "AM");
            }
            return std::string(buf);
        }

        [[nodiscard]] com_ptr<ID2D1PathGeometry> build_d2d_path_geometry(ID2D1Factory* factory, const gfx::path& p,
                                                                           FLOAT sx, FLOAT sy, FLOAT tx, FLOAT ty,
                                                                           D2D1_FILL_MODE fill_mode)
        {
            com_ptr<ID2D1PathGeometry> pg;
            com_ptr<ID2D1GeometrySink> sink;
            if (factory == nullptr || FAILED(factory->CreatePathGeometry(pg.put())) || !pg ||
                FAILED(pg->Open(sink.put())) || !sink)
            {
                return {};
            }
            sink->SetFillMode(fill_mode);
            bool figure_open = false;
            auto close_cur = [&](bool closed) {
                if (figure_open)
                {
                    sink->EndFigure(closed ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
                    figure_open = false;
                }
            };
            auto map_pt = [&](gfx::point pt) -> D2D1_POINT_2F {
                return D2D1_POINT_2F{tx + static_cast<FLOAT>(pt.x) * sx, ty + static_cast<FLOAT>(pt.y) * sy};
            };
            const auto& ops = p.operations();
            const auto& pts = p.points();
            std::size_t pi = 0U;
            for (const auto op : ops)
            {
                switch (op)
                {
                    case gfx::path_op::move:
                        if (pi < pts.size())
                        {
                            close_cur(false);
                            sink->BeginFigure(map_pt(pts[pi]), D2D1_FIGURE_BEGIN_FILLED);
                            figure_open = true;
                            ++pi;
                        }
                        break;
                    case gfx::path_op::line:
                        if (pi < pts.size() && figure_open)
                        {
                            sink->AddLine(map_pt(pts[pi]));
                            ++pi;
                        }
                        break;
                    case gfx::path_op::quad:
                        if (pi + 1U < pts.size() && figure_open)
                        {
                            sink->AddQuadraticBezier(
                                D2D1_QUADRATIC_BEZIER_SEGMENT{map_pt(pts[pi]), map_pt(pts[pi + 1U])});
                            pi += 2U;
                        }
                        break;
                    case gfx::path_op::cubic:
                        if (pi + 2U < pts.size() && figure_open)
                        {
                            sink->AddBezier(D2D1_BEZIER_SEGMENT{map_pt(pts[pi]), map_pt(pts[pi + 1U]),
                                                                map_pt(pts[pi + 2U])});
                            pi += 3U;
                        }
                        break;
                    case gfx::path_op::close:
                        close_cur(true);
                        break;
                }
            }
            close_cur(false);
            if (FAILED(sink->Close()))
            {
                return {};
            }
            return pg;
        }

        [[nodiscard]] bool is_leaf_dimmable_control(core::control_kind k) noexcept
        {
            switch (k)
            {
                case core::control_kind::button:
                case core::control_kind::image_button:
                case core::control_kind::entry:
                case core::control_kind::editor:
                case core::control_kind::search_bar:
                case core::control_kind::picker:
                case core::control_kind::date_picker:
                case core::control_kind::time_picker:
                case core::control_kind::check_box:
                case core::control_kind::radio_button:
                case core::control_kind::switch_control:
                case core::control_kind::slider:
                case core::control_kind::stepper:
                case core::control_kind::activity_indicator:
                case core::control_kind::image:
                case core::control_kind::text_cell:
                case core::control_kind::entry_cell:
                case core::control_kind::switch_cell:
                    return true;
                default:
                    return false;
            }
        }

        [[nodiscard]] com_ptr<ID2D1Geometry> build_geometry_from_ref(ID2D1Factory* factory,
                                                                     const core::geometry_ref& shape,
                                                                     gfx::corner_radius fallback_cr, FLOAT x_off,
                                                                     FLOAT y_off, FLOAT w, FLOAT h, FLOAT inset)
        {
            com_ptr<ID2D1Geometry> out;
            if (factory == nullptr || w <= 0.0F || h <= 0.0F)
            {
                return out;
            }
            const FLOAT l = x_off + inset;
            const FLOAT t = y_off + inset;
            const FLOAT r = x_off + std::max(inset, w - inset);
            const FLOAT b = y_off + std::max(inset, h - inset);
            const core::geometry_kind gk = shape.ptr ? shape.ptr->kind : core::geometry_kind::round_rectangle;
            if (gk == core::geometry_kind::rectangle)
            {
                com_ptr<ID2D1RectangleGeometry> rg;
                if (SUCCEEDED(factory->CreateRectangleGeometry(D2D1_RECT_F{l, t, r, b}, rg.put())) && rg)
                {
                    rg->QueryInterface(__uuidof(ID2D1Geometry), out.put_void());
                }
                return out;
            }
            if (gk == core::geometry_kind::ellipse)
            {
                const FLOAT rx = std::max(0.5F, (r - l) * 0.5F);
                const FLOAT ry = std::max(0.5F, (b - t) * 0.5F);
                const FLOAT cx = l + rx;
                const FLOAT cy = t + ry;
                constexpr FLOAT k_ratio = 0.551784777779014F;
                const FLOAT ox = rx * k_ratio;
                const FLOAT oy = ry * k_ratio;
                com_ptr<ID2D1PathGeometry> pg;
                com_ptr<ID2D1GeometrySink> sink;
                if (SUCCEEDED(factory->CreatePathGeometry(pg.put())) && pg &&
                    SUCCEEDED(pg->Open(sink.put())) && sink)
                {
                    sink->SetFillMode(D2D1_FILL_MODE_WINDING);
                    sink->BeginFigure(D2D1_POINT_2F{l, cy}, D2D1_FIGURE_BEGIN_FILLED);
                    sink->AddBezier(D2D1_BEZIER_SEGMENT{D2D1_POINT_2F{l, cy - oy},
                                                        D2D1_POINT_2F{cx - ox, t},
                                                        D2D1_POINT_2F{cx, t}});
                    sink->AddBezier(D2D1_BEZIER_SEGMENT{D2D1_POINT_2F{cx + ox, t},
                                                        D2D1_POINT_2F{r, cy - oy},
                                                        D2D1_POINT_2F{r, cy}});
                    sink->AddBezier(D2D1_BEZIER_SEGMENT{D2D1_POINT_2F{r, cy + oy},
                                                        D2D1_POINT_2F{cx + ox, b},
                                                        D2D1_POINT_2F{cx, b}});
                    sink->AddBezier(D2D1_BEZIER_SEGMENT{D2D1_POINT_2F{cx - ox, b},
                                                        D2D1_POINT_2F{l, cy + oy},
                                                        D2D1_POINT_2F{l, cy}});
                    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                    if (SUCCEEDED(sink->Close()))
                    {
                        pg->QueryInterface(__uuidof(ID2D1Geometry), out.put_void());
                    }
                }
                return out;
            }
            if (gk == core::geometry_kind::polygon && shape.ptr && !shape.ptr->points.empty())
            {
                gfx::path poly;
                poly.move_to(shape.ptr->points[0].x, shape.ptr->points[0].y);
                for (std::size_t i = 1; i < shape.ptr->points.size(); ++i)
                {
                    poly.line_to(shape.ptr->points[i].x, shape.ptr->points[i].y);
                }
                poly.close();
                const gfx::rect pb = poly.bounds();
                const FLOAT box_w = std::max(0.0F, r - l);
                const FLOAT box_h = std::max(0.0F, b - t);
                FLOAT tx = 0.0F;
                FLOAT ty = 0.0F;
                if (pb.x < 0.0)
                {
                    tx = static_cast<FLOAT>(-pb.x);
                }
                else if (pb.x + pb.width > static_cast<double>(box_w))
                {
                    tx = box_w - static_cast<FLOAT>(pb.x + pb.width);
                }
                if (pb.y < 0.0)
                {
                    ty = static_cast<FLOAT>(-pb.y);
                }
                else if (pb.y + pb.height > static_cast<double>(box_h))
                {
                    ty = box_h - static_cast<FLOAT>(pb.y + pb.height);
                }
                if (auto pg = build_d2d_path_geometry(factory, poly, 1.0F, 1.0F, l + tx, t + ty,
                                                      D2D1_FILL_MODE_ALTERNATE))
                {
                    pg->QueryInterface(__uuidof(ID2D1Geometry), out.put_void());
                }
                return out;
            }
            if (gk == core::geometry_kind::path_data && shape.ptr)
            {
                if (const auto parsed = gfx::path::try_parse_svg(shape.ptr->path_data))
                {
                    const gfx::rect pb = parsed->bounds();
                    const FLOAT sx = (pb.width > 0.001) ? ((r - l) / static_cast<FLOAT>(pb.width)) : 1.0F;
                    const FLOAT sy = (pb.height > 0.001) ? ((b - t) / static_cast<FLOAT>(pb.height)) : 1.0F;
                    if (auto pg = build_d2d_path_geometry(
                            factory, *parsed, sx, sy, l - static_cast<FLOAT>(pb.x) * sx,
                            t - static_cast<FLOAT>(pb.y) * sy, D2D1_FILL_MODE_WINDING))
                    {
                        pg->QueryInterface(__uuidof(ID2D1Geometry), out.put_void());
                    }
                    return out;
                }
            }
            const gfx::corner_radius cr =
                (shape.ptr && gk == core::geometry_kind::round_rectangle) ? shape.ptr->corner_radius : fallback_cr;
            const FLOAT bw_box = std::max(0.0F, r - l);
            const FLOAT bh_box = std::max(0.0F, b - t);
            const bool scale_from_outer =
                (inset > 0.0F && inset <= 0.51F && w > 0.0F && h > 0.0F && bw_box > 0.0F && bh_box > 0.0F);
            const FLOAT base_w = scale_from_outer ? w : bw_box;
            const FLOAT base_h = scale_from_outer ? h : bh_box;
            const FLOAT max_r = std::min(base_w, base_h) * 0.5F;
            FLOAT tl = std::clamp(static_cast<FLOAT>(cr.top_left), 0.0F, max_r);
            FLOAT tr = std::clamp(static_cast<FLOAT>(cr.top_right), 0.0F, max_r);
            FLOAT br = std::clamp(static_cast<FLOAT>(cr.bottom_right), 0.0F, max_r);
            FLOAT bl = std::clamp(static_cast<FLOAT>(cr.bottom_left), 0.0F, max_r);
            FLOAT scale_r = 1.0F;
            auto clamp_edge = [&](FLOAT sum, FLOAT edge) {
                if (sum > edge && sum > 0.0001F)
                {
                    scale_r = std::min(scale_r, edge / sum);
                }
            };
            clamp_edge(tl + tr, base_w);
            clamp_edge(bl + br, base_w);
            clamp_edge(tl + bl, base_h);
            clamp_edge(tr + br, base_h);
            tl *= scale_r;
            tr *= scale_r;
            br *= scale_r;
            bl *= scale_r;

            if (tl <= 0.0F && tr <= 0.0F && br <= 0.0F && bl <= 0.0F)
            {
                com_ptr<ID2D1RectangleGeometry> rg;
                if (SUCCEEDED(factory->CreateRectangleGeometry(D2D1_RECT_F{l, t, r, b}, rg.put())) && rg)
                {
                    rg->QueryInterface(__uuidof(ID2D1Geometry), out.put_void());
                }
                return out;
            }
            com_ptr<ID2D1PathGeometry> pg;
            com_ptr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(factory->CreatePathGeometry(pg.put())) && pg && SUCCEEDED(pg->Open(sink.put())) && sink)
            {
                constexpr FLOAT k_ratio = 0.551784777779014F;
                const FLOAT sx_r = scale_from_outer ? (bw_box / w) : 1.0F;
                const FLOAT sy_r = scale_from_outer ? (bh_box / h) : 1.0F;
                const FLOAT tl_x = tl * sx_r;
                const FLOAT tl_y = tl * sy_r;
                const FLOAT tr_x = tr * sx_r;
                const FLOAT tr_y = tr * sy_r;
                const FLOAT br_x = br * sx_r;
                const FLOAT br_y = br * sy_r;
                const FLOAT bl_x = bl * sx_r;
                const FLOAT bl_y = bl * sy_r;
                const FLOAT tl_off_x = tl_x - tl_x * k_ratio;
                const FLOAT tl_off_y = tl_y - tl_y * k_ratio;
                const FLOAT tr_off_x = tr_x - tr_x * k_ratio;
                const FLOAT tr_off_y = tr_y - tr_y * k_ratio;
                const FLOAT br_off_x = br_x - br_x * k_ratio;
                const FLOAT br_off_y = br_y - br_y * k_ratio;
                const FLOAT bl_off_x = bl_x - bl_x * k_ratio;
                const FLOAT bl_off_y = bl_y - bl_y * k_ratio;
                sink->SetFillMode(D2D1_FILL_MODE_WINDING);
                sink->BeginFigure(D2D1_POINT_2F{l, t + tl_y}, D2D1_FIGURE_BEGIN_FILLED);
                sink->AddBezier(D2D1_BEZIER_SEGMENT{D2D1_POINT_2F{l, t + tl_off_y},
                                                    D2D1_POINT_2F{l + tl_off_x, t},
                                                    D2D1_POINT_2F{l + tl_x, t}});
                sink->AddLine(D2D1_POINT_2F{r - tr_x, t});
                sink->AddBezier(D2D1_BEZIER_SEGMENT{D2D1_POINT_2F{r - tr_off_x, t},
                                                    D2D1_POINT_2F{r, t + tr_off_y},
                                                    D2D1_POINT_2F{r, t + tr_y}});
                sink->AddLine(D2D1_POINT_2F{r, b - br_y});
                sink->AddBezier(D2D1_BEZIER_SEGMENT{D2D1_POINT_2F{r, b - br_off_y},
                                                    D2D1_POINT_2F{r - br_off_x, b},
                                                    D2D1_POINT_2F{r - br_x, b}});
                sink->AddLine(D2D1_POINT_2F{l + bl_x, b});
                sink->AddBezier(D2D1_BEZIER_SEGMENT{D2D1_POINT_2F{l + bl_off_x, b},
                                                    D2D1_POINT_2F{l, b - bl_off_y},
                                                    D2D1_POINT_2F{l, b - bl_y}});
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                if (SUCCEEDED(sink->Close()))
                {
                    pg->QueryInterface(__uuidof(ID2D1Geometry), out.put_void());
                }
            }
            return out;
        }

        [[nodiscard]] double resolve_border_thickness(const ui::node& n, bool default_button_chrome) noexcept
        {
            if (n.is_prop_set(core::prop_id::stroke_thickness))
            {
                return n.get<double>(core::prop_id::stroke_thickness);
            }
            if (n.is_prop_set(core::prop_id::border_width))
            {
                return n.get<double>(core::prop_id::border_width);
            }
            if (default_button_chrome || n.kind() == core::control_kind::border)
            {
                return 1.0;
            }
            if (n.kind() == core::control_kind::button && n.is_prop_set(core::prop_id::border_color) &&
                n.get<gfx::color>(core::prop_id::border_color).a > 0.0F)
            {
                return 1.0;
            }
            if (n.kind() == core::control_kind::frame)
            {
                const bool has_explicit_stroke =
                    n.is_prop_set(core::prop_id::stroke) ||
                    (n.is_prop_set(core::prop_id::border_color) &&
                     n.get<gfx::color>(core::prop_id::border_color).a > 0.0F);
                return has_explicit_stroke ? 1.0 : 0.0;
            }
            return 0.0;
        }

        struct d2d_clip_guard
        {
            ID2D1RenderTarget* rt{nullptr};
            com_ptr<ID2D1Layer> layer;
            bool used_layer{false};

            d2d_clip_guard(ID2D1RenderTarget* target, ID2D1Factory* factory, const D2D1_RECT_F& rect, FLOAT radius)
                : rt(target)
            {
                if (radius > 0.0F && factory != nullptr)
                {
                    com_ptr<ID2D1RoundedRectangleGeometry> geom;
                    if (SUCCEEDED(factory->CreateRoundedRectangleGeometry(D2D1_ROUNDED_RECT{rect, radius, radius},
                                                                          geom.put())) &&
                        geom && SUCCEEDED(rt->CreateLayer(layer.put())) && layer)
                    {
                        D2D1_LAYER_PARAMETERS lp{};
                        lp.contentBounds = rect;
                        lp.geometricMask = geom.get();
                        lp.maskAntialiasMode = D2D1_ANTIALIAS_MODE_PER_PRIMITIVE;
                        lp.maskTransform = D2D1_MATRIX_3X2_F{1.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F};
                        lp.opacity = 1.0F;
                        lp.opacityBrush = nullptr;
                        lp.layerOptions = D2D1_LAYER_OPTIONS_NONE;
                        rt->PushLayer(&lp, layer.get());
                        used_layer = true;
                        return;
                    }
                }
                rt->PushAxisAlignedClip(rect, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            }

            d2d_clip_guard(const d2d_clip_guard&) = delete;
            d2d_clip_guard& operator=(const d2d_clip_guard&) = delete;

            ~d2d_clip_guard()
            {
                if (used_layer)
                {
                    rt->PopLayer();
                }
                else
                {
                    rt->PopAxisAlignedClip();
                }
            }
        };

        [[nodiscard]] com_ptr<ID2D1Geometry> simplify_rounded_rect_dwmcore(
            ID2D1Factory* factory, const D2D1_ROUNDED_RECT& rr, FLOAT tol = 0.5F)
        {
            com_ptr<ID2D1Geometry> out;
            if (factory == nullptr)
            {
                return out;
            }
            com_ptr<ID2D1RoundedRectangleGeometry> rr_geom;
            if (FAILED(factory->CreateRoundedRectangleGeometry(rr, rr_geom.put())) || !rr_geom)
            {
                return out;
            }
            com_ptr<ID2D1PathGeometry> pg;
            com_ptr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(factory->CreatePathGeometry(pg.put())) && pg &&
                SUCCEEDED(pg->Open(sink.put())) && sink &&
                SUCCEEDED(rr_geom->Simplify(D2D1_GEOMETRY_SIMPLIFICATION_OPTION_LINES, nullptr, tol, sink.get())) &&
                SUCCEEDED(sink->Close()))
            {
                (void)pg->QueryInterface(__uuidof(ID2D1Geometry), out.put_void());
            }
            if (!out)
            {
                (void)rr_geom->QueryInterface(__uuidof(ID2D1Geometry), out.put_void());
            }
            return out;
        }

        [[nodiscard]] com_ptr<ID2D1Geometry> build_border_geometry(ID2D1Factory* factory, const ui::node& n,
                                                                     FLOAT x_off, FLOAT y_off, FLOAT w, FLOAT h,
                                                                     FLOAT inset)
        {
            return build_geometry_from_ref(factory, n.get<core::geometry_ref>(core::prop_id::stroke_shape),
                                           n.get<gfx::corner_radius>(core::prop_id::corner_radius), x_off, y_off, w, h,
                                           inset);
        }

        [[nodiscard]] com_ptr<ID2D1Geometry> build_clip_geometry(ID2D1Factory* factory, const core::geometry_ref& clip,
                                                                   FLOAT x_off, FLOAT y_off, FLOAT w, FLOAT h)
        {
            com_ptr<ID2D1Geometry> out;
            if (factory == nullptr || !clip.ptr)
            {
                return out;
            }
            const auto& g = *clip.ptr;
            if (g.kind == core::geometry_kind::ellipse && (g.radius_x > 0.0 || g.radius_y > 0.0))
            {
                const FLOAT cx = x_off + static_cast<FLOAT>(g.center.x);
                const FLOAT cy = y_off + static_cast<FLOAT>(g.center.y);
                const FLOAT rx = static_cast<FLOAT>(std::max(0.0, g.radius_x));
                const FLOAT ry = static_cast<FLOAT>(std::max(0.0, g.radius_y));
                constexpr FLOAT k_clip_bezier_ratio = 0.551784777779014F;
                const FLOAT ox = rx * k_clip_bezier_ratio;
                const FLOAT oy = ry * k_clip_bezier_ratio;
                com_ptr<ID2D1PathGeometry> bez_pg;
                com_ptr<ID2D1GeometrySink> bez_sink;
                if (SUCCEEDED(factory->CreatePathGeometry(bez_pg.put())) && bez_pg &&
                    SUCCEEDED(bez_pg->Open(bez_sink.put())) && bez_sink)
                {
                    bez_sink->SetFillMode(D2D1_FILL_MODE_WINDING);
                    bez_sink->BeginFigure(D2D1_POINT_2F{cx - rx, cy}, D2D1_FIGURE_BEGIN_FILLED);
                    bez_sink->AddBezier(D2D1_BEZIER_SEGMENT{D2D1_POINT_2F{cx - rx, cy - oy},
                                                            D2D1_POINT_2F{cx - ox, cy - ry},
                                                            D2D1_POINT_2F{cx, cy - ry}});
                    bez_sink->AddBezier(D2D1_BEZIER_SEGMENT{D2D1_POINT_2F{cx + ox, cy - ry},
                                                            D2D1_POINT_2F{cx + rx, cy - oy},
                                                            D2D1_POINT_2F{cx + rx, cy}});
                    bez_sink->AddBezier(D2D1_BEZIER_SEGMENT{D2D1_POINT_2F{cx + rx, cy + oy},
                                                            D2D1_POINT_2F{cx + ox, cy + ry},
                                                            D2D1_POINT_2F{cx, cy + ry}});
                    bez_sink->AddBezier(D2D1_BEZIER_SEGMENT{D2D1_POINT_2F{cx - ox, cy + ry},
                                                            D2D1_POINT_2F{cx - rx, cy + oy},
                                                            D2D1_POINT_2F{cx - rx, cy}});
                    bez_sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                    if (SUCCEEDED(bez_sink->Close()))
                    {
                        (void)bez_pg->QueryInterface(__uuidof(ID2D1Geometry), out.put_void());
                    }
                }
                return out;
            }
            if (g.kind == core::geometry_kind::rectangle && (g.rect.width > 0.0 || g.rect.height > 0.0))
            {
                com_ptr<ID2D1RectangleGeometry> rg;
                const D2D1_RECT_F r{x_off + static_cast<FLOAT>(g.rect.x), y_off + static_cast<FLOAT>(g.rect.y),
                                    x_off + static_cast<FLOAT>(g.rect.x + g.rect.width),
                                    y_off + static_cast<FLOAT>(g.rect.y + g.rect.height)};
                if (SUCCEEDED(factory->CreateRectangleGeometry(r, rg.put())) && rg)
                {
                    rg->QueryInterface(__uuidof(ID2D1Geometry), out.put_void());
                }
                return out;
            }
            if (g.kind == core::geometry_kind::round_rectangle && (g.rect.width > 0.0 || g.rect.height > 0.0))
            {
                return build_geometry_from_ref(factory, clip, g.corner_radius,
                                               x_off + static_cast<FLOAT>(g.rect.x),
                                               y_off + static_cast<FLOAT>(g.rect.y),
                                               static_cast<FLOAT>(g.rect.width),
                                               static_cast<FLOAT>(g.rect.height), 0.0F);
            }
            if (g.kind == core::geometry_kind::path_data && !g.path_data.empty())
            {
                if (const auto parsed = gfx::path::try_parse_svg(g.path_data))
                {
                    const D2D1_FILL_MODE fm =
                        (g.rule == core::fill_rule::non_zero) ? D2D1_FILL_MODE_WINDING : D2D1_FILL_MODE_ALTERNATE;
                    if (auto pg = build_d2d_path_geometry(factory, *parsed, 1.0F, 1.0F, x_off, y_off, fm))
                    {
                        pg->QueryInterface(__uuidof(ID2D1Geometry), out.put_void());
                    }
                    return out;
                }
            }
            if (g.kind == core::geometry_kind::group && !g.children.empty())
            {
                std::vector<com_ptr<ID2D1Geometry>> kept;
                std::vector<ID2D1Geometry*> raw;
                kept.reserve(g.children.size());
                raw.reserve(g.children.size());
                for (const auto& ch : g.children)
                {
                    if (auto cg = build_clip_geometry(factory, ch, x_off, y_off, w, h))
                    {
                        raw.push_back(cg.get());
                        kept.push_back(std::move(cg));
                    }
                }
                if (!raw.empty())
                {
                    com_ptr<ID2D1GeometryGroup> gg;
                    // MAUI's View.Clip routes through IShape.PathForBounds() -> PathF -> AsPath(device),
                    // which defaults to CanvasFilledRegionDetermination.Winding across platforms.
                    const D2D1_FILL_MODE fm = D2D1_FILL_MODE_WINDING;
                    if (SUCCEEDED(factory->CreateGeometryGroup(fm, raw.data(), static_cast<UINT32>(raw.size()),
                                                               gg.put())) &&
                        gg)
                    {
                        gg->QueryInterface(__uuidof(ID2D1Geometry), out.put_void());
                    }
                }
                return out;
            }
            return build_geometry_from_ref(factory, clip, {}, x_off, y_off, w, h, 0.0F);
        }

        void draw_image_source_d2d(ID2D1RenderTarget* rt, ID2D1Factory* factory, IDWriteFactory* dw,
                                   IWICImagingFactory* wic, const ui::ui_context* ctx,
                                   const core::image_source_spec& src_a, const core::image_source_spec& src_b,
                                   core::image_aspect asp, D2D1_RECT_F target_rect, D2D1_RECT_F clip_box,
                                   FLOAT clip_radius, bool is_image_button_aspect_fill = false,
                                   bool auto_sized = false)
        {
            const FLOAT iw = std::max(1.0F, target_rect.right - target_rect.left);
            const FLOAT ih = std::max(1.0F, target_rect.bottom - target_rect.top);
            const FLOAT ix = target_rect.left;
            const FLOAT iy = target_rect.top;
            const std::string& raw = !src_a.source.empty() ? src_a.source : src_b.source;

            auto draw_bitmap_box = [&](ID2D1Bitmap* bmp, FLOAT orig_w = 0.0F, FLOAT orig_h = 0.0F) {
                if (bmp == nullptr)
                {
                    return;
                }
                const D2D1_SIZE_F bsz = bmp->GetSize();
                if (bsz.width <= 0.0F || bsz.height <= 0.0F)
                {
                    return;
                }
                const FLOAT src_wf = (orig_w > 0.0F) ? orig_w : bsz.width;
                const FLOAT src_hf = (orig_h > 0.0F) ? orig_h : bsz.height;
                FLOAT sx = iw / src_wf;
                FLOAT sy = ih / src_hf;
                if (asp == core::image_aspect::aspect_fit)
                {
                    const FLOAT u = std::min(sx, sy);
                    sx = u;
                    sy = u;
                }
                else if (asp == core::image_aspect::aspect_fill)
                {
                    const FLOAT u = std::max(sx, sy);
                    sx = u;
                    sy = u;
                }
                else if (asp == core::image_aspect::center)
                {
                    sx = 1.0F;
                    sy = 1.0F;
                }
                const FLOAT dw_img = src_wf * sx;
                const FLOAT dh_img = src_hf * sy;
                const FLOAT dx = std::round(ix + (iw - dw_img) * 0.5F);
                const FLOAT eff_h =
                    (is_image_button_aspect_fill && asp == core::image_aspect::aspect_fill && dh_img > ih)
                        ? std::min(dh_img, src_hf)
                        : dh_img;
                const FLOAT dy = std::round(iy + (ih - eff_h) * 0.5F);
                const d2d_clip_guard clip_guard(rt, factory, clip_box, clip_radius);
                rt->DrawBitmap(bmp, D2D1_RECT_F{dx, dy, dx + dw_img, dy + dh_img}, 1.0F,
                               D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            };

            if (const auto resolved = resolve_asset_image_path(ctx, raw))
            {
                if (resolved->extension() == ".svg")
                {
                    if (const auto doc = gfx::svg_document::try_load_file(*resolved); doc && !doc->items.empty())
                    {
                        const FLOAT vb_w = static_cast<FLOAT>(std::max(1.0, doc->viewbox_width));
                        const FLOAT vb_h = static_cast<FLOAT>(std::max(1.0, doc->viewbox_height));
                        const FLOAT nat_w =
                            static_cast<FLOAT>(std::max(1.0, doc->width > 0.0 ? doc->width : doc->viewbox_width));
                        const FLOAT nat_h =
                            static_cast<FLOAT>(std::max(1.0, doc->height > 0.0 ? doc->height : doc->viewbox_height));
                        bool drew_svg_bmp = false;
                        if (nat_w >= 1.0F && nat_h >= 1.0F && nat_w <= 2048.0F && nat_h <= 2048.0F)
                        {
                            const auto render_svg_items = [&](ID2D1RenderTarget* target, FLOAT scale_mul,
                                                              bool exact_curves) {
                                const FLOAT nsx = (nat_w * scale_mul) / vb_w;
                                const FLOAT nsy = (nat_h * scale_mul) / vb_h;
                                const FLOAT ndx = -static_cast<FLOAT>(doc->viewbox_x) * nsx;
                                const FLOAT ndy = -static_cast<FLOAT>(doc->viewbox_y) * nsy;
                                const FLOAT tol = 0.01F;
                                target->BeginDraw();
                                target->Clear(D2D1_COLOR_F{0.0F, 0.0F, 0.0F, 0.0F});
                                for (const auto& item : doc->items)
                                {
                                    if (auto pg = build_d2d_path_geometry(
                                            factory, item.geom, nsx, nsy, ndx, ndy,
                                            item.even_odd ? D2D1_FILL_MODE_ALTERNATE : D2D1_FILL_MODE_WINDING))
                                    {
                                        ID2D1Geometry* draw_geom = pg.get();
                                        com_ptr<ID2D1PathGeometry> fine_pg;
                                        com_ptr<ID2D1GeometrySink> fine_sink;
                                        if (!exact_curves &&
                                            SUCCEEDED(factory->CreatePathGeometry(fine_pg.put())) && fine_pg &&
                                            SUCCEEDED(fine_pg->Open(fine_sink.put())) && fine_sink)
                                        {
                                            fine_sink->SetFillMode(item.even_odd ? D2D1_FILL_MODE_ALTERNATE
                                                                                 : D2D1_FILL_MODE_WINDING);
                                            if (SUCCEEDED(pg->Simplify(D2D1_GEOMETRY_SIMPLIFICATION_OPTION_LINES,
                                                                       nullptr, tol, fine_sink.get())) &&
                                                SUCCEEDED(fine_sink->Close()))
                                            {
                                                draw_geom = fine_pg.get();
                                            }
                                        }
                                        if (item.has_fill && item.fill_color.a > 0.0F)
                                        {
                                            if (auto fb = create_solid_brush(target, item.fill_color))
                                            {
                                                target->FillGeometry(draw_geom, fb.get());
                                            }
                                        }
                                        if (item.has_stroke && item.stroke_color.a > 0.0F && item.stroke_width > 0.0)
                                        {
                                            if (auto sb = create_solid_brush(target, item.stroke_color))
                                            {
                                                target->DrawGeometry(
                                                    draw_geom, sb.get(),
                                                    static_cast<FLOAT>(item.stroke_width) * std::min(nsx, nsy));
                                            }
                                        }
                                    }
                                }
                                return target->EndDraw();
                            };

                            if (wic != nullptr && factory != nullptr)
                            {
                                const UINT dst_svg_w = static_cast<UINT>(std::max(1.0F, std::ceil(nat_w)));
                                const UINT dst_svg_h = static_cast<UINT>(std::max(1.0F, std::ceil(nat_h)));
                                UINT ss = 1U;
                                if (dst_svg_w * 4U <= 2048U && dst_svg_h * 4U <= 2048U)
                                {
                                    ss = 4U;
                                }
                                else if (dst_svg_w * 2U <= 2048U && dst_svg_h * 2U <= 2048U)
                                {
                                    ss = 2U;
                                }
                                if (ss >= 2U)
                                {
                                    com_ptr<IWICBitmap> ss_wic;
                                    if (SUCCEEDED(wic->CreateBitmap(dst_svg_w * ss, dst_svg_h * ss,
                                                                    GUID_WICPixelFormat32bppPBGRA,
                                                                    WICBitmapCacheOnLoad, ss_wic.put())) &&
                                        ss_wic)
                                    {
                                        D2D1_RENDER_TARGET_PROPERTIES ss_props{};
                                        ss_props.type = D2D1_RENDER_TARGET_TYPE_SOFTWARE;
                                        ss_props.pixelFormat.format = DXGI_FORMAT_B8G8R8A8_UNORM;
                                        ss_props.pixelFormat.alphaMode = D2D1_ALPHA_MODE_PREMULTIPLIED;
                                        ss_props.dpiX = 96.0F;
                                        ss_props.dpiY = 96.0F;
                                        com_ptr<ID2D1RenderTarget> ss_rt;
                                        if (SUCCEEDED(factory->CreateWicBitmapRenderTarget(ss_wic.get(), &ss_props,
                                                                                           ss_rt.put())) &&
                                            ss_rt)
                                        {
                                            ss_rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
                                            if (SUCCEEDED(render_svg_items(ss_rt.get(), static_cast<FLOAT>(ss), true)))
                                            {
                                                com_ptr<ID2D1Bitmap> svg_bmp;
                                                const UINT sw = dst_svg_w * ss;
                                                const UINT sh = dst_svg_h * ss;
                                                const UINT denom = ss * ss;
                                                com_ptr<IWICBitmapLock> src_lock;
                                                WICRect src_rc{0, 0, static_cast<INT>(sw), static_cast<INT>(sh)};
                                                UINT src_sz = 0U;
                                                UINT src_stride = 0U;
                                                BYTE* src_ptr = nullptr;
                                                if (SUCCEEDED(ss_wic->Lock(&src_rc, WICBitmapLockRead, src_lock.put())) &&
                                                    src_lock && SUCCEEDED(src_lock->GetStride(&src_stride)) &&
                                                    SUCCEEDED(src_lock->GetDataPointer(&src_sz, &src_ptr)) &&
                                                    src_ptr != nullptr)
                                                {
                                                    std::vector<BYTE> out_bgra(
                                                        static_cast<std::size_t>(dst_svg_w) * dst_svg_h * 4U);
                                                    for (UINT oy = 0U; oy < dst_svg_h; ++oy)
                                                    {
                                                        for (UINT ox = 0U; ox < dst_svg_w; ++ox)
                                                        {
                                                            UINT sb = 0U;
                                                            UINT sg = 0U;
                                                            UINT sr = 0U;
                                                            UINT sa = 0U;
                                                            for (UINT ky = 0U; ky < ss; ++ky)
                                                            {
                                                                const BYTE* const row =
                                                                    src_ptr +
                                                                    static_cast<std::size_t>(oy * ss + ky) *
                                                                        src_stride +
                                                                    static_cast<std::size_t>(ox * ss) * 4U;
                                                                for (UINT kx = 0U; kx < ss; ++kx)
                                                                {
                                                                    sb += row[kx * 4U + 0U];
                                                                    sg += row[kx * 4U + 1U];
                                                                    sr += row[kx * 4U + 2U];
                                                                    sa += row[kx * 4U + 3U];
                                                                }
                                                            }
                                                            BYTE* const dst =
                                                                out_bgra.data() +
                                                                (static_cast<std::size_t>(oy) * dst_svg_w + ox) * 4U;
                                                            dst[0] = static_cast<BYTE>(
                                                                std::min(255U, (sb + denom - 1U) / denom));
                                                            dst[1] = static_cast<BYTE>(
                                                                std::min(255U, (sg + denom - 1U) / denom));
                                                            dst[2] = static_cast<BYTE>(
                                                                std::min(255U, (sr + denom - 1U) / denom));
                                                            dst[3] = static_cast<BYTE>(
                                                                std::min(255U, (sa + denom - 1U) / denom));
                                                        }
                                                    }
                                                    D2D1_BITMAP_PROPERTIES bp{};
                                                    bp.pixelFormat.format = DXGI_FORMAT_B8G8R8A8_UNORM;
                                                    bp.pixelFormat.alphaMode = D2D1_ALPHA_MODE_PREMULTIPLIED;
                                                    bp.dpiX = 96.0F;
                                                    bp.dpiY = 96.0F;
                                                    if (SUCCEEDED(rt->CreateBitmap(D2D1_SIZE_U{dst_svg_w, dst_svg_h},
                                                                                   out_bgra.data(), dst_svg_w * 4U, &bp,
                                                                                   svg_bmp.put())) &&
                                                        svg_bmp)
                                                    {
                                                        draw_bitmap_box(svg_bmp.get(), nat_w, nat_h);
                                                        drew_svg_bmp = true;
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            }

                            if (!drew_svg_bmp)
                            {
                                com_ptr<ID2D1BitmapRenderTarget> svg_crt;
                                if (SUCCEEDED(rt->CreateCompatibleRenderTarget(
                                        D2D1_SIZE_F{std::ceil(nat_w), std::ceil(nat_h)}, svg_crt.put())) &&
                                    svg_crt)
                                {
                                    com_ptr<ID2D1Bitmap> svg_bmp;
                                    if (SUCCEEDED(render_svg_items(svg_crt.get(), 1.0F, false)) &&
                                        SUCCEEDED(svg_crt->GetBitmap(svg_bmp.put())) && svg_bmp)
                                    {
                                        draw_bitmap_box(svg_bmp.get(), nat_w, nat_h);
                                        drew_svg_bmp = true;
                                    }
                                }
                            }
                        }
                        if (!drew_svg_bmp)
                        {
                            FLOAT sx = iw / vb_w;
                            FLOAT sy = ih / vb_h;
                            if (asp == core::image_aspect::aspect_fit)
                            {
                                const FLOAT u = std::min(sx, sy);
                                sx = u;
                                sy = u;
                            }
                            else if (asp == core::image_aspect::aspect_fill)
                            {
                                const FLOAT u = std::max(sx, sy);
                                sx = u;
                                sy = u;
                            }
                            else if (asp == core::image_aspect::center)
                            {
                                sx = static_cast<FLOAT>(doc->width / vb_w);
                                sy = static_cast<FLOAT>(doc->height / vb_h);
                            }
                            const FLOAT dw_s = vb_w * sx;
                            const FLOAT dh_s = vb_h * sy;
                            const FLOAT dx = ix + (iw - dw_s) * 0.5F - static_cast<FLOAT>(doc->viewbox_x) * sx;
                            const FLOAT eff_h =
                                (is_image_button_aspect_fill && asp == core::image_aspect::aspect_fill && dh_s > ih)
                                    ? std::min(dh_s, nat_h)
                                    : dh_s;
                            const FLOAT dy = iy + (ih - eff_h) * 0.5F - static_cast<FLOAT>(doc->viewbox_y) * sy;
                            const d2d_clip_guard clip_guard(rt, factory, clip_box, clip_radius);
                            for (const auto& item : doc->items)
                            {
                                if (auto pg = build_d2d_path_geometry(
                                        factory, item.geom, sx, sy, dx, dy,
                                        item.even_odd ? D2D1_FILL_MODE_ALTERNATE : D2D1_FILL_MODE_WINDING))
                                {
                                    if (item.has_fill && item.fill_color.a > 0.0F)
                                    {
                                        if (auto fb = create_solid_brush(rt, item.fill_color))
                                        {
                                            rt->FillGeometry(pg.get(), fb.get());
                                        }
                                    }
                                    if (item.has_stroke && item.stroke_color.a > 0.0F && item.stroke_width > 0.0)
                                    {
                                        if (auto sb = create_solid_brush(rt, item.stroke_color))
                                        {
                                            rt->DrawGeometry(pg.get(), sb.get(),
                                                             static_cast<FLOAT>(item.stroke_width) * std::min(sx, sy));
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
                else if (wic != nullptr)
                {
                    com_ptr<IWICBitmapDecoder> dec;
                    if (SUCCEEDED(wic->CreateDecoderFromFilename(resolved->c_str(), nullptr, GENERIC_READ,
                                                                 WICDecodeMetadataCacheOnLoad, dec.put())) &&
                        dec)
                    {
                        com_ptr<IWICBitmapFrameDecode> frame;
                        if (SUCCEEDED(dec->GetFrame(0U, frame.put())) && frame)
                        {
                            UINT src_w = 0U;
                            UINT src_h = 0U;
                            UINT dst_w = 0U;
                            UINT dst_h = 0U;
                            UINT ceil_w = 0U;
                            UINT ceil_h = 0U;
                            bool wants_downscale = false;
                            if (SUCCEEDED(frame->GetSize(&src_w, &src_h)) && src_w > 0U && src_h > 0U &&
                                asp != core::image_aspect::center)
                            {
                                double sx = static_cast<double>(iw) / static_cast<double>(src_w);
                                double sy = static_cast<double>(ih) / static_cast<double>(src_h);
                                if (asp == core::image_aspect::aspect_fit)
                                {
                                    const double u = std::min(sx, sy);
                                    sx = u;
                                    sy = u;
                                }
                                else if (asp == core::image_aspect::aspect_fill)
                                {
                                    const double u = std::max(sx, sy);
                                    sx = u;
                                    sy = u;
                                }
                                dst_w = static_cast<UINT>(std::max(1.0, std::round(src_w * sx)));
                                dst_h = static_cast<UINT>(std::max(1.0, std::round(src_h * sy)));
                                ceil_w = static_cast<UINT>(std::max(1.0, std::ceil(src_w * sx)));
                                ceil_h = static_cast<UINT>(std::max(1.0, std::ceil(src_h * sy)));
                                wants_downscale = (dst_w < src_w || dst_h < src_h);
                            }
                            WICPixelFormatGUID pf{};
                            const bool is_opaque_24bgr =
                                SUCCEEDED(frame->GetPixelFormat(&pf)) &&
                                IsEqualGUID(pf, GUID_WICPixelFormat24bppBGR) != FALSE;
                            IWICBitmapSource* color_input = frame.get();
                            com_ptr<IWICBitmapSource> pre_scaled;
                            bool scaled_before_conv = false;
                            if (is_opaque_24bgr && wants_downscale)
                            {
                                const UINT j_dst_w = std::min(src_w, ceil_w);
                                const UINT j_dst_h_raw = std::min(src_h, ceil_h);
                                const UINT j_dst_h =
                                    auto_sized
                                        ? std::min(src_h,
                                                   std::max(j_dst_h_raw,
                                                            static_cast<UINT>(std::ceil(
                                                                static_cast<double>(j_dst_w) *
                                                                static_cast<double>(src_h) /
                                                                static_cast<double>(src_w)))))
                                        : j_dst_h_raw;
                                com_ptr<IWICBitmapSourceTransform> src_xform;
                                if (j_dst_w > 0U && j_dst_h > 0U && (j_dst_w < src_w || j_dst_h < src_h) &&
                                    SUCCEEDED(frame->QueryInterface(__uuidof(IWICBitmapSourceTransform),
                                                                    src_xform.put_void())) &&
                                    src_xform)
                                {
                                    UINT cw = j_dst_w;
                                    UINT ch = j_dst_h;
                                    if (SUCCEEDED(src_xform->GetClosestSize(&cw, &ch)) && cw > 0U && ch > 0U &&
                                        (cw < src_w || ch < src_h) && cw >= j_dst_w && ch >= j_dst_h)
                                    {
                                        const WICBitmapInterpolationMode pre_mode =
                                            (j_dst_w * 2U > cw && j_dst_h * 2U > ch)
                                                ? WICBitmapInterpolationModeLinear
                                                : WICBitmapInterpolationModeFant;
                                        com_ptr<IWICBitmapScaler> dct_scaler;
                                        if (SUCCEEDED(wic->CreateBitmapScaler(dct_scaler.put())) && dct_scaler &&
                                            SUCCEEDED(dct_scaler->Initialize(frame.get(), j_dst_w, j_dst_h, pre_mode)))
                                        {
                                            if (SUCCEEDED(dct_scaler->QueryInterface(__uuidof(IWICBitmapSource),
                                                                                     pre_scaled.put_void())) &&
                                                pre_scaled)
                                            {
                                                color_input = pre_scaled.get();
                                                scaled_before_conv = true;
                                            }
                                        }
                                    }
                                }
                            }
                            com_ptr<IWICBitmapSource> bmp_src;
                            UINT cc_count = 0U;
                            if (SUCCEEDED(frame->GetColorContexts(0U, nullptr, &cc_count)) && cc_count > 0U)
                            {
                                const UINT fetch_count = std::min(cc_count, 8U);
                                std::vector<com_ptr<IWICColorContext>> cc_objs(fetch_count);
                                std::vector<IWICColorContext*> raw_ccs(fetch_count, nullptr);
                                bool alloc_ok = true;
                                for (UINT i = 0U; i < fetch_count; ++i)
                                {
                                    if (FAILED(wic->CreateColorContext(cc_objs[i].put())) || !cc_objs[i])
                                    {
                                        alloc_ok = false;
                                        break;
                                    }
                                    raw_ccs[i] = cc_objs[i].get();
                                }
                                UINT got_cc = 0U;
                                if (alloc_ok &&
                                    SUCCEEDED(frame->GetColorContexts(fetch_count, raw_ccs.data(), &got_cc)))
                                {
                                    IWICColorContext* icc_src = nullptr;
                                    for (UINT i = 0U; i < got_cc; ++i)
                                    {
                                        WICColorContextType cc_type = WICColorContextUninitialized;
                                        if (raw_ccs[i] != nullptr &&
                                            SUCCEEDED(raw_ccs[i]->GetType(&cc_type)) &&
                                            cc_type == WICColorContextProfile)
                                        {
                                            icc_src = raw_ccs[i];
                                            break;
                                        }
                                    }
                                    if (icc_src != nullptr)
                                    {
                                        com_ptr<IWICColorContext> dst_cc;
                                        com_ptr<IWICColorTransform> ct;
                                        if (SUCCEEDED(wic->CreateColorContext(dst_cc.put())) && dst_cc &&
                                            SUCCEEDED(wic->CreateColorTransformer(ct.put())) && ct &&
                                            SUCCEEDED(dst_cc->InitializeFromExifColorSpace(1U)) &&
                                            SUCCEEDED(ct->Initialize(color_input, icc_src, dst_cc.get(),
                                                                     GUID_WICPixelFormat32bppPBGRA)))
                                        {
                                            (void)ct->QueryInterface(__uuidof(IWICBitmapSource), bmp_src.put_void());
                                        }
                                    }
                                }
                            }
                            if (!bmp_src)
                            {
                                com_ptr<IWICFormatConverter> conv;
                                if (SUCCEEDED(wic->CreateFormatConverter(conv.put())) && conv &&
                                    SUCCEEDED(conv->Initialize(color_input, GUID_WICPixelFormat32bppPBGRA,
                                                               WICBitmapDitherTypeNone, nullptr, 0.0,
                                                               WICBitmapPaletteTypeCustom)))
                                {
                                    (void)conv->QueryInterface(__uuidof(IWICBitmapSource), bmp_src.put_void());
                                }
                            }
                            if (wants_downscale && !scaled_before_conv && bmp_src)
                            {
                                const bool use_linear_downscale = (dst_w * 2U > src_w && dst_h * 2U > src_h);
                                const UINT s_dst_w = use_linear_downscale ? std::min(src_w, ceil_w) : dst_w;
                                const UINT s_dst_h = use_linear_downscale ? std::min(src_h, ceil_h) : dst_h;
                                const WICBitmapInterpolationMode wic_mode =
                                    use_linear_downscale ? WICBitmapInterpolationModeLinear
                                                         : WICBitmapInterpolationModeFant;
                                com_ptr<IWICBitmapScaler> scaler;
                                if (SUCCEEDED(wic->CreateBitmapScaler(scaler.put())) && scaler &&
                                    SUCCEEDED(scaler->Initialize(bmp_src.get(), s_dst_w, s_dst_h, wic_mode)))
                                {
                                    com_ptr<IWICBitmapSource> scaled_src;
                                    if (SUCCEEDED(scaler->QueryInterface(__uuidof(IWICBitmapSource),
                                                                         scaled_src.put_void())) &&
                                        scaled_src)
                                    {
                                        bmp_src = std::move(scaled_src);
                                    }
                                }
                            }
                            com_ptr<ID2D1Bitmap> d2d_bmp;
                            if (bmp_src && SUCCEEDED(rt->CreateBitmapFromWicBitmap(bmp_src.get(), d2d_bmp.put())) &&
                                d2d_bmp)
                            {
                                draw_bitmap_box(d2d_bmp.get(), static_cast<FLOAT>(src_w), static_cast<FLOAT>(src_h));
                            }
                        }
                    }
                }
                return;
            }

            if (dw != nullptr)
            {
                const auto& font_sp = !src_a.font_glyph.empty() ? src_a : src_b;
                com_ptr<IDWriteTextLayout> layout;
                FLOAT cw = 0.0F;
                FLOAT ch = 0.0F;
                FLOAT ox = 0.0F;
                FLOAT oy = 0.0F;
                if (!font_sp.font_glyph.empty() &&
                    create_font_image_layout(dw, ctx, font_sp, layout, cw, ch, ox, oy))
                {
                    com_ptr<ID2D1BitmapRenderTarget> compat;
                    if (SUCCEEDED(rt->CreateCompatibleRenderTarget(D2D1::SizeF(cw, ch), compat.put())) && compat)
                    {
                        const gfx::color fg_col =
                            (font_sp.font_color.a > 0.0F) ? font_sp.font_color : gfx::color{1.0F, 1.0F, 1.0F, 1.0F};
                        if (auto fg_brush = create_solid_brush(compat.get(), fg_col))
                        {
                            compat->BeginDraw();
                            compat->Clear(D2D1::ColorF(0.0F, 0.0F, 0.0F, 0.0F));
                            compat->DrawTextLayout(D2D1::Point2F(ox, oy), layout.get(), fg_brush.get(),
                                                   D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
                            if (SUCCEEDED(compat->EndDraw()))
                            {
                                com_ptr<ID2D1Bitmap> d2d_bmp;
                                if (SUCCEEDED(compat->GetBitmap(d2d_bmp.put())) && d2d_bmp)
                                {
                                    draw_bitmap_box(d2d_bmp.get());
                                }
                            }
                        }
                    }
                }
            }
        }

        [[nodiscard]] gfx::size probe_image_source_size(const ui::ui_context* ctx, const core::image_source_spec& sa,
                                                        const core::image_source_spec& sb, bool& out_is_font)
        {
            out_is_font = false;
            const std::string& raw = !sa.source.empty() ? sa.source : sb.source;
            if (const auto resolved = resolve_asset_image_path(ctx, raw))
            {
                if (resolved->extension() == ".svg")
                {
                    if (const auto doc = gfx::svg_document::try_load_file(*resolved))
                    {
                        const double sw = doc->width > 0.0 ? doc->width : doc->viewbox_width;
                        const double sh = doc->height > 0.0 ? doc->height : doc->viewbox_height;
                        return {sw, sh};
                    }
                }
                else
                {
                    com_init_guard cg;
                    com_ptr<IWICImagingFactory> wic;
                    com_ptr<IWICBitmapDecoder> dec;
                    com_ptr<IWICBitmapFrameDecode> fr;
                    UINT iw = 0U;
                    UINT ih = 0U;
                    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                                   __uuidof(IWICImagingFactory), wic.put_void())) &&
                        wic &&
                        SUCCEEDED(wic->CreateDecoderFromFilename(resolved->c_str(), nullptr, GENERIC_READ,
                                                                 WICDecodeMetadataCacheOnLoad, dec.put())) &&
                        dec && SUCCEEDED(dec->GetFrame(0U, fr.put())) && fr && SUCCEEDED(fr->GetSize(&iw, &ih)) &&
                        iw > 0U && ih > 0U)
                    {
                        return {static_cast<double>(iw), static_cast<double>(ih)};
                    }
                }
                return {};
            }
            const auto& font_sp = !sa.font_glyph.empty() ? sa : sb;
            com_ptr<IDWriteTextLayout> layout;
            FLOAT cw = 0.0F;
            FLOAT ch = 0.0F;
            FLOAT ox = 0.0F;
            FLOAT oy = 0.0F;
            if (!font_sp.font_glyph.empty() &&
                create_font_image_layout(shared_dwrite_factory(), ctx, font_sp, layout, cw, ch, ox, oy))
            {
                out_is_font = true;
                return {static_cast<double>(cw), static_cast<double>(ch)};
            }
            return {};
        }

        [[nodiscard]] bool is_win_layout_container(core::control_kind k) noexcept
        {
            switch (k)
            {
                case core::control_kind::window:
                case core::control_kind::content_page:
                case core::control_kind::navigation_page:
                case core::control_kind::vertical_stack_layout:
                case core::control_kind::horizontal_stack_layout:
                case core::control_kind::grid:
                case core::control_kind::border:
                case core::control_kind::scroll_view:
                case core::control_kind::flex_layout:
                case core::control_kind::absolute_layout:
                case core::control_kind::stack_layout:
                case core::control_kind::frame:
                case core::control_kind::content_view:
                case core::control_kind::refresh_view:
                case core::control_kind::swipe_view:
                case core::control_kind::table_view:
                case core::control_kind::table_section:
                case core::control_kind::view_cell:
                case core::control_kind::collection_view:
                case core::control_kind::carousel_view:
                    return true;
                default:
                    return false;
            }
        }

        [[nodiscard]] bool has_opaque_ancestor_bg(const ui::node& node) noexcept
        {
            for (const ui::node* p = node.parent(); p != nullptr; p = p->parent())
            {
                if (p->kind() == core::control_kind::window)
                {
                    break;
                }
                if (p->kind() == core::control_kind::frame)
                {
                    return true;
                }
                if (p->is_prop_set(core::prop_id::background_color) &&
                    p->get<gfx::color>(core::prop_id::background_color).a >= 0.99F)
                {
                    return true;
                }
                const auto& bgp = p->get<gfx::paint>(core::prop_id::background);
                if (const auto* sc = std::get_if<gfx::solid_paint>(&bgp))
                {
                    if (sc->value.a >= 0.99F)
                    {
                        return true;
                    }
                }
                else if (!std::holds_alternative<std::monostate>(bgp))
                {
                    return true;
                }
            }
            return false;
        }

        void render_node_d2d(ID2D1RenderTarget* rt, ID2D1Factory* factory, IDWriteFactory* dw, IWICImagingFactory* wic,
                             const ui::node& n, double offset_x, double offset_y, double ui_scale, bool dark_theme,
                             bool ancestor_enabled = true, FLOAT inherited_opacity = 1.0F)
        {
            if (rt == nullptr || factory == nullptr || !n.is_visible() || n.opacity() <= 0.0)
            {
                return;
            }
            const gfx::rect f = n.frame();
            const FLOAT orig_x = static_cast<FLOAT>(offset_x + f.x);
            FLOAT x = orig_x;
            const FLOAT orig_y = static_cast<FLOAT>(offset_y + f.y);
            FLOAT y = orig_y;
            const FLOAT orig_w = static_cast<FLOAT>(f.width);
            FLOAT w = orig_w;
            FLOAT h = static_cast<FLOAT>(f.height);
            double child_offset_x = offset_x;
            double child_offset_y = offset_y;
            if (w <= 0.0F || h <= 0.0F)
            {
                return;
            }
            if (n.kind() == core::control_kind::radio_button && n.children().empty() &&
                !n.is_prop_set(core::prop_id::horizontal_options) && !n.is_prop_set(core::prop_id::width_request))
            {
                const double rb_dw = n.desired_size().width;
                if (std::isfinite(rb_dw) && rb_dw > 0.0)
                {
                    w = std::min(w, static_cast<FLOAT>(rb_dw));
                }
            }
            if (n.kind() == core::control_kind::switch_control && !n.is_prop_set(core::prop_id::width_request))
            {
                w = std::min(w, 40.0F);
            }
            bool cv_multi_grid_item = false;
            bool cv_multi_list_item = false;
            bool cv_item_selected = false;
            bool cv_single_list_selected = false;
            bool cv_hgrid_item = false;
            bool cv_vlist_filled_clip = false;
            gfx::thickness cv_hgrid_margin{};
            if (n.parent() != nullptr && n.parent()->kind() == core::control_kind::collection_view &&
                n.get<core::collection_child_role>(core::prop_id::child_role) == core::collection_child_role::item)
            {
                const auto il_spec = n.parent()->get<core::items_layout_spec>(core::prop_id::items_layout);
                const auto cv_sel_mode = n.parent()->get<core::selection_mode>(core::prop_id::selection_mode_prop);
                cv_item_selected = n.get<bool>(core::prop_id::is_selected);
                cv_hgrid_item = (il_spec.kind == core::items_layout_kind::horizontal_grid);
                if (cv_hgrid_item)
                {
                    cv_hgrid_margin = n.margin();
                }
                if (il_spec.kind == core::items_layout_kind::vertical_list && w > 2.0F && h > 2.0F)
                {
                    const auto node_has_bg = [](const ui::node& cand) noexcept {
                        return (cand.is_prop_set(core::prop_id::background_color) &&
                                cand.get<gfx::color>(core::prop_id::background_color).a > 0.0F) ||
                               !std::holds_alternative<std::monostate>(cand.get<gfx::paint>(core::prop_id::background));
                    };
                    cv_vlist_filled_clip = node_has_bg(n) || (n.kind() == core::control_kind::content_view &&
                                                              n.children().size() == 1U && n.children()[0] &&
                                                              node_has_bg(*n.children()[0]));
                }
                if (il_spec.kind == core::items_layout_kind::vertical_grid ||
                    il_spec.kind == core::items_layout_kind::horizontal_grid)
                {
                    if (il_spec.kind == core::items_layout_kind::vertical_grid)
                    {
                        const FLOAT fx = std::floor(x);
                        child_offset_x += static_cast<double>(fx - x);
                        x = fx;
                    }
                    if (cv_sel_mode == core::selection_mode::multiple)
                    {
                        cv_multi_grid_item = true;
                    }
                }
                else if (cv_sel_mode == core::selection_mode::multiple &&
                         il_spec.kind == core::items_layout_kind::vertical_list)
                {
                    cv_multi_list_item = true;
                    x += 28.0F;
                    w = std::max(0.0F, w - 28.0F);
                    child_offset_x += 28.0;
                }
                cv_single_list_selected = cv_item_selected && !cv_multi_grid_item && !cv_multi_list_item &&
                                          il_spec.kind == core::items_layout_kind::vertical_list;
                if (!is_win_layout_container(n.kind()))
                {
                    const gfx::thickness im = n.margin();
                    if (im.left > 0.0)
                    {
                        const FLOAT dx = static_cast<FLOAT>(im.left);
                        x += dx;
                        if (!cv_hgrid_item)
                        {
                            w = std::max(0.0F, w - dx);
                        }
                        child_offset_x += im.left;
                    }
                    if (im.top > 0.0)
                    {
                        const FLOAT dy = static_cast<FLOAT>(im.top);
                        y += dy;
                        child_offset_y += im.top;
                    }
                }
                else if (cv_item_selected && n.kind() == core::control_kind::content_view && n.children().size() == 1U &&
                         n.children()[0] && !is_win_layout_container(n.children()[0]->kind()))
                {
                    const gfx::thickness im = n.children()[0]->margin();
                    if (im.left > 0.0)
                    {
                        child_offset_x += im.left;
                    }
                    if (im.top > 0.0)
                    {
                        child_offset_y += im.top;
                    }
                }
            }
            else if (n.parent() != nullptr && n.parent()->kind() == core::control_kind::collection_view &&
                     n.get<core::collection_child_role>(core::prop_id::child_role) ==
                         core::collection_child_role::group_footer &&
                     w > 2.0F && h > 2.0F)
            {
                cv_vlist_filled_clip = true;
            }

            bool in_refresh_view = false;
            if (!dark_theme)
            {
                for (const ui::node* anc = n.parent(); anc != nullptr; anc = anc->parent())
                {
                    if (anc->kind() == core::control_kind::refresh_view)
                    {
                        in_refresh_view = true;
                        break;
                    }
                }
            }
            const gfx::color fg_default =
                dark_theme ? gfx::colors::white
                           : (in_refresh_view ? gfx::colors::black : gfx::color::from_rgba_u8(0, 0, 0, 228));
            const gfx::color fluent_accent =
                dark_theme ? gfx::color::from_rgba_u8(76, 194, 255, 255)
                           : gfx::color::from_rgba_u8(0, 103, 192, 255);
            const gfx::color field_bg =
                dark_theme ? gfx::color::from_rgba_u8(45, 45, 45, 255) : gfx::colors::white;
            const gfx::color field_border =
                dark_theme ? gfx::color::from_rgba_u8(255, 255, 255, 18)
                           : gfx::color::from_rgba_u8(0, 0, 0, 15);
            const gfx::color field_bottom =
                dark_theme ? gfx::color::from_rgba_u8(154, 154, 154, 255)
                           : gfx::color::from_rgba_u8(141, 141, 141, 255);

            const double rot = n.get<double>(core::prop_id::rotation);
            const double sc = n.get<double>(core::prop_id::scale);
            if ((n.kind() == core::control_kind::border ||
                 (n.parent() != nullptr && n.parent()->kind() == core::control_kind::absolute_layout)) &&
                (!std::isfinite(rot) || std::abs(rot) <= 0.001) &&
                (!std::isfinite(sc) || std::abs(sc - 1.0) <= 0.001))
            {
                const FLOAT rx = std::round(x);
                const FLOAT ry = std::round(y);
                child_offset_x += static_cast<double>(rx - x);
                child_offset_y += static_cast<double>(ry - y);
                x = rx;
                y = ry;
            }
            else if ((n.kind() == core::control_kind::editor &&
                      (!std::isfinite(rot) || std::abs(rot) <= 0.001) &&
                      (!std::isfinite(sc) || std::abs(sc - 1.0) <= 0.001)) ||
                     (n.kind() == core::control_kind::button &&
                      (!std::isfinite(sc) || std::abs(sc - 1.0) <= 0.001)))
            {
                const FLOAT rx = std::round(x);
                const FLOAT ry = std::round(y);
                child_offset_x += static_cast<double>(rx - x);
                child_offset_y += static_cast<double>(ry - y);
                x = rx;
                y = ry;
                w = std::max(1.0F, std::round(w));
                h = std::max(1.0F, std::round(h));
            }
            D2D1_MATRIX_3X2_F old_xf{};
            rt->GetTransform(&old_xf);
            bool has_rot_lbl_ttr_dy = false;
            FLOAT rot_lbl_ttr_dx = 0.0F;
            FLOAT rot_lbl_ttr_dy = 0.0F;
            FLOAT rot_lbl_co_y = 0.0F;
            if ((std::isfinite(rot) && std::abs(rot) > 0.001) || (std::isfinite(sc) && std::abs(sc - 1.0) > 0.001))
            {
                FLOAT pivot_h = h;
                const core::text_alignment rot_lbl_va =
                    n.is_prop_set(core::prop_id::vertical_text_alignment)
                        ? n.get<core::text_alignment>(core::prop_id::vertical_text_alignment)
                        : core::text_alignment::start;
                if (n.kind() == core::control_kind::label && std::isfinite(rot) && std::abs(rot) > 0.001 &&
                    rot_lbl_va == core::text_alignment::start && dw != nullptr && !n.text().empty())
                {
                    const double raw_fs =
                        n.is_prop_set(core::prop_id::font_size) ? n.get<double>(core::prop_id::font_size) : 14.0;
                    const FLOAT lbl_fs = static_cast<FLOAT>(
                        (std::isfinite(raw_fs) && raw_fs > 0.0 ? raw_fs : 14.0) * ui_scale);
                    const auto attrs_bits = static_cast<std::uint8_t>(
                        n.is_prop_set(core::prop_id::font_attributes)
                            ? n.get<core::font_attributes>(core::prop_id::font_attributes)
                            : core::font_attributes::none);
                    const DWRITE_FONT_WEIGHT lbl_wt =
                        (attrs_bits & static_cast<std::uint8_t>(core::font_attributes::bold)) != 0U
                            ? DWRITE_FONT_WEIGHT_BOLD
                            : DWRITE_FONT_WEIGHT_NORMAL;
                    const DWRITE_FONT_STYLE lbl_st =
                        (attrs_bits & static_cast<std::uint8_t>(core::font_attributes::italic)) != 0U
                            ? DWRITE_FONT_STYLE_ITALIC
                            : DWRITE_FONT_STYLE_NORMAL;
                    const std::wstring lbl_fam =
                        n.is_prop_set(core::prop_id::font_family) &&
                                !n.get<std::string>(core::prop_id::font_family).empty()
                            ? to_wide_checked(n.get<std::string>(core::prop_id::font_family))
                            : std::wstring{};
                    com_ptr<IDWriteTextFormat> lbl_fmt =
                        create_winui_text_format(dw, lbl_fam, lbl_wt, lbl_st, lbl_fs);
                    if (lbl_fmt)
                    {
                        const std::wstring wlbl = to_wide_checked(n.text());
                        com_ptr<IDWriteTextLayout> lbl_tl;
                        if (SUCCEEDED(dw->CreateTextLayout(wlbl.c_str(), static_cast<UINT32>(wlbl.size()),
                                                           lbl_fmt.get(), std::max(1.0F, w), std::max(1.0F, h),
                                                           lbl_tl.put())) &&
                            lbl_tl)
                        {
                            DWRITE_TEXT_METRICS lbl_tm{};
                            if (SUCCEEDED(lbl_tl->GetMetrics(&lbl_tm)) && lbl_tm.height > 0.0F)
                            {
                                const FLOAT desired_h = std::ceil(lbl_tm.height);
                                rot_lbl_co_y = desired_h - lbl_tm.height;
                                if (desired_h < h)
                                {
                                    pivot_h = desired_h;
                                }
                            }
                        }
                    }
                }
                const FLOAT cx = x + w * 0.5F;
                const FLOAT cy = y + pivot_h * 0.5F;
                const FLOAT rad = static_cast<FLOAT>(rot * (3.14159265358979323846 / 180.0));
                const FLOAT cs = std::cos(rad);
                const FLOAT sn = std::sin(rad);
                const FLOAT sf = static_cast<FLOAT>(std::isfinite(sc) && sc > 0.0 ? sc : 1.0);
                if (n.kind() == core::control_kind::label && std::isfinite(rot) && std::abs(rot) > 0.001 &&
                    std::abs(sc - 1.0) <= 0.001)
                {
                    const FLOAT loc_x =
                        x + (w * 0.5F) * (1.0F - cs) + (pivot_h * 0.5F) * sn - rot_lbl_co_y * sn;
                    const FLOAT loc_y =
                        y + (pivot_h * 0.5F) * (1.0F - cs) - (w * 0.5F) * sn + rot_lbl_co_y * cs;
                    rot_lbl_ttr_dx = loc_x * old_xf.m11 + loc_y * old_xf.m21 + old_xf.dx;
                    rot_lbl_ttr_dy = loc_x * old_xf.m12 + loc_y * old_xf.m22 + old_xf.dy;
                    has_rot_lbl_ttr_dy = true;
                }
                D2D1_MATRIX_3X2_F m{};
                m.m11 = cs * sf;
                m.m12 = sn * sf;
                m.m21 = -sn * sf;
                m.m22 = cs * sf;
                m.dx = cx - cx * m.m11 - cy * m.m21;
                m.dy = cy - cx * m.m12 - cy * m.m22;
                D2D1_MATRIX_3X2_F combined{};
                combined.m11 = m.m11 * old_xf.m11 + m.m12 * old_xf.m21;
                combined.m12 = m.m11 * old_xf.m12 + m.m12 * old_xf.m22;
                combined.m21 = m.m21 * old_xf.m11 + m.m22 * old_xf.m21;
                combined.m22 = m.m21 * old_xf.m12 + m.m22 * old_xf.m22;
                combined.dx = m.dx * old_xf.m11 + m.dy * old_xf.m21 + old_xf.dx;
                combined.dy = m.dx * old_xf.m12 + m.dy * old_xf.m22 + old_xf.dy;
                rt->SetTransform(&combined);
            }

            const bool is_shape = n.kind() == core::control_kind::box_view ||
                                  n.kind() == core::control_kind::ellipse ||
                                  n.kind() == core::control_kind::rectangle ||
                                  n.kind() == core::control_kind::line ||
                                  n.kind() == core::control_kind::polygon ||
                                  n.kind() == core::control_kind::polyline ||
                                  n.kind() == core::control_kind::path_shape ||
                                  n.kind() == core::control_kind::indicator_view;

            const bool eff_enabled = ancestor_enabled && n.is_enabled();
            const bool is_disabled_default_btn =
                (!eff_enabled && n.kind() == core::control_kind::button &&
                 !n.is_prop_set(core::prop_id::background_color) && !n.is_prop_set(core::prop_id::background) &&
                 !n.is_prop_set(core::prop_id::text_color));
            const bool is_disabled_colored_checked_cb =
                (!eff_enabled && n.kind() == core::control_kind::check_box && n.get<bool>(core::prop_id::is_checked) &&
                 n.is_prop_set(core::prop_id::color));
            const bool is_disabled_unchecked_cb =
                (!eff_enabled && n.kind() == core::control_kind::check_box && !n.get<bool>(core::prop_id::is_checked));
            const FLOAT disabled_mul = (!eff_enabled && is_leaf_dimmable_control(n.kind()) &&
                                        n.kind() != core::control_kind::stepper &&
                                        n.kind() != core::control_kind::slider &&
                                        n.kind() != core::control_kind::switch_control &&
                                        n.kind() != core::control_kind::date_picker &&
                                        n.kind() != core::control_kind::time_picker && !is_disabled_default_btn &&
                                        !is_disabled_colored_checked_cb && !is_disabled_unchecked_cb)
                                           ? 0.45F
                                           : 1.0F;
            const FLOAT self_opacity = static_cast<FLOAT>(std::clamp(n.opacity(), 0.0, 1.0)) * disabled_mul;
            const FLOAT eff_opacity = self_opacity * inherited_opacity;
            const bool propagate_container_opacity =
                is_win_layout_container(n.kind()) && !n.children().empty() && eff_opacity < 0.999F;
            com_ptr<ID2D1Layer> opacity_layer;
            bool opacity_pushed = false;
            const D2D1_RECT_F box_rect{x, y, x + w, y + h};
            if (!propagate_container_opacity && eff_opacity < 0.999F &&
                SUCCEEDED(rt->CreateLayer(opacity_layer.put())) && opacity_layer)
            {
                D2D1_LAYER_PARAMETERS lp{};
                lp.contentBounds = box_rect;
                lp.geometricMask = nullptr;
                lp.maskAntialiasMode = D2D1_ANTIALIAS_MODE_PER_PRIMITIVE;
                lp.maskTransform = D2D1_MATRIX_3X2_F{1.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F};
                lp.opacity = eff_opacity;
                lp.opacityBrush = nullptr;
                lp.layerOptions = D2D1_LAYER_OPTIONS_NONE;
                rt->PushLayer(&lp, opacity_layer.get());
                opacity_pushed = true;
            }

            bool cv_hgrid_clip_pushed = false;
            if (cv_hgrid_item)
            {
                const D2D1_RECT_F hg_clip{orig_x - static_cast<FLOAT>(cv_hgrid_margin.left),
                                          orig_y - static_cast<FLOAT>(cv_hgrid_margin.top),
                                          orig_x + orig_w + static_cast<FLOAT>(cv_hgrid_margin.right),
                                          orig_y + h + static_cast<FLOAT>(cv_hgrid_margin.bottom)};
                rt->PushAxisAlignedClip(hg_clip, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                cv_hgrid_clip_pushed = true;
            }
            com_ptr<ID2D1Layer> cv_vlist_clip_layer;
            bool cv_vlist_clip_pushed = false;
            if (cv_vlist_filled_clip && factory != nullptr)
            {
                com_ptr<ID2D1RoundedRectangleGeometry> lvi_geom;
                const D2D1_RECT_F lvi_rect{orig_x, orig_y, orig_x + orig_w, orig_y + h};
                if (SUCCEEDED(factory->CreateRoundedRectangleGeometry(D2D1_ROUNDED_RECT{lvi_rect, 5.0F, 5.0F},
                                                                      lvi_geom.put())) &&
                    lvi_geom && SUCCEEDED(rt->CreateLayer(cv_vlist_clip_layer.put())) && cv_vlist_clip_layer)
                {
                    D2D1_LAYER_PARAMETERS lp{};
                    lp.contentBounds = lvi_rect;
                    lp.geometricMask = lvi_geom.get();
                    lp.maskAntialiasMode = D2D1_ANTIALIAS_MODE_ALIASED;
                    lp.maskTransform = D2D1_MATRIX_3X2_F{1.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F};
                    lp.opacity = 1.0F;
                    lp.opacityBrush = nullptr;
                    lp.layerOptions = D2D1_LAYER_OPTIONS_INITIALIZE_FOR_CLEARTYPE;
                    rt->PushLayer(&lp, cv_vlist_clip_layer.get());
                    cv_vlist_clip_pushed = true;
                }
            }
            com_ptr<ID2D1Layer> node_clip_layer;
            bool node_geom_clip_pushed = false;
            bool node_axis_clip_pushed = false;
            const bool defer_geom_clip = (n.kind() == core::control_kind::image) && n.is_prop_set(core::prop_id::clip);
            if (n.is_prop_set(core::prop_id::clip) && !defer_geom_clip)
            {
                const auto& clip_ref = n.get<core::geometry_ref>(core::prop_id::clip);
                if (clip_ref.ptr)
                {
                    if (auto clip_geom = build_clip_geometry(factory, clip_ref, 0.0F, 0.0F, w, h))
                    {
                        if (SUCCEEDED(rt->CreateLayer(node_clip_layer.put())) && node_clip_layer)
                        {
                            D2D1_LAYER_PARAMETERS clp{};
                            clp.contentBounds = box_rect;
                            clp.geometricMask = clip_geom.get();
                            clp.maskAntialiasMode = D2D1_ANTIALIAS_MODE_ALIASED;
                            clp.maskTransform = D2D1::Matrix3x2F::Translation(x, y);
                            clp.opacity = 1.0F;
                            clp.opacityBrush = nullptr;
                            clp.layerOptions = D2D1_LAYER_OPTIONS_NONE;
                            rt->PushLayer(&clp, node_clip_layer.get());
                            node_geom_clip_pushed = true;
                        }
                    }
                }
            }
            else if (n.kind() == core::control_kind::scroll_view || n.kind() == core::control_kind::collection_view ||
                     n.kind() == core::control_kind::carousel_view)
            {
                rt->PushAxisAlignedClip(box_rect, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                node_axis_clip_pushed = true;
            }

            const gfx::corner_radius cr = n.get<gfx::corner_radius>(core::prop_id::corner_radius);
            const bool default_btn_radius =
                (n.kind() == core::control_kind::button || n.kind() == core::control_kind::image_button ||
                 n.kind() == core::control_kind::switch_control) &&
                !n.is_prop_set(core::prop_id::corner_radius);
            const bool default_frame_radius =
                (n.kind() == core::control_kind::frame) && !n.is_prop_set(core::prop_id::corner_radius);
            const FLOAT raw_rad =
                default_btn_radius
                    ? 4.0F
                    : (default_frame_radius
                           ? 5.0F
                           : static_cast<FLOAT>(
                                 std::max({cr.top_left, cr.top_right, cr.bottom_left, cr.bottom_right})));
            const FLOAT rad_x = std::clamp(raw_rad, 0.0F, std::max(0.0F, w * 0.5F));
            const FLOAT rad_y = std::clamp(raw_rad, 0.0F, std::max(0.0F, h * 0.5F));

            const bool is_border = (n.kind() == core::control_kind::border);
            const bool self_managed_chrome = n.kind() == core::control_kind::picker ||
                                             n.kind() == core::control_kind::date_picker ||
                                             n.kind() == core::control_kind::time_picker ||
                                             n.kind() == core::control_kind::stepper;
            com_ptr<ID2D1Geometry> border_geom;
            com_ptr<ID2D1Layer> border_clip_layer;
            bool border_clip_pushed = false;

            if (cv_item_selected && !cv_multi_grid_item && (cv_multi_list_item || cv_single_list_selected))
            {
                const gfx::thickness cv_m = n.margin();
                const FLOAT slot_x = orig_x - static_cast<FLOAT>(cv_m.left);
                const FLOAT slot_y = orig_y - static_cast<FLOAT>(cv_m.top);
                const FLOAT slot_w = orig_w + static_cast<FLOAT>(cv_m.left + cv_m.right);
                const FLOAT slot_h = h + static_cast<FLOAT>(cv_m.top + cv_m.bottom);
                const gfx::color pill_col = dark_theme ? gfx::color::from_rgba_u8(45, 45, 45, 255)
                                                       : gfx::color::from_rgba_u8(246, 246, 246, 255);
                const FLOAT pill_bottom = cv_multi_list_item
                                              ? std::min(slot_y + slot_h, std::max(slot_y + 18.0F, slot_y + slot_h - 2.0F))
                                              : std::max(slot_y + 3.0F, slot_y + slot_h - 2.0F);
                if (auto pill_br = create_solid_brush(rt, pill_col))
                {
                    rt->FillRoundedRectangle(
                        D2D1_ROUNDED_RECT{
                            D2D1_RECT_F{slot_x + 4.0F, slot_y + 2.0F, std::max(slot_x + 5.0F, slot_x + slot_w - 4.0F),
                                        pill_bottom},
                            4.0F, 4.0F},
                        pill_br.get());
                }
            }
            else if (cv_item_selected && cv_multi_grid_item)
            {
                const gfx::thickness cv_m = n.margin();
                const FLOAT slot_x = orig_x - static_cast<FLOAT>(cv_m.left);
                const FLOAT slot_y = orig_y - static_cast<FLOAT>(cv_m.top);
                const FLOAT slot_w = orig_w + static_cast<FLOAT>(cv_m.left + cv_m.right);
                const FLOAT slot_h = h + static_cast<FLOAT>(cv_m.top + cv_m.bottom);
                const gfx::color card_fill = dark_theme ? gfx::color::from_rgba_u8(41, 41, 41, 255)
                                                        : gfx::color::from_rgba_u8(249, 249, 249, 255);
                if (auto fill_br = create_solid_brush(rt, card_fill))
                {
                    rt->FillRoundedRectangle(
                        D2D1_ROUNDED_RECT{
                            D2D1_RECT_F{slot_x + 3.0F, slot_y + 3.0F, std::max(slot_x + 4.0F, slot_x + slot_w - 3.0F),
                                        std::max(slot_y + 4.0F, slot_y + slot_h - 3.0F)},
                            1.5F, 1.5F},
                        fill_br.get());
                }
            }

            const bool no_opaque_anc_bg = !has_opaque_ancestor_bg(n);
            bool defer_dark_default_btn_crt = false;
            if (!is_shape && !self_managed_chrome)
            {
                // Translate local brush space so gradient coordinates map cleanly onto box_rect.
                D2D1_MATRIX_3X2_F cur_xf{};
                rt->GetTransform(&cur_xf);
                D2D1_MATRIX_3X2_F tr = cur_xf;
                tr.dx = x * cur_xf.m11 + y * cur_xf.m21 + cur_xf.dx;
                tr.dy = x * cur_xf.m12 + y * cur_xf.m22 + cur_xf.dy;
                rt->SetTransform(&tr);
                const D2D1_RECT_F local_box{0.0F, 0.0F, w, h};
                com_ptr<ID2D1Layer> self_bg_opacity_layer;
                bool self_bg_opacity_pushed = false;
                if (propagate_container_opacity &&
                    SUCCEEDED(rt->CreateLayer(self_bg_opacity_layer.put())) && self_bg_opacity_layer)
                {
                    D2D1_LAYER_PARAMETERS slp{};
                    slp.contentBounds = local_box;
                    slp.geometricMask = nullptr;
                    slp.maskAntialiasMode = D2D1_ANTIALIAS_MODE_PER_PRIMITIVE;
                    slp.maskTransform = D2D1_MATRIX_3X2_F{1.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F};
                    slp.opacity = eff_opacity;
                    slp.opacityBrush = nullptr;
                    slp.layerOptions = D2D1_LAYER_OPTIONS_NONE;
                    rt->PushLayer(&slp, self_bg_opacity_layer.get());
                    self_bg_opacity_pushed = true;
                }

                auto bg_brush = create_d2d_brush(rt, n.get<gfx::paint>(core::prop_id::background), w, h);
                if (!bg_brush && n.is_prop_set(core::prop_id::background_color))
                {
                    if (auto sb = create_solid_brush(rt, n.get<gfx::color>(core::prop_id::background_color)))
                    {
                        sb->QueryInterface(__uuidof(ID2D1Brush), bg_brush.put_void());
                    }
                }
                const bool is_frame = (n.kind() == core::control_kind::frame);
                const bool default_button_chrome = !bg_brush && n.kind() == core::control_kind::button;
                if (default_button_chrome)
                {
                    const gfx::color btn_fill =
                        is_disabled_default_btn
                            ? (dark_theme ? gfx::color::from_rgba_u8(255, 255, 255, 11)
                                          : gfx::color::from_rgba_u8(249, 249, 249, 77))
                            : (dark_theme ? gfx::color::from_rgba_u8(255, 255, 255, 15)
                                          : gfx::color::from_rgba_u8(255, 255, 255, 179));
                    if (auto sb = create_solid_brush(rt, btn_fill))
                    {
                        sb->QueryInterface(__uuidof(ID2D1Brush), bg_brush.put_void());
                    }
                }
                else if (!bg_brush && is_frame)
                {
                    if (auto sb = create_solid_brush(rt, gfx::colors::white))
                    {
                        sb->QueryInterface(__uuidof(ID2D1Brush), bg_brush.put_void());
                    }
                }
                else if (!bg_brush && !dark_theme &&
                         (n.kind() == core::control_kind::web_view ||
                          n.kind() == core::control_kind::hybrid_web_view))
                {
                    if (auto sb = create_solid_brush(rt, gfx::color::from_rgba_u8(243, 243, 243, 255)))
                    {
                        sb->QueryInterface(__uuidof(ID2D1Brush), bg_brush.put_void());
                    }
                }

                const bool is_image_button = (n.kind() == core::control_kind::image_button);
                const bool is_button_default_border =
                    (n.kind() == core::control_kind::button || is_image_button) &&
                    !n.is_prop_set(core::prop_id::border_width) && !n.is_prop_set(core::prop_id::border_color);
                const double bw_d =
                    resolve_border_thickness(n, default_button_chrome || is_button_default_border || is_image_button);
                const FLOAT bw = (std::isfinite(bw_d) && bw_d > 0.0) ? static_cast<FLOAT>(bw_d) : 0.0F;
                bool border_outer_inset_fill = false;
                if (is_border)
                {
                    const auto& ss_ref = n.get<core::geometry_ref>(core::prop_id::stroke_shape);
                    border_outer_inset_fill =
                        bw > 0.0F && w > 1.0F && h > 1.0F &&
                        (!ss_ref.ptr || ss_ref.ptr->kind == core::geometry_kind::rectangle ||
                         ss_ref.ptr->kind == core::geometry_kind::round_rectangle ||
                         ss_ref.ptr->kind == core::geometry_kind::ellipse);
                    border_geom =
                        build_border_geometry(factory, n, 0.0F, 0.0F, w, h, border_outer_inset_fill ? 0.5F : (bw * 0.5F));
                }

                com_ptr<ID2D1Layer> btn_corner_clip_layer;
                bool btn_corner_clip_pushed = false;
                const bool untransformed = std::abs(rot) <= 0.001 && std::abs(sc - 1.0) <= 0.001;
                defer_dark_default_btn_crt =
                    dark_theme && no_opaque_anc_bg && untransformed && default_button_chrome &&
                    !propagate_container_opacity &&
                    !n.is_prop_set(core::prop_id::border_width) && !n.is_prop_set(core::prop_id::border_color) &&
                    !n.is_prop_set(core::prop_id::stroke) && !n.is_prop_set(core::prop_id::stroke_thickness) &&
                    w >= 2.0F && h >= 2.0F && w <= 2048.0F && h <= 2048.0F;
                const bool is_scaled_btn =
                    n.kind() == core::control_kind::button && std::abs(rot) <= 0.001 && std::abs(sc - 1.0) > 0.001;
                const bool use_btn_clip =
                    !defer_dark_default_btn_crt && (untransformed || is_scaled_btn) &&
                    (n.kind() == core::control_kind::button || is_image_button ||
                     (n.kind() == core::control_kind::switch_control && bg_brush)) &&
                    (default_btn_radius || (rad_x > 0.0F && rad_y > 0.0F)) &&
                    w >= 2.0F && h >= 2.0F;
                const bool use_frame_clip = untransformed && is_frame && rad_x > 0.0F && w >= 4.0F && h >= 4.0F;
                const bool use_rb_clip =
                    untransformed && n.kind() == core::control_kind::radio_button && bw > 0.0F && rad_x > 0.0F &&
                    w >= 12.0F && h >= 12.0F;
                if (use_btn_clip || use_frame_clip || use_rb_clip)
                {
                    const D2D1_RECT_F clip_box =
                        (use_frame_clip && bw > 0.0F)
                            ? D2D1_RECT_F{0.0F, 0.0F, std::max(0.0F, w - 0.0625F), std::max(0.0F, h - 0.0625F)}
                            : local_box;
                    const FLOAT clip_tol = is_scaled_btn ? D2D1_DEFAULT_FLATTENING_TOLERANCE : 0.5F;
                    auto clip_mask_geom =
                        simplify_rounded_rect_dwmcore(factory, D2D1_ROUNDED_RECT{clip_box, rad_x, rad_y}, clip_tol);
                    if (clip_mask_geom && SUCCEEDED(rt->CreateLayer(btn_corner_clip_layer.put())) &&
                        btn_corner_clip_layer)
                    {
                        D2D1_LAYER_PARAMETERS bclp{};
                        bclp.contentBounds = local_box;
                        bclp.geometricMask = clip_mask_geom.get();
                        bclp.maskAntialiasMode = D2D1_ANTIALIAS_MODE_ALIASED;
                        const FLOAT corner_mask_shift =
                            (!is_scaled_btn && (bw <= 0.0F || is_button_default_border) &&
                             n.kind() != core::control_kind::switch_control)
                                ? -0.03125F
                                : 0.0F;
                        bclp.maskTransform =
                            D2D1_MATRIX_3X2_F{1.0F, 0.0F, 0.0F, 1.0F, corner_mask_shift, corner_mask_shift};
                        bclp.opacity = 1.0F;
                        bclp.opacityBrush = nullptr;
                        bclp.layerOptions = D2D1_LAYER_OPTIONS_NONE;
                        rt->PushLayer(&bclp, btn_corner_clip_layer.get());
                        btn_corner_clip_pushed = true;
                    }
                }

                bool border_drawn_via_crt = false;
                const FLOAT half_bw = bw * 0.5F;
                const bool border_has_stroke_paint =
                    n.is_prop_set(core::prop_id::stroke) ||
                    (n.is_prop_set(core::prop_id::border_color) &&
                     n.get<gfx::color>(core::prop_id::border_color).a > 0.0F);
                const bool use_border_fractional_crt =
                    is_border && border_outer_inset_fill && (bg_brush || border_has_stroke_paint) &&
                    std::abs(half_bw - std::round(half_bw)) > 0.01F &&
                    std::abs(rot) <= 0.001 && std::abs(sc - 1.0) <= 0.001 &&
                    w > bw && h > bw;
                if (use_border_fractional_crt)
                {
                    const bool border_has_dash = !n.get<core::double_list>(core::prop_id::stroke_dash_array).empty();
                    const FLOAT pad = border_has_dash ? std::floor(half_bw) : std::ceil(half_bw);
                    const FLOAT path_w = w - bw;
                    const FLOAT path_h = h - bw;
                    const FLOAT bmp_w = border_has_dash ? std::ceil(w) : (std::ceil(path_w) + 2.0F * pad);
                    const FLOAT bmp_h = border_has_dash ? std::ceil(h) : (std::ceil(path_h) + 2.0F * pad);
                    if (bmp_w >= 2.0F && bmp_h >= 2.0F && bmp_w <= 2048.0F && bmp_h <= 2048.0F)
                    {
                        com_ptr<ID2D1BitmapRenderTarget> crt;
                        if (SUCCEEDED(rt->CreateCompatibleRenderTarget(D2D1_SIZE_F{bmp_w, bmp_h}, crt.put())) && crt)
                        {
                            if (auto local_pg = build_border_geometry(factory, n, 0.0F, 0.0F, path_w, path_h, 0.5F))
                            {
                                bool ok_all = true;
                                const FLOAT dst_x = -pad + half_bw;
                                const FLOAT dst_y = -pad + half_bw;
                                const FLOAT comp_w = std::ceil(w);
                                const FLOAT comp_h = std::ceil(h);
                                com_ptr<ID2D1BitmapRenderTarget> comp_crt;
                                bool comp_open = false;
                                if (bg_brush && border_has_stroke_paint &&
                                    comp_w >= 2.0F && comp_h >= 2.0F && comp_w <= 2048.0F && comp_h <= 2048.0F &&
                                    SUCCEEDED(rt->CreateCompatibleRenderTarget(D2D1_SIZE_F{comp_w, comp_h},
                                                                               comp_crt.put())) &&
                                    comp_crt)
                                {
                                    comp_crt->BeginDraw();
                                    comp_crt->Clear(D2D1_COLOR_F{0.0F, 0.0F, 0.0F, 0.0F});
                                    comp_open = true;
                                }
                                auto blit_crt_bmp = [&](ID2D1Bitmap* bmp, bool is_stroke) -> bool {
                                    ID2D1RenderTarget* dst_rt = comp_open ? comp_crt.get() : rt;
                                    if (!border_has_dash)
                                    {
                                        dst_rt->DrawBitmap(bmp, D2D1_RECT_F{dst_x, dst_y, dst_x + bmp_w, dst_y + bmp_h},
                                                           1.0F, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                                        return true;
                                    }
                                    const D2D1_BITMAP_BRUSH_PROPERTIES bbp{
                                        D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP,
                                        D2D1_BITMAP_INTERPOLATION_MODE_LINEAR};
                                    com_ptr<ID2D1BitmapBrush> bbr;
                                    if (FAILED(dst_rt->CreateBitmapBrush(bmp, &bbp, nullptr, bbr.put())) || !bbr)
                                    {
                                        return false;
                                    }
                                    const FLOAT overhang = half_bw - pad;
                                    bbr->SetTransform(D2D1::Matrix3x2F::Translation(overhang, overhang));
                                    dst_rt->FillRectangle(local_box, bbr.get());
                                    if (is_stroke && overhang > 0.01F && overhang <= 1.0F)
                                    {
                                        bbr->SetOpacity(overhang);
                                        dst_rt->FillRectangle(D2D1_RECT_F{0.0F, 0.0F, w, 1.0F}, bbr.get());
                                        if (h > 1.0F)
                                        {
                                            dst_rt->FillRectangle(D2D1_RECT_F{0.0F, 1.0F, 1.0F, h}, bbr.get());
                                        }
                                    }
                                    return true;
                                };
                                if (bg_brush)
                                {
                                    auto crt_bg = create_d2d_brush(
                                        crt.get(), n.get<gfx::paint>(core::prop_id::background),
                                        std::max(1.0F, path_w - 1.0F), std::max(1.0F, path_h - 1.0F), true);
                                    if (!crt_bg && n.is_prop_set(core::prop_id::background_color))
                                    {
                                        if (auto sb = create_solid_brush(
                                                crt.get(), n.get<gfx::color>(core::prop_id::background_color)))
                                        {
                                            sb->QueryInterface(__uuidof(ID2D1Brush), crt_bg.put_void());
                                        }
                                    }
                                    if (crt_bg)
                                    {
                                        crt->BeginDraw();
                                        crt->Clear(D2D1_COLOR_F{0.0F, 0.0F, 0.0F, 0.0F});
                                        crt->SetTransform(D2D1::Matrix3x2F::Translation(pad, pad));
                                        crt->FillGeometry(local_pg.get(), crt_bg.get());
                                        com_ptr<ID2D1Bitmap> fill_bmp;
                                        if (SUCCEEDED(crt->EndDraw()) &&
                                            SUCCEEDED(crt->GetBitmap(fill_bmp.put())) && fill_bmp)
                                        {
                                            ok_all = blit_crt_bmp(fill_bmp.get(), false);
                                        }
                                        else
                                        {
                                            ok_all = false;
                                        }
                                    }
                                    else
                                    {
                                        ok_all = false;
                                    }
                                }
                                if (ok_all && border_has_stroke_paint)
                                {
                                    com_ptr<ID2D1Brush> crt_stroke;
                                    if (n.is_prop_set(core::prop_id::stroke))
                                    {
                                        crt_stroke = create_d2d_brush(
                                            crt.get(), n.get<gfx::paint>(core::prop_id::stroke), path_w, path_h);
                                    }
                                    else if (n.is_prop_set(core::prop_id::border_color))
                                    {
                                        if (auto sb = create_solid_brush(
                                                crt.get(), n.get<gfx::color>(core::prop_id::border_color)))
                                        {
                                            sb->QueryInterface(__uuidof(ID2D1Brush), crt_stroke.put_void());
                                        }
                                    }
                                    if (crt_stroke)
                                    {
                                        crt->BeginDraw();
                                        crt->Clear(D2D1_COLOR_F{0.0F, 0.0F, 0.0F, 0.0F});
                                        crt->SetTransform(D2D1::Matrix3x2F::Translation(pad, pad));
                                        auto ss = create_stroke_style(factory, n, bw);
                                        crt->DrawGeometry(local_pg.get(), crt_stroke.get(), bw, ss.get());
                                        com_ptr<ID2D1Bitmap> stroke_bmp;
                                        if (SUCCEEDED(crt->EndDraw()) &&
                                            SUCCEEDED(crt->GetBitmap(stroke_bmp.put())) && stroke_bmp)
                                        {
                                            ok_all = blit_crt_bmp(stroke_bmp.get(), true);
                                        }
                                        else
                                        {
                                            ok_all = false;
                                        }
                                    }
                                    else
                                    {
                                        ok_all = false;
                                    }
                                }
                                if (comp_open)
                                {
                                    com_ptr<ID2D1Bitmap> comp_bmp;
                                    if (SUCCEEDED(comp_crt->EndDraw()) && ok_all &&
                                        SUCCEEDED(comp_crt->GetBitmap(comp_bmp.put())) && comp_bmp)
                                    {
                                        rt->DrawBitmap(comp_bmp.get(), D2D1_RECT_F{0.0F, 0.0F, comp_w, comp_h}, 1.0F,
                                                       D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
                                    }
                                    else
                                    {
                                        ok_all = false;
                                    }
                                }
                                border_drawn_via_crt = ok_all;
                            }
                        }
                    }
                }

                bool rot_btn_chrome_drawn = false;
                if (default_button_chrome && !defer_dark_default_btn_crt && std::isfinite(rot) &&
                    std::abs(rot) > 0.001 && std::abs(sc - 1.0) <= 0.001 &&
                    !n.is_prop_set(core::prop_id::border_width) && !n.is_prop_set(core::prop_id::border_color) &&
                    !n.is_prop_set(core::prop_id::stroke) && !n.is_prop_set(core::prop_id::stroke_thickness) &&
                    w >= 2.0F && h >= 2.0F && w <= 2048.0F && h <= 2048.0F)
                {
                    const FLOAT cbmp_w = std::ceil(w);
                    const FLOAT cbmp_h = std::ceil(h);
                    com_ptr<ID2D1Bitmap> rc_bmp;
                    com_ptr<ID2D1DeviceContext> rc_dc;
                    const bool has_rc_dc =
                        SUCCEEDED(rt->QueryInterface(__uuidof(ID2D1DeviceContext), rc_dc.put_void())) && rc_dc;
                    auto paint_rot_btn_chrome = [&](ID2D1RenderTarget* dst_rt) {
                        dst_rt->BeginDraw();
                        dst_rt->Clear(D2D1_COLOR_F{0.0F, 0.0F, 0.0F, 0.0F});
                        const gfx::color btn_fill =
                            is_disabled_default_btn
                                ? (dark_theme ? gfx::color::from_rgba_u8(255, 255, 255, 11)
                                              : gfx::color::from_rgba_u8(249, 249, 249, 77))
                                : (dark_theme ? gfx::color::from_rgba_u8(255, 255, 255, 15)
                                              : gfx::color::from_rgba_u8(255, 255, 255, 179));
                        if (auto fbg = create_solid_brush(dst_rt, btn_fill))
                        {
                            const FLOAT fr_x = std::max(0.0F, rad_x - 0.5F);
                            const FLOAT fr_y = std::max(0.0F, rad_y - 0.5F);
                            const D2D1_RECT_F fill_box{1.0F, 1.0F, std::max(1.0F, w - 1.0F), std::max(1.0F, h - 1.0F)};
                            dst_rt->FillRoundedRectangle(D2D1_ROUNDED_RECT{fill_box, fr_x, fr_y}, fbg.get());
                        }
                        com_ptr<ID2D1Brush> rc_b_brush;
                        if (is_disabled_default_btn)
                        {
                            const gfx::color dis_stroke = dark_theme ? gfx::color::from_rgba_u8(255, 255, 255, 18)
                                                                     : gfx::color::from_rgba_u8(0, 0, 0, 15);
                            if (auto sb = create_solid_brush(dst_rt, dis_stroke))
                            {
                                sb->QueryInterface(__uuidof(ID2D1Brush), rc_b_brush.put_void());
                            }
                        }
                        else
                        {
                            rc_b_brush = create_elevation_border_brush(dst_rt, h, dark_theme);
                        }
                        if (rc_b_brush)
                        {
                            const D2D1_ROUNDED_RECT border_rr{
                                D2D1_RECT_F{0.5F, 0.5F, std::max(0.5F, w - 0.5F), std::max(0.5F, h - 0.5F)}, rad_x,
                                rad_y};
                            dst_rt->DrawRoundedRectangle(border_rr, rc_b_brush.get(), 1.0F);
                        }
                        return SUCCEEDED(dst_rt->EndDraw());
                    };
                    if (has_rc_dc)
                    {
                        com_ptr<ID2D1Device> rc_dev;
                        com_ptr<ID2D1DeviceContext> off_dc;
                        com_ptr<ID2D1Bitmap1> f16_bmp;
                        D2D1_BITMAP_PROPERTIES1 f16_bp{};
                        f16_bp.pixelFormat =
                            D2D1_PIXEL_FORMAT{DXGI_FORMAT_R16G16B16A16_FLOAT, D2D1_ALPHA_MODE_PREMULTIPLIED};
                        f16_bp.dpiX = 96.0F;
                        f16_bp.dpiY = 96.0F;
                        f16_bp.bitmapOptions = D2D1_BITMAP_OPTIONS_TARGET;
                        rc_dc->GetDevice(rc_dev.put());
                        if (rc_dev &&
                            SUCCEEDED(rc_dev->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, off_dc.put())) &&
                            off_dc &&
                            SUCCEEDED(off_dc->CreateBitmap(
                                D2D1_SIZE_U{static_cast<UINT32>(cbmp_w), static_cast<UINT32>(cbmp_h)}, nullptr, 0U,
                                &f16_bp, f16_bmp.put())) &&
                            f16_bmp)
                        {
                            off_dc->SetTarget(f16_bmp.get());
                            off_dc->SetDpi(96.0F, 96.0F);
                            if (paint_rot_btn_chrome(off_dc.get()))
                            {
                                f16_bmp->QueryInterface(__uuidof(ID2D1Bitmap), rc_bmp.put_void());
                            }
                        }
                    }
                    if (!rc_bmp)
                    {
                        com_ptr<ID2D1BitmapRenderTarget> rc_crt;
                        if (SUCCEEDED(rt->CreateCompatibleRenderTarget(D2D1_SIZE_F{cbmp_w, cbmp_h}, rc_crt.put())) &&
                            rc_crt && paint_rot_btn_chrome(rc_crt.get()))
                        {
                            (void)rc_crt->GetBitmap(rc_bmp.put());
                        }
                    }
                    if (rc_bmp)
                    {
                        {
                            constexpr FLOAT k_mask_shift = -0.03125F;
                            const D2D1_RECT_F shifted_box{k_mask_shift, k_mask_shift, w + k_mask_shift,
                                                          h + k_mask_shift};
                            auto clip_geom = simplify_rounded_rect_dwmcore(
                                factory, D2D1_ROUNDED_RECT{shifted_box, rad_x, rad_y},
                                D2D1_DEFAULT_FLATTENING_TOLERANCE);
                            com_ptr<ID2D1Brush> use_br;
                            const D2D1_BITMAP_BRUSH_PROPERTIES bbp{D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP,
                                                                   D2D1_BITMAP_INTERPOLATION_MODE_LINEAR};
                            com_ptr<ID2D1BitmapBrush> bb;
                            if (SUCCEEDED(rt->CreateBitmapBrush(rc_bmp.get(), &bbp, nullptr, bb.put())) && bb)
                            {
                                bb->QueryInterface(__uuidof(ID2D1Brush), use_br.put_void());
                            }
                            if (clip_geom && use_br)
                            {
                                const FLOAT r_mask_x = rad_x + 1.0F;
                                const FLOAT r_mask_y = rad_y + 1.0F;
                                const FLOAT r_bulge_x = rad_x + 0.5F;
                                const FLOAT r_bulge_y = rad_y + 0.5F;
                                if (rad_x > 0.0F && rad_y > 0.0F && w > 2.0F * r_mask_x && h > 2.0F * r_mask_y)
                                {
                                    constexpr FLOAT k_pad = 1.0F;
                                    com_ptr<ID2D1RectangleGeometry> pad_rect;
                                    com_ptr<ID2D1RectangleGeometry> c0;
                                    com_ptr<ID2D1RectangleGeometry> c1;
                                    com_ptr<ID2D1RectangleGeometry> c2;
                                    com_ptr<ID2D1RectangleGeometry> c3;
                                    com_ptr<ID2D1GeometryGroup> outer_corners;
                                    com_ptr<ID2D1PathGeometry> spandrels;
                                    com_ptr<ID2D1GeometrySink> sp_sink;
                                    com_ptr<ID2D1PathGeometry> corner_mask;
                                    com_ptr<ID2D1GeometrySink> out_sink;
                                    com_ptr<ID2D1RectangleGeometry> bc0;
                                    com_ptr<ID2D1RectangleGeometry> bc1;
                                    com_ptr<ID2D1RectangleGeometry> bc2;
                                    com_ptr<ID2D1RectangleGeometry> bc3;
                                    com_ptr<ID2D1GeometryGroup> bulge_corners;
                                    com_ptr<ID2D1RectangleGeometry> sbox_geom;
                                    com_ptr<ID2D1PathGeometry> bulge_box;
                                    com_ptr<ID2D1GeometrySink> bulge_sink;
                                    com_ptr<ID2D1Layer> rc_layer;
                                    if (SUCCEEDED(factory->CreateRectangleGeometry(
                                            D2D1_RECT_F{-k_pad, -k_pad, w + k_pad, h + k_pad}, pad_rect.put())) &&
                                        SUCCEEDED(factory->CreateRectangleGeometry(
                                            D2D1_RECT_F{-k_pad, -k_pad, k_mask_shift + r_mask_x,
                                                        k_mask_shift + r_mask_y},
                                            c0.put())) &&
                                        SUCCEEDED(factory->CreateRectangleGeometry(
                                            D2D1_RECT_F{k_mask_shift + w - r_mask_x, -k_pad, w + k_pad,
                                                        k_mask_shift + r_mask_y},
                                            c1.put())) &&
                                        SUCCEEDED(factory->CreateRectangleGeometry(
                                            D2D1_RECT_F{-k_pad, k_mask_shift + h - r_mask_y,
                                                        k_mask_shift + r_mask_x, h + k_pad},
                                            c2.put())) &&
                                        SUCCEEDED(factory->CreateRectangleGeometry(
                                            D2D1_RECT_F{k_mask_shift + w - r_mask_x, k_mask_shift + h - r_mask_y,
                                                        w + k_pad, h + k_pad},
                                            c3.put())) &&
                                        SUCCEEDED(factory->CreateRectangleGeometry(
                                            D2D1_RECT_F{-k_pad, -k_pad, k_mask_shift + r_bulge_x,
                                                        k_mask_shift + r_bulge_y},
                                            bc0.put())) &&
                                        SUCCEEDED(factory->CreateRectangleGeometry(
                                            D2D1_RECT_F{k_mask_shift + w - r_bulge_x, -k_pad, w + k_pad,
                                                        k_mask_shift + r_bulge_y},
                                            bc1.put())) &&
                                        SUCCEEDED(factory->CreateRectangleGeometry(
                                            D2D1_RECT_F{-k_pad, k_mask_shift + h - r_bulge_y,
                                                        k_mask_shift + r_bulge_x, h + k_pad},
                                            bc2.put())) &&
                                        SUCCEEDED(factory->CreateRectangleGeometry(
                                            D2D1_RECT_F{k_mask_shift + w - r_bulge_x, k_mask_shift + h - r_bulge_y,
                                                        w + k_pad, h + k_pad},
                                            bc3.put())) &&
                                        SUCCEEDED(factory->CreateRectangleGeometry(shifted_box, sbox_geom.put())))
                                    {
                                        ID2D1Geometry* corner_arr[4] = {c0.get(), c1.get(), c2.get(), c3.get()};
                                        ID2D1Geometry* bulge_arr[4] = {bc0.get(), bc1.get(), bc2.get(), bc3.get()};
                                        if (SUCCEEDED(factory->CreateGeometryGroup(D2D1_FILL_MODE_WINDING, corner_arr,
                                                                                   4U, outer_corners.put())) &&
                                            SUCCEEDED(factory->CreatePathGeometry(spandrels.put())) &&
                                            SUCCEEDED(spandrels->Open(sp_sink.put())) &&
                                            SUCCEEDED(outer_corners->CombineWithGeometry(
                                                clip_geom.get(), D2D1_COMBINE_MODE_EXCLUDE, nullptr, 0.01F,
                                                sp_sink.get())) &&
                                            SUCCEEDED(sp_sink->Close()) &&
                                            SUCCEEDED(factory->CreatePathGeometry(corner_mask.put())) &&
                                            SUCCEEDED(corner_mask->Open(out_sink.put())) &&
                                            SUCCEEDED(pad_rect->CombineWithGeometry(
                                                spandrels.get(), D2D1_COMBINE_MODE_EXCLUDE, nullptr, 0.01F,
                                                out_sink.get())) &&
                                            SUCCEEDED(out_sink->Close()) &&
                                            SUCCEEDED(factory->CreateGeometryGroup(D2D1_FILL_MODE_WINDING, bulge_arr,
                                                                                   4U, bulge_corners.put())) &&
                                            SUCCEEDED(factory->CreatePathGeometry(bulge_box.put())) &&
                                            SUCCEEDED(bulge_box->Open(bulge_sink.put())) &&
                                            SUCCEEDED(sbox_geom->CombineWithGeometry(
                                                bulge_corners.get(), D2D1_COMBINE_MODE_UNION, nullptr, 0.01F,
                                                bulge_sink.get())) &&
                                            SUCCEEDED(bulge_sink->Close()) &&
                                            SUCCEEDED(rt->CreateLayer(rc_layer.put())) && rc_layer)
                                        {
                                            D2D1_LAYER_PARAMETERS lp{};
                                            lp.contentBounds = D2D1_RECT_F{-k_pad, -k_pad, w + k_pad, h + k_pad};
                                            lp.geometricMask = corner_mask.get();
                                            lp.maskAntialiasMode = D2D1_ANTIALIAS_MODE_ALIASED;
                                            lp.maskTransform = D2D1::Matrix3x2F::Identity();
                                            lp.opacity = 1.0F;
                                            lp.opacityBrush = nullptr;
                                            lp.layerOptions = D2D1_LAYER_OPTIONS_NONE;
                                            rt->PushLayer(&lp, rc_layer.get());
                                            rt->FillGeometry(bulge_box.get(), use_br.get());
                                            rt->PopLayer();
                                            rot_btn_chrome_drawn = true;
                                        }
                                    }
                                }
                                if (!rot_btn_chrome_drawn)
                                {
                                    rt->FillGeometry(clip_geom.get(), use_br.get());
                                    rot_btn_chrome_drawn = true;
                                }
                            }
                        }
                    }
                }

                if (bg_brush && !border_drawn_via_crt && !defer_dark_default_btn_crt && !rot_btn_chrome_drawn)
                {
                    const auto& ss_snap = n.get<core::geometry_ref>(core::prop_id::stroke_shape);
                    const bool is_unstroked_rect_border =
                        is_border && bw <= 0.0F && rad_x <= 0.0F && std::abs(rot) <= 0.001 && std::abs(sc - 1.0) <= 0.001 &&
                        (!ss_snap.ptr || ss_snap.ptr->kind == core::geometry_kind::rectangle);
                    if (is_unstroked_rect_border)
                    {
                        const FLOAT rx0 = std::round(x) - x;
                        const FLOAT ry0 = std::round(y) - y;
                        const FLOAT rx1 = std::round(x + w) - x;
                        const FLOAT ry1 = std::round(y + h) - y;
                        rt->FillRectangle(D2D1_RECT_F{rx0, ry0, std::max(rx0, rx1), std::max(ry0, ry1)},
                                          bg_brush.get());
                    }
                    else if (is_border && border_geom)
                    {
                        com_ptr<ID2D1Geometry> fill_geom;
                        if (bw > 0.0F && border_outer_inset_fill)
                        {
                            fill_geom = build_border_geometry(factory, n, bw * 0.5F, bw * 0.5F,
                                                              std::max(0.0F, w - bw), std::max(0.0F, h - bw), 0.5F);
                        }
                        rt->FillGeometry(fill_geom ? fill_geom.get() : border_geom.get(), bg_brush.get());
                    }
                    else if ((n.kind() == core::control_kind::button || is_image_button ||
                              n.kind() == core::control_kind::radio_button || is_frame) &&
                             bw > 0.0F)
                    {
                        const FLOAT fr_x = std::max(0.0F, rad_x - bw * 0.5F);
                        const FLOAT fr_y = std::max(0.0F, rad_y - bw * 0.5F);
                        const D2D1_RECT_F fill_box{bw, bw, std::max(bw, w - bw), std::max(bw, h - bw)};
                        rt->FillRoundedRectangle(D2D1_ROUNDED_RECT{fill_box, fr_x, fr_y}, bg_brush.get());
                    }
                    else if (n.kind() == core::control_kind::entry || n.kind() == core::control_kind::editor ||
                             n.kind() == core::control_kind::search_bar)
                    {
                        const FLOAT fr =
                            n.is_prop_set(core::prop_id::corner_radius) ? std::max(0.0F, rad_x - 0.5F) : 3.5F;
                        const D2D1_RECT_F fill_box{1.0F, 1.0F, std::max(1.0F, w - 1.0F), std::max(1.0F, h - 1.0F)};
                        rt->FillRoundedRectangle(D2D1_ROUNDED_RECT{fill_box, fr, fr}, bg_brush.get());
                    }
                    else
                    {
                        if (is_win_layout_container(n.kind()) && !is_border && !is_frame && rad_x <= 0.0F &&
                            std::abs(rot) <= 0.001 && std::abs(sc - 1.0) <= 0.001)
                        {
                            const FLOAT rx0 = std::round(x) - x;
                            const FLOAT ry0 = std::round(y) - y;
                            const FLOAT rx1 = std::round(x + w) - x;
                            const FLOAT ry1 = std::round(y + h) - y;
                            rt->FillRectangle(D2D1_RECT_F{rx0, ry0, std::max(rx0, rx1), std::max(ry0, ry1)},
                                              bg_brush.get());
                        }
                        else
                        {
                            if (rad_x <= 0.0F)
                            {
                                rt->FillRectangle(local_box, bg_brush.get());
                            }
                            else
                            {
                                rt->FillRoundedRectangle(D2D1_ROUNDED_RECT{local_box, rad_x, rad_y}, bg_brush.get());
                            }
                        }
                    }
                }

                if (bw > 0.0F && !is_border && !defer_dark_default_btn_crt && !rot_btn_chrome_drawn)
                {
                    com_ptr<ID2D1Brush> b_brush;
                    if (n.is_prop_set(core::prop_id::stroke))
                    {
                        b_brush = create_d2d_brush(rt, n.get<gfx::paint>(core::prop_id::stroke), w, h);
                    }
                    else if (n.is_prop_set(core::prop_id::border_color))
                    {
                        if (auto sb = create_solid_brush(rt, n.get<gfx::color>(core::prop_id::border_color)))
                        {
                            sb->QueryInterface(__uuidof(ID2D1Brush), b_brush.put_void());
                        }
                    }
                    else if (default_button_chrome || is_button_default_border)
                    {
                        if (is_disabled_default_btn)
                        {
                            const gfx::color dis_stroke = dark_theme ? gfx::color::from_rgba_u8(255, 255, 255, 18)
                                                                     : gfx::color::from_rgba_u8(0, 0, 0, 15);
                            if (auto sb = create_solid_brush(rt, dis_stroke))
                            {
                                sb->QueryInterface(__uuidof(ID2D1Brush), b_brush.put_void());
                            }
                        }
                        else
                        {
                            b_brush = create_elevation_border_brush(rt, h, dark_theme);
                        }
                    }
                    if (b_brush)
                    {
                        const D2D1_ROUNDED_RECT border_rr{
                            D2D1_RECT_F{bw * 0.5F, bw * 0.5F, std::max(bw * 0.5F, w - bw * 0.5F),
                                        std::max(bw * 0.5F, h - bw * 0.5F)},
                            rad_x, rad_y};
                        if (rad_x <= 0.0F && rad_y <= 0.0F)
                        {
                            rt->DrawRectangle(border_rr.rect, b_brush.get(), bw);
                        }
                        else
                        {
                            rt->DrawRoundedRectangle(border_rr, b_brush.get(), bw);
                        }
                    }
                }
                if (btn_corner_clip_pushed)
                {
                    rt->PopLayer();
                }
                if (bw > 0.0F && is_border && border_geom && !border_drawn_via_crt)
                {
                    com_ptr<ID2D1Brush> b_brush;
                    if (n.is_prop_set(core::prop_id::stroke))
                    {
                        b_brush = create_d2d_brush(rt, n.get<gfx::paint>(core::prop_id::stroke), w, h);
                    }
                    else if (n.is_prop_set(core::prop_id::border_color))
                    {
                        if (auto sb = create_solid_brush(rt, n.get<gfx::color>(core::prop_id::border_color)))
                        {
                            sb->QueryInterface(__uuidof(ID2D1Brush), b_brush.put_void());
                        }
                    }
                    if (b_brush)
                    {
                        const auto& ss_ref = n.get<core::geometry_ref>(core::prop_id::stroke_shape);
                        const bool border_outer_inset =
                            w > 1.0F && h > 1.0F &&
                            (!ss_ref.ptr || ss_ref.ptr->kind == core::geometry_kind::rectangle ||
                             ss_ref.ptr->kind == core::geometry_kind::round_rectangle ||
                             ss_ref.ptr->kind == core::geometry_kind::ellipse);
                        if (border_outer_inset)
                        {
                            if (auto stroke_geom =
                                    build_border_geometry(factory, n, bw * 0.5F, bw * 0.5F,
                                                          std::max(0.0F, w - bw), std::max(0.0F, h - bw), 0.5F))
                            {
                                auto ss = create_stroke_style(factory, n, bw);
                                rt->DrawGeometry(stroke_geom.get(), b_brush.get(), bw, ss.get());
                            }
                        }
                        else
                        {
                            auto ss = create_stroke_style(factory, n, bw);
                            rt->DrawGeometry(border_geom.get(), b_brush.get(), bw, ss.get());
                        }
                    }
                }
                if (self_bg_opacity_pushed)
                {
                    rt->PopLayer();
                }
                rt->SetTransform(&cur_xf);
            }

            if (is_border && border_geom && SUCCEEDED(rt->CreateLayer(border_clip_layer.put())) && border_clip_layer)
            {
                D2D1_MATRIX_3X2_F cur_xf{};
                rt->GetTransform(&cur_xf);
                D2D1_MATRIX_3X2_F tr = cur_xf;
                tr.dx = x * cur_xf.m11 + y * cur_xf.m21 + cur_xf.dx;
                tr.dy = x * cur_xf.m12 + y * cur_xf.m22 + cur_xf.dy;
                rt->SetTransform(&tr);
                const bool has_explicit_border_stroke =
                    n.is_prop_set(core::prop_id::stroke) ||
                    (n.is_prop_set(core::prop_id::border_color) &&
                     n.get<gfx::color>(core::prop_id::border_color).a > 0.0F);
                const double clip_bw_d = has_explicit_border_stroke ? resolve_border_thickness(n, false) : 0.0;
                const FLOAT clip_bw =
                    (std::isfinite(clip_bw_d) && clip_bw_d > 0.0) ? static_cast<FLOAT>(clip_bw_d) : 0.0F;
                const auto& ss_ref = n.get<core::geometry_ref>(core::prop_id::stroke_shape);
                const bool border_outer_inset =
                    clip_bw > 0.0F && w > 1.0F && h > 1.0F &&
                    (!ss_ref.ptr || ss_ref.ptr->kind == core::geometry_kind::rectangle ||
                     ss_ref.ptr->kind == core::geometry_kind::round_rectangle ||
                     ss_ref.ptr->kind == core::geometry_kind::ellipse);
                const bool is_rr_inner_rect =
                    ss_ref.ptr && ss_ref.ptr->kind == core::geometry_kind::round_rectangle &&
                    static_cast<FLOAT>(std::max({ss_ref.ptr->corner_radius.top_left,
                                                 ss_ref.ptr->corner_radius.top_right,
                                                 ss_ref.ptr->corner_radius.bottom_right,
                                                 ss_ref.ptr->corner_radius.bottom_left})) <= clip_bw * 0.5F + 0.01F;
                const bool is_rect_border =
                    !ss_ref.ptr || ss_ref.ptr->kind == core::geometry_kind::rectangle || is_rr_inner_rect;
                const FLOAT clip_inset = (border_outer_inset ? 0.5F : 0.0F) + clip_bw;
                com_ptr<ID2D1Geometry> inner_clip_geom;
                if (is_rect_border && clip_bw > 0.0F && w > clip_bw * 2.0F + 1.0F && h > clip_bw * 2.0F + 1.0F)
                {
                    com_ptr<ID2D1RectangleGeometry> rg;
                    if (SUCCEEDED(factory->CreateRectangleGeometry(
                            D2D1_RECT_F{clip_bw, clip_bw, w - clip_bw - 1.0F, h - clip_bw - 1.0F}, rg.put())) &&
                        rg)
                    {
                        rg->QueryInterface(__uuidof(ID2D1Geometry), inner_clip_geom.put_void());
                    }
                }
                else if (clip_bw > 0.0F)
                {
                    const bool is_rr_clip = (ss_ref.ptr && ss_ref.ptr->kind == core::geometry_kind::round_rectangle);
                    const FLOAT eff_clip_inset = clip_inset;
                    if (w > eff_clip_inset * 2.0F && h > eff_clip_inset * 2.0F)
                    {
                        if (is_rr_clip)
                        {
                            const FLOAT ps_w = w - 2.0F * clip_bw;
                            const FLOAT ps_h = h - 2.0F * clip_bw;
                            const FLOAT half_cbw = clip_bw * 0.5F;
                            const FLOAT path_w = ps_w - half_cbw;
                            const FLOAT path_h = ps_h - half_cbw;
                            const FLOAT vb_w = ps_w - 1.0F;
                            const FLOAT vb_h = ps_h - 1.0F;
                            const auto& ocr = ss_ref.ptr->corner_radius;
                            if (path_w > 0.0F && path_h > 0.0F && vb_w > 0.0F && vb_h > 0.0F)
                            {
                                const FLOAT rr_min_x = half_cbw * 0.5F;
                                const FLOAT rr_min_y = half_cbw * 0.5F;
                                const FLOAT rr_max_x = rr_min_x + path_w;
                                const FLOAT rr_max_y = rr_min_y + path_h;
                                const FLOAT rr_max_r = std::min(path_w, path_h) * 0.5F;
                                FLOAT rr_tl = std::clamp(static_cast<FLOAT>(ocr.top_left) - half_cbw, 0.0F, rr_max_r);
                                FLOAT rr_tr = std::clamp(static_cast<FLOAT>(ocr.top_right) - half_cbw, 0.0F, rr_max_r);
                                FLOAT rr_br =
                                    std::clamp(static_cast<FLOAT>(ocr.bottom_right) - half_cbw, 0.0F, rr_max_r);
                                FLOAT rr_bl =
                                    std::clamp(static_cast<FLOAT>(ocr.bottom_left) - half_cbw, 0.0F, rr_max_r);
                                FLOAT scale_r = 1.0F;
                                auto clamp_edge = [&](FLOAT sum, FLOAT edge) noexcept {
                                    if (sum > edge && sum > 0.0001F)
                                    {
                                        scale_r = std::min(scale_r, edge / sum);
                                    }
                                };
                                clamp_edge(rr_tl + rr_tr, path_w);
                                clamp_edge(rr_bl + rr_br, path_w);
                                clamp_edge(rr_tl + rr_bl, path_h);
                                clamp_edge(rr_tr + rr_br, path_h);
                                rr_tl *= scale_r;
                                rr_tr *= scale_r;
                                rr_br *= scale_r;
                                rr_bl *= scale_r;
                                constexpr FLOAT k_ratio = 0.551784777779014F;
                                const FLOAT tl_off = rr_tl - rr_tl * k_ratio;
                                const FLOAT tr_off = rr_tr - rr_tr * k_ratio;
                                const FLOAT br_off = rr_br - rr_br * k_ratio;
                                const FLOAT bl_off = rr_bl - rr_bl * k_ratio;
                                const D2D1_POINT_2F rr_segs[4][4]{
                                    {
                                        {rr_min_x, rr_min_y + rr_tl},
                                        {rr_min_x, rr_min_y + tl_off},
                                        {rr_min_x + tl_off, rr_min_y},
                                        {rr_min_x + rr_tl, rr_min_y},
                                    },
                                    {
                                        {rr_max_x - rr_tr, rr_min_y},
                                        {rr_max_x - tr_off, rr_min_y},
                                        {rr_max_x, rr_min_y + tr_off},
                                        {rr_max_x, rr_min_y + rr_tr},
                                    },
                                    {
                                        {rr_max_x, rr_max_y - rr_br},
                                        {rr_max_x, rr_max_y - br_off},
                                        {rr_max_x - br_off, rr_max_y},
                                        {rr_max_x - rr_br, rr_max_y},
                                    },
                                    {
                                        {rr_min_x + rr_bl, rr_max_y},
                                        {rr_min_x + bl_off, rr_max_y},
                                        {rr_min_x, rr_max_y - bl_off},
                                        {rr_min_x, rr_max_y - rr_bl},
                                    },
                                };
                                FLOAT pb_l = rr_segs[0][0].x;
                                FLOAT pb_t = rr_segs[0][0].y;
                                FLOAT pb_r = pb_l;
                                FLOAT pb_b = pb_t;
                                auto expand_bounds = [&](FLOAT bx, FLOAT by) noexcept {
                                    if (bx < pb_l)
                                    {
                                        pb_l = bx;
                                    }
                                    if (by < pb_t)
                                    {
                                        pb_t = by;
                                    }
                                    if (bx > pb_r)
                                    {
                                        pb_r = bx;
                                    }
                                    if (by > pb_b)
                                    {
                                        pb_b = by;
                                    }
                                };
                                auto decasteljau = [](const D2D1_POINT_2F (&pts)[4], FLOAT u_t) noexcept {
                                    const FLOAT u_s = 1.0F - u_t;
                                    FLOAT vx0 = u_s * pts[0].x + u_t * pts[1].x;
                                    FLOAT vy0 = u_s * pts[0].y + u_t * pts[1].y;
                                    FLOAT vx1 = u_s * pts[1].x + u_t * pts[2].x;
                                    FLOAT vy1 = u_s * pts[1].y + u_t * pts[2].y;
                                    const FLOAT vx2 = u_s * pts[2].x + u_t * pts[3].x;
                                    const FLOAT vy2 = u_s * pts[2].y + u_t * pts[3].y;
                                    vx0 = u_s * vx0 + u_t * vx1;
                                    vy0 = u_s * vy0 + u_t * vy1;
                                    vx1 = u_s * vx1 + u_t * vx2;
                                    vy1 = u_s * vy1 + u_t * vy2;
                                    return D2D1_POINT_2F{u_s * vx0 + u_t * vx1, u_s * vy0 + u_t * vy1};
                                };
                                for (int si = 0; si < 4; ++si)
                                {
                                    const auto& seg = rr_segs[si];
                                    expand_bounds(seg[0].x, seg[0].y);
                                    double r_curve = 0.0;
                                    for (int ci = 1; ci <= 2; ++ci)
                                    {
                                        const FLOAT dx_c = (seg[ci - 1].x + seg[ci + 1].x) * 0.5F - seg[ci].x;
                                        const FLOAT dy_c = (seg[ci - 1].y + seg[ci + 1].y) * 0.5F - seg[ci].y;
                                        const double len_c =
                                            std::sqrt(static_cast<double>(dx_c * dx_c + dy_c * dy_c));
                                        if (len_c > r_curve)
                                        {
                                            r_curve = len_c;
                                        }
                                    }
                                    if (r_curve <= 0.5)
                                    {
                                        expand_bounds(seg[3].x, seg[3].y);
                                    }
                                    else
                                    {
                                        int num_pts = static_cast<int>(std::sqrt(r_curve)) + 3;
                                        if (num_pts > 1000)
                                        {
                                            num_pts = 1000;
                                        }
                                        const FLOAT step_d = 1.0F / static_cast<FLOAT>(num_pts);
                                        D2D1_POINT_2F vecs[4]{seg[0], {}, {}, {}};
                                        for (int vi = 1; vi <= 3; ++vi)
                                        {
                                            vecs[vi] = decasteljau(seg, static_cast<FLOAT>(vi) * step_d);
                                            expand_bounds(vecs[vi].x, vecs[vi].y);
                                        }
                                        for (int vi = 1; vi <= 3; ++vi)
                                        {
                                            for (int vk = 0; vk <= (3 - vi); ++vk)
                                            {
                                                vecs[vk].x = vecs[vk + 1].x - vecs[vk].x;
                                                vecs[vk].y = vecs[vk + 1].y - vecs[vk].y;
                                            }
                                        }
                                        for (int vi = 4; vi <= num_pts; ++vi)
                                        {
                                            for (int vk = 1; vk <= 3; ++vk)
                                            {
                                                vecs[vk].x += vecs[vk - 1].x;
                                                vecs[vk].y += vecs[vk - 1].y;
                                            }
                                            expand_bounds(vecs[3].x, vecs[3].y);
                                        }
                                    }
                                }
                                const FLOAT pb_w = pb_r - pb_l;
                                const FLOAT pb_h = pb_b - pb_t;
                                if (pb_w > 0.0F && pb_h > 0.0F)
                                {
                                    const FLOAT ws = vb_w / pb_w;
                                    const FLOAT hs = vb_h / pb_h;
                                    const FLOAT tx_local =
                                        static_cast<FLOAT>(0.5 - static_cast<double>(ws * pb_l));
                                    const FLOAT ty_local =
                                        static_cast<FLOAT>(0.5 - static_cast<double>(hs * pb_t));
                                    auto xf_pt = [&](const D2D1_POINT_2F& pt) noexcept {
                                        return D2D1_POINT_2F{(pt.x * ws + tx_local) + clip_bw,
                                                             (pt.y * hs + ty_local) + clip_bw};
                                    };
                                    com_ptr<ID2D1PathGeometry> rr_pg;
                                    com_ptr<ID2D1GeometrySink> rr_sink;
                                    if (SUCCEEDED(factory->CreatePathGeometry(rr_pg.put())) && rr_pg &&
                                        SUCCEEDED(rr_pg->Open(rr_sink.put())) && rr_sink)
                                    {
                                        rr_sink->SetFillMode(D2D1_FILL_MODE_WINDING);
                                        rr_sink->BeginFigure(xf_pt(rr_segs[0][0]), D2D1_FIGURE_BEGIN_FILLED);
                                        if (rr_tl > 0.0F)
                                        {
                                            rr_sink->AddBezier(D2D1_BEZIER_SEGMENT{
                                                xf_pt(rr_segs[0][1]), xf_pt(rr_segs[0][2]), xf_pt(rr_segs[0][3])});
                                        }
                                        rr_sink->AddLine(xf_pt(rr_segs[1][0]));
                                        if (rr_tr > 0.0F)
                                        {
                                            rr_sink->AddBezier(D2D1_BEZIER_SEGMENT{
                                                xf_pt(rr_segs[1][1]), xf_pt(rr_segs[1][2]), xf_pt(rr_segs[1][3])});
                                        }
                                        rr_sink->AddLine(xf_pt(rr_segs[2][0]));
                                        if (rr_br > 0.0F)
                                        {
                                            rr_sink->AddBezier(D2D1_BEZIER_SEGMENT{
                                                xf_pt(rr_segs[2][1]), xf_pt(rr_segs[2][2]), xf_pt(rr_segs[2][3])});
                                        }
                                        rr_sink->AddLine(xf_pt(rr_segs[3][0]));
                                        if (rr_bl > 0.0F)
                                        {
                                            rr_sink->AddBezier(D2D1_BEZIER_SEGMENT{
                                                xf_pt(rr_segs[3][1]), xf_pt(rr_segs[3][2]), xf_pt(rr_segs[3][3])});
                                        }
                                        rr_sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                                        if (SUCCEEDED(rr_sink->Close()))
                                        {
                                            rr_pg->QueryInterface(__uuidof(ID2D1Geometry), inner_clip_geom.put_void());
                                        }
                                    }
                                }
                            }
                            else
                            {
                                const double half_cbw_d = static_cast<double>(half_cbw);
                                const gfx::corner_radius icr{
                                    std::max(0.0, ocr.top_left - half_cbw_d),
                                    std::max(0.0, ocr.top_right - half_cbw_d),
                                    std::max(0.0, ocr.bottom_left - half_cbw_d),
                                    std::max(0.0, ocr.bottom_right - half_cbw_d),
                                };
                                inner_clip_geom = build_geometry_from_ref(factory, core::geometry_ref{}, icr, 0.0F,
                                                                          0.0F, w, h, eff_clip_inset);
                            }
                        }
                        else
                        {
                            inner_clip_geom = build_border_geometry(factory, n, 0.0F, 0.0F, w, h, eff_clip_inset);
                            const bool is_ellipse_img_border =
                                inner_clip_geom && ss_ref.ptr &&
                                ss_ref.ptr->kind == core::geometry_kind::ellipse &&
                                n.children().size() == 1U && n.children()[0] != nullptr &&
                                n.children()[0]->kind() == core::control_kind::image;
                            if (is_ellipse_img_border)
                            {
                                com_ptr<ID2D1PathGeometry> ell_pg;
                                com_ptr<ID2D1GeometrySink> ell_sink;
                                if (SUCCEEDED(factory->CreatePathGeometry(ell_pg.put())) && ell_pg &&
                                    SUCCEEDED(ell_pg->Open(ell_sink.put())) && ell_sink &&
                                    SUCCEEDED(inner_clip_geom->Simplify(D2D1_GEOMETRY_SIMPLIFICATION_OPTION_LINES,
                                                                        nullptr, D2D1_DEFAULT_FLATTENING_TOLERANCE,
                                                                        ell_sink.get())) &&
                                    SUCCEEDED(ell_sink->Close()))
                                {
                                    com_ptr<ID2D1Geometry> simplified;
                                    if (SUCCEEDED(ell_pg->QueryInterface(__uuidof(ID2D1Geometry),
                                                                         simplified.put_void())) &&
                                        simplified)
                                    {
                                        inner_clip_geom = std::move(simplified);
                                    }
                                }
                            }
                        }
                    }
                }
                const auto& clip_ss = n.get<core::geometry_ref>(core::prop_id::stroke_shape);
                const bool is_poly_img_border =
                    clip_ss.ptr && clip_ss.ptr->kind == core::geometry_kind::polygon &&
                    n.children().size() == 1U && n.children()[0] != nullptr &&
                    n.children()[0]->kind() == core::control_kind::image;
                D2D1_LAYER_PARAMETERS blp{};
                blp.contentBounds = D2D1_RECT_F{0.0F, 0.0F, w, h};
                blp.geometricMask = inner_clip_geom ? inner_clip_geom.get() : border_geom.get();
                blp.maskAntialiasMode = D2D1_ANTIALIAS_MODE_ALIASED;
                blp.maskTransform = D2D1_MATRIX_3X2_F{1.0F, 0.0F, 0.0F, 1.0F,
                                                      is_poly_img_border ? 0.0078125F : 0.0F, 0.0F};
                blp.opacity = 1.0F;
                blp.opacityBrush = nullptr;
                blp.layerOptions = D2D1_LAYER_OPTIONS_NONE;
                rt->PushLayer(&blp, border_clip_layer.get());
                border_clip_pushed = true;
                rt->SetTransform(&cur_xf);
            }

            const gfx::thickness pad = n.padding();
            const D2D1_RECT_F padded_rect{
                x + static_cast<FLOAT>(pad.left),
                y + static_cast<FLOAT>(pad.top),
                std::max(x + static_cast<FLOAT>(pad.left) + 1.0F, x + w - static_cast<FLOAT>(pad.right)),
                std::max(y + static_cast<FLOAT>(pad.top) + 1.0F, y + h - static_cast<FLOAT>(pad.bottom)),
            };

            if (n.kind() == core::control_kind::label)
            {
                const core::text_alignment v_align =
                    n.is_prop_set(core::prop_id::vertical_text_alignment)
                        ? n.get<core::text_alignment>(core::prop_id::vertical_text_alignment)
                        : core::text_alignment::start;
                D2D1_RECT_F lbl_rect = padded_rect;
                const bool is_empty_view_lbl =
                    (n.get<core::collection_child_role>(core::prop_id::child_role) ==
                     core::collection_child_role::empty_view);
                if (!is_empty_view_lbl && n.horizontal_options().alignment == core::layout_alignment::center &&
                    std::abs(rot) <= 0.001 && std::abs(sc - 1.0) <= 0.001)
                {
                    const FLOAT snapped_l = std::round(lbl_rect.left);
                    const FLOAT dx_snap = snapped_l - lbl_rect.left;
                    lbl_rect.left = snapped_l;
                    lbl_rect.right = std::max(lbl_rect.left + 1.0F, lbl_rect.right + dx_snap);
                }
                if (!is_empty_view_lbl && n.vertical_options().alignment == core::layout_alignment::center &&
                    std::abs(rot) <= 0.001 && std::abs(sc - 1.0) <= 0.001)
                {
                    const FLOAT snapped_t = std::round(lbl_rect.top);
                    const FLOAT dy_snap = snapped_t - lbl_rect.top;
                    lbl_rect.top = snapped_t;
                    lbl_rect.bottom = std::max(lbl_rect.top + 1.0F, lbl_rect.bottom + dy_snap);
                }
                bool drew_rot_lbl = false;
                if (std::isfinite(rot) && std::abs(rot) > 0.001 && std::abs(sc - 1.0) <= 0.001 && !n.text().empty())
                {
                    constexpr FLOAT k_rot_pad = 4.0F;
                    const FLOAT ox = std::floor(lbl_rect.left) - k_rot_pad;
                    const FLOAT oy = std::floor(lbl_rect.top) - k_rot_pad;
                    const FLOAT bmp_w = std::ceil(lbl_rect.right) - ox + k_rot_pad;
                    const FLOAT bmp_h = std::ceil(lbl_rect.bottom) - oy + k_rot_pad;
                    if (bmp_w >= 2.0F && bmp_h >= 2.0F && bmp_w <= 2048.0F && bmp_h <= 2048.0F)
                    {
                        const FLOAT rot_sub_x =
                            has_rot_lbl_ttr_dy ? (rot_lbl_ttr_dx - std::floor(rot_lbl_ttr_dx)) : 0.0F;
                        const bool plain_rot_lbl =
                            n.get<core::formatted_text_spans>(core::prop_id::formatted_text).empty();
                        if (plain_rot_lbl)
                        {
                            com_ptr<ID2D1DeviceContext> rot_dc;
                            com_ptr<ID2D1Device> rot_dev;
                            com_ptr<ID2D1DeviceContext> a8_dc;
                            com_ptr<ID2D1Bitmap1> a8_bmp;
                            D2D1_BITMAP_PROPERTIES1 a8_bp{};
                            a8_bp.pixelFormat =
                                D2D1_PIXEL_FORMAT{DXGI_FORMAT_A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED};
                            a8_bp.dpiX = 96.0F;
                            a8_bp.dpiY = 96.0F;
                            a8_bp.bitmapOptions = D2D1_BITMAP_OPTIONS_TARGET;
                            const D2D1_SIZE_U a8_sz{static_cast<UINT32>(bmp_w), static_cast<UINT32>(bmp_h)};
                            if (SUCCEEDED(rt->QueryInterface(__uuidof(ID2D1DeviceContext), rot_dc.put_void())) &&
                                rot_dc && (rot_dc->GetDevice(rot_dev.put()), rot_dev.get() != nullptr) &&
                                SUCCEEDED(rot_dev->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, a8_dc.put())) &&
                                a8_dc && SUCCEEDED(a8_dc->CreateBitmap(a8_sz, nullptr, 0U, &a8_bp, a8_bmp.put())) &&
                                a8_bmp)
                            {
                                a8_dc->SetTarget(a8_bmp.get());
                                a8_dc->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
                                a8_dc->BeginDraw();
                                a8_dc->Clear(D2D1_COLOR_F{0.0F, 0.0F, 0.0F, 0.0F});
                                a8_dc->SetTransform(D2D1::Matrix3x2F::Translation(-ox, -oy));
                                D2D1_RECT_F ink_rect{};
                                FLOAT dy_unsnap = 0.0F;
                                FLOAT baseline_local_y = 0.0F;
                                draw_dwrite_text(
                                    a8_dc.get(), dw, n, n.text(), lbl_rect, fg_default,
                                    n.get<core::text_alignment>(core::prop_id::horizontal_text_alignment), v_align,
                                    ui_scale, false, false, false, is_empty_view_lbl, &ink_rect, &dy_unsnap,
                                    &baseline_local_y, rot_sub_x);
                                const HRESULT a8_hr = a8_dc->EndDraw();
                                a8_dc->SetTarget(nullptr);
                                if (SUCCEEDED(a8_hr))
                                {
                                    const gfx::color rot_fg_col =
                                        (n.is_prop_set(core::prop_id::text_color) &&
                                         n.get<gfx::color>(core::prop_id::text_color).a > 0.0F)
                                            ? n.get<gfx::color>(core::prop_id::text_color)
                                            : fg_default;
                                    if (auto rot_fg_br = create_solid_brush(rt, rot_fg_col))
                                    {
                                        const FLOAT src_l = std::clamp(std::floor(ink_rect.left - ox), 0.0F, bmp_w);
                                        const FLOAT src_t =
                                            std::clamp(std::floor(ink_rect.top - dy_unsnap - oy), 0.0F, bmp_h);
                                        const FLOAT src_r =
                                            std::clamp(std::ceil(ink_rect.right - ox), src_l, bmp_w);
                                        const FLOAT src_b =
                                            std::clamp(std::floor(ink_rect.bottom - dy_unsnap - oy), src_t, bmp_h);
                                        const D2D1_ANTIALIAS_MODE prev_aa = rt->GetAntialiasMode();
                                        rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
                                        if (ink_rect.right > ink_rect.left && ink_rect.bottom > ink_rect.top &&
                                            src_r > src_l && src_b > src_t)
                                        {
                                            const FLOAT snap_dy =
                                                (has_rot_lbl_ttr_dy && baseline_local_y > 0.0F)
                                                    ? (std::round(rot_lbl_ttr_dy + baseline_local_y) -
                                                       (rot_lbl_ttr_dy + baseline_local_y))
                                                    : 0.0F;
                                            const FLOAT eff_dy = dy_unsnap + snap_dy + rot_lbl_co_y;
                                            const D2D1_RECT_F src_rect{src_l, src_t, src_r, src_b};
                                            const D2D1_RECT_F dst_rect{ox + src_l - rot_sub_x, oy + src_t + eff_dy,
                                                                       ox + src_r - rot_sub_x, oy + src_b + eff_dy};
                                            rt->FillOpacityMask(a8_bmp.get(), rot_fg_br.get(),
                                                                D2D1_OPACITY_MASK_CONTENT_GRAPHICS, &dst_rect,
                                                                &src_rect);
                                        }
                                        else
                                        {
                                            const D2D1_RECT_F full_src{0.0F, 0.0F, bmp_w, bmp_h};
                                            const D2D1_RECT_F full_dst{ox, oy, ox + bmp_w, oy + bmp_h};
                                            rt->FillOpacityMask(a8_bmp.get(), rot_fg_br.get(),
                                                                D2D1_OPACITY_MASK_CONTENT_GRAPHICS, &full_dst,
                                                                &full_src);
                                        }
                                        rt->SetAntialiasMode(prev_aa);
                                        drew_rot_lbl = true;
                                    }
                                }
                            }
                        }
                        if (!drew_rot_lbl)
                        {
                            com_ptr<ID2D1BitmapRenderTarget> rot_crt;
                            if (SUCCEEDED(rt->CreateCompatibleRenderTarget(D2D1_SIZE_F{bmp_w, bmp_h}, rot_crt.put())) &&
                                rot_crt)
                            {
                                rot_crt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
                                rot_crt->BeginDraw();
                                rot_crt->Clear(D2D1_COLOR_F{0.0F, 0.0F, 0.0F, 0.0F});
                                rot_crt->SetTransform(D2D1::Matrix3x2F::Translation(-ox, -oy));
                                D2D1_RECT_F ink_rect{};
                                FLOAT dy_unsnap = 0.0F;
                                FLOAT baseline_local_y = 0.0F;
                                draw_dwrite_text(
                                    rot_crt.get(), dw, n, n.text(), lbl_rect, fg_default,
                                    n.get<core::text_alignment>(core::prop_id::horizontal_text_alignment), v_align,
                                    ui_scale, false, false, false, is_empty_view_lbl, &ink_rect, &dy_unsnap,
                                    &baseline_local_y, rot_sub_x);
                                com_ptr<ID2D1Bitmap> rot_bmp;
                                if (SUCCEEDED(rot_crt->EndDraw()) && SUCCEEDED(rot_crt->GetBitmap(rot_bmp.put())) &&
                                    rot_bmp)
                                {
                                    const FLOAT src_l = std::clamp(std::floor(ink_rect.left - ox), 0.0F, bmp_w);
                                    const FLOAT src_t =
                                        std::clamp(std::floor(ink_rect.top - dy_unsnap - oy), 0.0F, bmp_h);
                                    const FLOAT src_r =
                                        std::clamp(std::ceil(ink_rect.right - ox), src_l, bmp_w);
                                    const FLOAT src_b =
                                        std::clamp(std::floor(ink_rect.bottom - dy_unsnap - oy), src_t, bmp_h);
                                    if (ink_rect.right > ink_rect.left && ink_rect.bottom > ink_rect.top &&
                                        src_r > src_l && src_b > src_t)
                                    {
                                        const FLOAT snap_dy =
                                            (has_rot_lbl_ttr_dy && baseline_local_y > 0.0F)
                                                ? (std::round(rot_lbl_ttr_dy + baseline_local_y) -
                                                   (rot_lbl_ttr_dy + baseline_local_y))
                                                : 0.0F;
                                        const FLOAT eff_dy = dy_unsnap + snap_dy + rot_lbl_co_y;
                                        const D2D1_RECT_F src_rect{src_l, src_t, src_r, src_b};
                                        const D2D1_RECT_F dst_rect{ox + src_l - rot_sub_x, oy + src_t + eff_dy,
                                                                   ox + src_r - rot_sub_x, oy + src_b + eff_dy};
                                        const D2D1_ANTIALIAS_MODE prev_aa = rt->GetAntialiasMode();
                                        rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
                                        com_ptr<ID2D1DeviceContext> rot_dc;
                                        if (SUCCEEDED(rt->QueryInterface(__uuidof(ID2D1DeviceContext),
                                                                         rot_dc.put_void())) &&
                                            rot_dc)
                                        {
                                            const D2D1_POINT_2F target_pt{ox + src_l - rot_sub_x, oy + src_t + eff_dy};
                                            rot_dc->DrawImage(rot_bmp.get(), &target_pt, &src_rect,
                                                              D2D1_INTERPOLATION_MODE_ANISOTROPIC,
                                                              D2D1_COMPOSITE_MODE_SOURCE_OVER);
                                        }
                                        else
                                        {
                                            rt->DrawBitmap(rot_bmp.get(), dst_rect, 1.0F,
                                                           D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, &src_rect);
                                        }
                                        rt->SetAntialiasMode(prev_aa);
                                    }
                                    else
                                    {
                                        rt->DrawBitmap(rot_bmp.get(), D2D1_RECT_F{ox, oy, ox + bmp_w, oy + bmp_h}, 1.0F,
                                                       D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                                    }
                                    drew_rot_lbl = true;
                                }
                            }
                        }
                    }
                }
                if (!drew_rot_lbl)
                {
                    draw_dwrite_text(rt, dw, n, n.text(), lbl_rect, fg_default,
                                     n.get<core::text_alignment>(core::prop_id::horizontal_text_alignment), v_align,
                                     ui_scale, false, false, false, is_empty_view_lbl);
                }
            }
            else if (n.kind() == core::control_kind::table_section)
            {
                const std::string& ts_title = n.get<std::string>(core::prop_id::title);
                if (!ts_title.empty() && dw != nullptr)
                {
                    const std::wstring wt = to_wide_checked(ts_title);
                    com_ptr<IDWriteTextFormat> tf = create_winui_text_format(
                        dw, {}, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
                        static_cast<FLOAT>(20.0 * ui_scale));
                    if (tf)
                    {
                        (void)tf->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
                        (void)tf->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
                        const FLOAT ts_w = std::max(1.0F, w - 24.0F);
                        com_ptr<IDWriteTextLayout> tl;
                        if (SUCCEEDED(dw->CreateTextLayout(wt.c_str(), static_cast<UINT32>(wt.size()), tf.get(), ts_w,
                                                           26.0F, tl.put())) &&
                            tl)
                        {
                            if (auto tb = create_solid_brush(rt, fg_default))
                            {
                                DWRITE_OVERHANG_METRICS om{};
                                (void)tl->GetOverhangMetrics(&om);
                                rt->DrawTextLayout(D2D1_POINT_2F{x + 12.0F + om.left, y + 28.0F}, tl.get(), tb.get(),
                                                   D2D1_DRAW_TEXT_OPTIONS_CLIP);
                            }
                        }
                    }
                }
            }
            else if (n.kind() == core::control_kind::text_cell)
            {
                draw_dwrite_text(rt, dw, n, n.text(), D2D1_RECT_F{x, y + 2.0F, x + w, y + 21.0F}, fg_default,
                                 core::text_alignment::start, core::text_alignment::start, ui_scale, false, true);
                const std::string& det = n.get<std::string>(core::prop_id::detail);
                if (!det.empty())
                {
                    draw_dwrite_text(rt, dw, n, det, D2D1_RECT_F{x, y + 21.0F, x + w, y + 40.0F}, fg_default,
                                     core::text_alignment::start, core::text_alignment::start, ui_scale, true);
                }
            }
            else if (n.kind() == core::control_kind::button)
            {
                com_ptr<ID2D1BitmapRenderTarget> btn_crt;
                bool btn_crt_open = false;
                const FLOAT btn_bmp_w = std::ceil(w);
                const FLOAT btn_bmp_h = std::ceil(h);
                if (defer_dark_default_btn_crt &&
                    SUCCEEDED(rt->CreateCompatibleRenderTarget(D2D1_SIZE_F{btn_bmp_w, btn_bmp_h}, btn_crt.put())) &&
                    btn_crt)
                {
                    btn_crt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
                    btn_crt->BeginDraw();
                    btn_crt->Clear(D2D1_COLOR_F{0.0F, 0.0F, 0.0F, 0.0F});
                    const D2D1_RECT_F btn_local_box{0.0F, 0.0F, w, h};
                    com_ptr<ID2D1Layer> bc_layer;
                    bool bc_pushed = false;
                    if ((default_btn_radius || (rad_x > 0.0F && rad_y > 0.0F)) && w >= 2.0F && h >= 2.0F)
                    {
                        auto clip_mask_geom = simplify_rounded_rect_dwmcore(
                            factory, D2D1_ROUNDED_RECT{btn_local_box, rad_x, rad_y}, 0.5F);
                        if (clip_mask_geom && SUCCEEDED(btn_crt->CreateLayer(bc_layer.put())) && bc_layer)
                        {
                            D2D1_LAYER_PARAMETERS bclp{};
                            bclp.contentBounds = btn_local_box;
                            bclp.geometricMask = clip_mask_geom.get();
                            bclp.maskAntialiasMode = D2D1_ANTIALIAS_MODE_ALIASED;
                            bclp.maskTransform = D2D1_MATRIX_3X2_F{1.0F, 0.0F, 0.0F, 1.0F, -0.03125F, -0.03125F};
                            bclp.opacity = 1.0F;
                            bclp.opacityBrush = nullptr;
                            bclp.layerOptions = D2D1_LAYER_OPTIONS_NONE;
                            btn_crt->PushLayer(&bclp, bc_layer.get());
                            bc_pushed = true;
                        }
                    }
                    const gfx::color btn_fill = is_disabled_default_btn
                                                    ? gfx::color::from_rgba_u8(255, 255, 255, 11)
                                                    : gfx::color::from_rgba_u8(255, 255, 255, 15);
                    if (auto fbg = create_solid_brush(btn_crt.get(), btn_fill))
                    {
                        const FLOAT fr_x = std::max(0.0F, rad_x - 0.5F);
                        const FLOAT fr_y = std::max(0.0F, rad_y - 0.5F);
                        const D2D1_RECT_F fill_box{1.0F, 1.0F, std::max(1.0F, w - 1.0F), std::max(1.0F, h - 1.0F)};
                        btn_crt->FillRoundedRectangle(D2D1_ROUNDED_RECT{fill_box, fr_x, fr_y}, fbg.get());
                    }
                    com_ptr<ID2D1Brush> b_brush;
                    if (is_disabled_default_btn)
                    {
                        if (auto sb = create_solid_brush(btn_crt.get(), gfx::color::from_rgba_u8(255, 255, 255, 18)))
                        {
                            sb->QueryInterface(__uuidof(ID2D1Brush), b_brush.put_void());
                        }
                    }
                    else
                    {
                        b_brush = create_elevation_border_brush(btn_crt.get(), h, true);
                    }
                    if (b_brush)
                    {
                        const D2D1_ROUNDED_RECT border_rr{
                            D2D1_RECT_F{0.5F, 0.5F, std::max(0.5F, w - 0.5F), std::max(0.5F, h - 0.5F)}, rad_x, rad_y};
                        btn_crt->DrawRoundedRectangle(border_rr, b_brush.get(), 1.0F);
                    }
                    if (bc_pushed)
                    {
                        btn_crt->PopLayer();
                    }
                    btn_crt->SetTransform(D2D1::Matrix3x2F::Translation(-x, -y));
                    btn_crt_open = true;
                }
                ID2D1RenderTarget* btn_rt = btn_crt_open ? btn_crt.get() : rt;
                const bool custom_bpad = n.is_prop_set(core::prop_id::padding);
                const bool is_rot_btn = std::isfinite(rot) && std::abs(rot) > 0.001;
                const gfx::thickness bpad =
                    custom_bpad ? pad : (is_rot_btn ? gfx::thickness{12.0, 5.5, 12.0, 5.5}
                                                    : gfx::thickness{12.0, 5.0, 12.0, 6.0});
                const FLOAT btn_y_nudge =
                    custom_bpad ? (1.0F / static_cast<FLOAT>((std::isfinite(sc) && sc > 1.0) ? sc : 1.0)) : 0.0F;
                const D2D1_RECT_F btn_rect{
                    x + static_cast<FLOAT>(bpad.left),
                    y + static_cast<FLOAT>(bpad.top) - btn_y_nudge,
                    std::max(x + static_cast<FLOAT>(bpad.left) + 1.0F, x + w - static_cast<FLOAT>(bpad.right)),
                    std::max(y + static_cast<FLOAT>(bpad.top), y + h - static_cast<FLOAT>(bpad.bottom) - btn_y_nudge),
                };
                const auto& bsa = n.get<core::image_source_spec>(core::prop_id::image_source_prop);
                const auto& bsb = n.get<core::image_source_spec>(core::prop_id::source);
                bool unused_font = false;
                const gfx::size icon_sz = (!bsa.source.empty() || !bsa.font_glyph.empty() ||
                                           !bsb.source.empty() || !bsb.font_glyph.empty())
                                              ? probe_image_source_size(n.context(), bsa, bsb, unused_font)
                                              : gfx::size{};
                if (icon_sz.width > 0.0 && icon_sz.height > 0.0)
                {
                    const FLOAT btn_w = std::max(1.0F, btn_rect.right - btn_rect.left);
                    const FLOAT btn_h = std::max(1.0F, btn_rect.bottom - btn_rect.top);
                    const FLOAT raw_iw = static_cast<FLOAT>(icon_sz.width);
                    const FLOAT raw_ih = static_cast<FLOAT>(icon_sz.height);
                    const FLOAT iscale = (raw_ih > btn_h) ? (btn_h / raw_ih) : 1.0F;
                    const FLOAT draw_iw = raw_iw * iscale;
                    const FLOAT draw_ih = raw_ih * iscale;
                    FLOAT text_w = 0.0F;
                    if (!n.text().empty() && dw != nullptr)
                    {
                        const std::wstring wtxt = to_wide_checked(n.text());
                        const double raw_fs =
                            n.is_prop_set(core::prop_id::font_size) ? n.get<double>(core::prop_id::font_size) : 14.0;
                        const FLOAT fs =
                            static_cast<FLOAT>((std::isfinite(raw_fs) && raw_fs > 0.0 ? raw_fs : 14.0) * ui_scale);
                        const auto btn_attrs_bits = static_cast<std::uint8_t>(
                            n.is_prop_set(core::prop_id::font_attributes)
                                ? n.get<core::font_attributes>(core::prop_id::font_attributes)
                                : core::font_attributes::none);
                        const DWRITE_FONT_WEIGHT btn_weight =
                            (btn_attrs_bits & static_cast<std::uint8_t>(core::font_attributes::bold)) != 0U
                                ? DWRITE_FONT_WEIGHT_BOLD
                                : DWRITE_FONT_WEIGHT_NORMAL;
                        const DWRITE_FONT_STYLE btn_style =
                            (btn_attrs_bits & static_cast<std::uint8_t>(core::font_attributes::italic)) != 0U
                                ? DWRITE_FONT_STYLE_ITALIC
                                : DWRITE_FONT_STYLE_NORMAL;
                        const std::wstring btn_family =
                            n.is_prop_set(core::prop_id::font_family) &&
                                    !n.get<std::string>(core::prop_id::font_family).empty()
                                ? to_wide_checked(n.get<std::string>(core::prop_id::font_family))
                                : std::wstring{};
                        com_ptr<IDWriteTextFormat> tf =
                            create_winui_text_format(dw, btn_family, btn_weight, btn_style, fs);
                        com_ptr<IDWriteTextLayout> tl;
                        if (tf &&
                            SUCCEEDED(dw->CreateTextLayout(wtxt.c_str(), static_cast<UINT32>(wtxt.size()), tf.get(),
                                                           btn_w, btn_h, tl.put())) &&
                            tl)
                        {
                            DWRITE_TEXT_METRICS tm{};
                            if (SUCCEEDED(tl->GetMetrics(&tm)))
                            {
                                text_w = tm.widthIncludingTrailingWhitespace;
                            }
                        }
                    }
                    const FLOAT gap = n.text().empty() ? 0.0F : 10.0F;
                    const FLOAT total_w = draw_iw + gap + text_w;
                    const FLOAT start_x = std::round(btn_rect.left + std::max(0.0F, (btn_w - total_w) * 0.5F));
                    const FLOAT icon_y = btn_rect.top + (btn_h - draw_ih) * 0.5F;
                    draw_image_source_d2d(
                        btn_rt, factory, dw, wic, n.context(), bsa, bsb, core::image_aspect::aspect_fit,
                        D2D1_RECT_F{start_x, icon_y, start_x + draw_iw, icon_y + draw_ih}, box_rect, rad_x);
                    const gfx::color btn_fg =
                        is_disabled_default_btn
                            ? (dark_theme ? gfx::color::from_rgba_u8(255, 255, 255, 93)
                                          : gfx::color::from_rgba_u8(0, 0, 0, 92))
                            : fg_default;
                    if (!n.text().empty())
                    {
                        const D2D1_RECT_F txt_rect{
                            std::min(btn_rect.right - 1.0F, start_x + draw_iw + gap),
                            btn_rect.top + btn_y_nudge,
                            btn_rect.right,
                            btn_rect.bottom + (custom_bpad ? btn_y_nudge : 1.0F),
                        };
                        draw_dwrite_text(btn_rt, dw, n, n.text(), txt_rect, btn_fg, core::text_alignment::start,
                                         core::text_alignment::center, ui_scale);
                    }
                }
                else
                {
                    const gfx::color btn_fg =
                        is_disabled_default_btn
                            ? (dark_theme ? gfx::color::from_rgba_u8(255, 255, 255, 93)
                                          : gfx::color::from_rgba_u8(0, 0, 0, 92))
                            : fg_default;
                    bool drew_rot_btn = false;
                    if (std::isfinite(rot) && std::abs(rot) > 0.001 && std::abs(sc - 1.0) <= 0.001 && !n.text().empty())
                    {
                        constexpr FLOAT k_rot_pad = 4.0F;
                        const FLOAT ox = std::floor(btn_rect.left) - k_rot_pad;
                        const FLOAT oy = std::floor(btn_rect.top) - k_rot_pad;
                        const FLOAT bmp_w = std::ceil(btn_rect.right) - ox + k_rot_pad;
                        const FLOAT bmp_h = std::ceil(btn_rect.bottom) - oy + k_rot_pad;
                        if (bmp_w >= 2.0F && bmp_h >= 2.0F && bmp_w <= 2048.0F && bmp_h <= 2048.0F)
                        {
                            com_ptr<ID2D1BitmapRenderTarget> rot_crt;
                            if (SUCCEEDED(rt->CreateCompatibleRenderTarget(D2D1_SIZE_F{bmp_w, bmp_h}, rot_crt.put())) &&
                                rot_crt)
                            {
                                rot_crt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
                                rot_crt->BeginDraw();
                                rot_crt->Clear(D2D1_COLOR_F{0.0F, 0.0F, 0.0F, 0.0F});
                                rot_crt->SetTransform(D2D1::Matrix3x2F::Translation(-ox, -oy));
                                D2D1_RECT_F ink_rect{};
                                FLOAT dy_unsnap = 0.0F;
                                const FLOAT rot_rad =
                                    static_cast<FLOAT>(rot * (3.14159265358979323846 / 180.0));
                                const FLOAT r_cs = std::cos(rot_rad);
                                const FLOAT r_sn = std::sin(rot_rad);
                                const FLOAT r_cx = x + w * 0.5F;
                                const FLOAT r_cy = y + h * 0.5F;
                                const FLOAT loc_tx = (btn_rect.left - r_cx) * r_cs - (btn_rect.top - r_cy) * r_sn + r_cx;
                                const FLOAT loc_ty = (btn_rect.left - r_cx) * r_sn + (btn_rect.top - r_cy) * r_cs + r_cy;
                                const FLOAT ttr_tx = loc_tx * old_xf.m11 + loc_ty * old_xf.m21 + old_xf.dx;
                                const FLOAT rot_btn_screen_sub_x = std::floor(ttr_tx) - ttr_tx;
                                const FLOAT rot_btn_sub_x = rot_btn_screen_sub_x * r_cs;
                                const FLOAT eff_dy = rot_btn_screen_sub_x * r_sn;
                                draw_dwrite_text(rot_crt.get(), dw, n, n.text(), btn_rect, btn_fg,
                                                 core::text_alignment::center, core::text_alignment::center, ui_scale,
                                                 false, false, false, true, &ink_rect, &dy_unsnap, nullptr,
                                                 rot_btn_sub_x);
                                com_ptr<ID2D1Bitmap> rot_bmp;
                                if (SUCCEEDED(rot_crt->EndDraw()) && SUCCEEDED(rot_crt->GetBitmap(rot_bmp.put())) &&
                                    rot_bmp)
                                {
                                    const FLOAT src_l =
                                        std::clamp(std::floor(ink_rect.left - ox) + rot_btn_sub_x, 0.0F, bmp_w);
                                    const FLOAT src_t =
                                        std::clamp(std::floor(ink_rect.top - dy_unsnap - oy), 0.0F, bmp_h);
                                    const FLOAT src_r = std::clamp(std::ceil(ink_rect.right - ox), src_l, bmp_w);
                                    const FLOAT src_b =
                                        std::clamp(std::floor(ink_rect.bottom - dy_unsnap - oy), src_t, bmp_h);
                                    if (ink_rect.right > ink_rect.left && ink_rect.bottom > ink_rect.top &&
                                        src_r > src_l && src_b > src_t)
                                    {
                                        const D2D1_RECT_F src_rect{src_l, src_t, src_r, src_b};
                                        const D2D1_RECT_F dst_rect{ox + src_l - rot_btn_sub_x, oy + src_t + eff_dy,
                                                                   ox + src_r - rot_btn_sub_x, oy + src_b + eff_dy};
                                        const D2D1_ANTIALIAS_MODE prev_aa = rt->GetAntialiasMode();
                                        rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
                                        com_ptr<ID2D1DeviceContext> rot_dc;
                                        if (SUCCEEDED(rt->QueryInterface(__uuidof(ID2D1DeviceContext),
                                                                         rot_dc.put_void())) &&
                                            rot_dc)
                                        {
                                            const D2D1_POINT_2F target_pt{ox + src_l - rot_btn_sub_x,
                                                                          oy + src_t + eff_dy};
                                            rot_dc->DrawImage(rot_bmp.get(), &target_pt, &src_rect,
                                                              D2D1_INTERPOLATION_MODE_ANISOTROPIC,
                                                              D2D1_COMPOSITE_MODE_SOURCE_OVER);
                                        }
                                        else
                                        {
                                            rt->DrawBitmap(rot_bmp.get(), dst_rect, 1.0F,
                                                           D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, &src_rect);
                                        }
                                        rt->SetAntialiasMode(prev_aa);
                                    }
                                    else
                                    {
                                        rt->DrawBitmap(rot_bmp.get(), D2D1_RECT_F{ox, oy, ox + bmp_w, oy + bmp_h},
                                                       1.0F, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                                    }
                                    drew_rot_btn = true;
                                }
                            }
                        }
                    }
                    if (!drew_rot_btn)
                    {
                        draw_dwrite_text(btn_rt, dw, n, n.text(), btn_rect, btn_fg, core::text_alignment::center,
                                         core::text_alignment::center, ui_scale, false, false, false, true);
                    }
                }
                if (btn_crt_open)
                {
                    com_ptr<ID2D1Bitmap> btn_bmp;
                    if (SUCCEEDED(btn_crt->EndDraw()) && SUCCEEDED(btn_crt->GetBitmap(btn_bmp.put())) && btn_bmp)
                    {
                        rt->DrawBitmap(btn_bmp.get(), D2D1_RECT_F{x, y, x + btn_bmp_w, y + btn_bmp_h}, 1.0F,
                                       D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
                    }
                }
            }
            else if (n.kind() == core::control_kind::entry || n.kind() == core::control_kind::entry_cell ||
                     n.kind() == core::control_kind::search_bar || n.kind() == core::control_kind::editor)
            {
                FLOAT fy = y;
                FLOAT fh = h;
                if (n.kind() == core::control_kind::entry_cell)
                {
                    const std::string& clbl = n.get<std::string>(core::prop_id::cell_label);
                    if (!clbl.empty())
                    {
                        draw_dwrite_text(rt, dw, n, clbl, D2D1_RECT_F{x, y, x + w, y + 20.0F},
                                         fg_default,
                                         core::text_alignment::start, core::text_alignment::start, ui_scale, true,
                                         true);
                        fy = y + 27.0F;
                        fh = std::max(32.0F, h - 27.0F);
                    }
                }
                const bool field_untransformed = std::abs(rot) <= 0.001 && std::abs(sc - 1.0) <= 0.001;
                const bool use_field_crt =
                    dark_theme && no_opaque_anc_bg && field_untransformed && n.kind() != core::control_kind::entry_cell &&
                    !n.is_prop_set(core::prop_id::background_color) && !n.is_prop_set(core::prop_id::background);
                com_ptr<ID2D1BitmapRenderTarget> field_crt;
                bool field_crt_open = false;
                const FLOAT field_ox = std::floor(x);
                const FLOAT field_oy = std::floor(fy);
                const FLOAT field_bmp_w = std::ceil(x + w) - field_ox;
                const FLOAT field_bmp_h = std::ceil(fy + fh) - field_oy;
                if (use_field_crt && field_bmp_w >= 2.0F && field_bmp_h >= 2.0F && field_bmp_w <= 2048.0F &&
                    field_bmp_h <= 2048.0F &&
                    SUCCEEDED(rt->CreateCompatibleRenderTarget(D2D1_SIZE_F{field_bmp_w, field_bmp_h},
                                                               field_crt.put())) &&
                    field_crt)
                {
                    field_crt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
                    field_crt->BeginDraw();
                    field_crt->Clear(D2D1_COLOR_F{0.0F, 0.0F, 0.0F, 0.0F});
                    field_crt->SetTransform(D2D1::Matrix3x2F::Translation(-field_ox, -field_oy));
                    field_crt_open = true;
                }
                ID2D1RenderTarget* draw_rt = field_crt_open ? field_crt.get() : rt;
                if (!n.is_prop_set(core::prop_id::background_color) && !n.is_prop_set(core::prop_id::background))
                {
                    const gfx::color eff_field_bg =
                        field_crt_open ? gfx::color::from_rgba_u8(255, 255, 255, 15) : field_bg;
                    if (auto fbg = create_solid_brush(draw_rt, eff_field_bg))
                    {
                        const D2D1_RECT_F bg_rect{x + 1.0F, fy + 1.0F, std::max(x + 1.0F, x + w - 1.0F),
                                                  std::max(fy + 1.0F, fy + fh - 1.0F)};
                        if (n.kind() == core::control_kind::entry_cell)
                        {
                            draw_rt->FillRectangle(bg_rect, fbg.get());
                        }
                        else
                        {
                            draw_rt->FillRoundedRectangle(D2D1_ROUNDED_RECT{bg_rect, 3.5F, 3.5F}, fbg.get());
                        }
                    }
                }
                if (auto border =
                        create_text_field_border_brush(draw_rt, fy, fh, field_border, field_bottom, dark_theme))
                {
                    const D2D1_RECT_F bd_rect{x + 0.5F, fy + 0.5F, std::max(x + 1.0F, x + w - 0.5F),
                                              std::max(fy + 1.0F, fy + fh - 0.5F)};
                    if (n.kind() == core::control_kind::entry_cell)
                    {
                        draw_rt->DrawRectangle(bd_rect, border.get(), 1.0F);
                    }
                    else
                    {
                        draw_rt->DrawRoundedRectangle(D2D1_ROUNDED_RECT{bd_rect, 4.0F, 4.0F}, border.get(), 1.0F);
                    }
                }
                const FLOAT icon_pad = (n.kind() == core::control_kind::search_bar) ? 34.0F : 0.0F;
                if (n.kind() == core::control_kind::search_bar && w > 28.0F)
                {
                    const gfx::color ic_col = dark_theme ? gfx::color::from_rgba_u8(255, 255, 255, 255)
                                                         : gfx::color::from_rgba_u8(0, 0, 0, 228);
                    const D2D1_RECT_F icon_rect{x + w - 26.5F, fy, x + w - 11.5F, fy + fh};
                    if (!draw_fluent_icon_glyph(draw_rt, dw, L'\uE721', icon_rect, static_cast<FLOAT>(12.0 * ui_scale),
                                                ic_col))
                    {
                        if (auto ic = create_solid_brush(draw_rt, ic_col))
                        {
                            const FLOAT cx = x + w - 20.0F;
                            const FLOAT cy = fy + fh * 0.5F - 1.0F;
                            draw_rt->DrawEllipse(D2D1_ELLIPSE{D2D1_POINT_2F{cx, cy}, 4.5F, 4.5F}, ic.get(), 1.0F);
                            draw_rt->DrawLine(D2D1_POINT_2F{cx + 3.2F, cy + 3.2F},
                                              D2D1_POINT_2F{cx + 6.5F, cy + 6.5F}, ic.get(), 1.0F);
                        }
                    }
                }
                const std::string& ph = n.get<std::string>(core::prop_id::placeholder);
                const bool show_ph = n.text().empty() && !ph.empty();
                std::string shown;
                if (show_ph)
                {
                    shown = ph;
                }
                else if (n.get<bool>(core::prop_id::is_password))
                {
                    shown.reserve(n.text().size() * 3U);
                    for (std::size_t pi = 0U; pi < n.text().size(); ++pi)
                    {
                        shown.append("\xE2\x97\x8F");
                    }
                }
                else
                {
                    shown = n.text();
                }
                const gfx::color ph_col =
                    (n.is_prop_set(core::prop_id::placeholder_color) &&
                     n.get<gfx::color>(core::prop_id::placeholder_color).a > 0.0F)
                        ? n.get<gfx::color>(core::prop_id::placeholder_color)
                        : (dark_theme ? gfx::color::from_rgba_u8(255, 255, 255, 197)
                                      : gfx::color::from_rgba_u8(0, 0, 0, 158));
                const core::text_alignment field_va =
                    n.is_prop_set(core::prop_id::vertical_text_alignment)
                        ? n.get<core::text_alignment>(core::prop_id::vertical_text_alignment)
                        : ((n.kind() == core::control_kind::editor && fh > 48.0F) ? core::text_alignment::start
                                                                                  : core::text_alignment::center);
                const bool is_entry_or_sb = (n.kind() == core::control_kind::entry ||
                                             n.kind() == core::control_kind::entry_cell ||
                                             n.kind() == core::control_kind::search_bar);
                const FLOAT top_pad =
                    (n.kind() == core::control_kind::editor && field_va == core::text_alignment::start)
                        ? 6.0F
                        : ((n.kind() == core::control_kind::editor || is_entry_or_sb) ? 3.0F : 4.0F);
                const FLOAT bot_pad =
                    (n.kind() == core::control_kind::editor && field_va == core::text_alignment::end)
                        ? 7.5F
                        : ((n.kind() == core::control_kind::editor || is_entry_or_sb) ? 5.0F : 4.0F);
                const core::text_alignment field_ha =
                    n.is_prop_set(core::prop_id::horizontal_text_alignment)
                        ? n.get<core::text_alignment>(core::prop_id::horizontal_text_alignment)
                        : core::text_alignment::start;
                const FLOAT field_rpad =
                    (n.kind() == core::control_kind::entry && field_ha == core::text_alignment::end) ? 7.0F : 11.0F;
                const gfx::color field_fg = show_ph ? ph_col : fg_default;
                draw_dwrite_text(draw_rt, dw, n, shown,
                                 D2D1_RECT_F{x + 11.0F, fy + top_pad,
                                             std::max(x + 12.0F, x + w - field_rpad - icon_pad),
                                             std::max(fy + top_pad + 1.0F, fy + fh - bot_pad)},
                                 field_fg, field_ha, field_va, ui_scale, show_ph, false,
                                 !show_ph && (n.kind() == core::control_kind::editor || is_entry_or_sb));
                if (field_crt_open)
                {
                    com_ptr<ID2D1Bitmap> field_bmp;
                    if (SUCCEEDED(field_crt->EndDraw()) && SUCCEEDED(field_crt->GetBitmap(field_bmp.put())) && field_bmp)
                    {
                        rt->DrawBitmap(field_bmp.get(),
                                       D2D1_RECT_F{field_ox, field_oy, field_ox + field_bmp_w, field_oy + field_bmp_h},
                                       1.0F, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
                    }
                }
            }
            else if (n.kind() == core::control_kind::check_box || n.kind() == core::control_kind::radio_button)
            {
                const bool checked = n.get<bool>(core::prop_id::is_checked);
                const gfx::color box_col =
                    n.is_prop_set(core::prop_id::color)
                        ? n.get<gfx::color>(core::prop_id::color)
                        : (checked ? fluent_accent
                                   : (!eff_enabled
                                          ? (dark_theme ? gfx::color::from_rgba_u8(255, 255, 255, 40)
                                                        : gfx::color::from_rgba_u8(0, 0, 0, 55))
                                          : (dark_theme ? gfx::color::from_rgba_u8(255, 255, 255, 139)
                                                        : gfx::color::from_rgba_u8(0, 0, 0, 114))));
                const bool is_rb = (n.kind() == core::control_kind::radio_button);
                const FLOAT rb_inset = is_rb ? static_cast<FLOAT>(resolve_border_thickness(n, false)) : 0.0F;
                const FLOAT box = is_rb
                                      ? std::min(20.0F, std::max(4.0F, std::min(w - 2.0F * rb_inset, h - 2.0F * rb_inset)))
                                      : std::min(20.0F, std::min(w, h));
                const FLOAT bx = x + (is_rb ? rb_inset : std::min(6.0F, std::max(0.0F, (w - box) * 0.5F)));
                const FLOAT by = y + (h - box) * 0.5F;
                if (auto accent = create_solid_brush(rt, box_col))
                {
                    if (n.kind() == core::control_kind::check_box)
                    {
                        const D2D1_RECT_F cb_box{bx, by, bx + box, by + box};
                        com_ptr<ID2D1RoundedRectangleGeometry> cb_clip_rr;
                        com_ptr<ID2D1Layer> cb_clip_layer;
                        bool cb_clip_pushed = false;
                        if (factory != nullptr &&
                            SUCCEEDED(factory->CreateRoundedRectangleGeometry(
                                D2D1_ROUNDED_RECT{cb_box, 4.5F, 4.5F}, cb_clip_rr.put())) &&
                            cb_clip_rr && SUCCEEDED(rt->CreateLayer(cb_clip_layer.put())) && cb_clip_layer)
                        {
                            D2D1_LAYER_PARAMETERS cblp{};
                            cblp.contentBounds = cb_box;
                            cblp.geometricMask = cb_clip_rr.get();
                            cblp.maskAntialiasMode = D2D1_ANTIALIAS_MODE_ALIASED;
                            cblp.maskTransform = D2D1_MATRIX_3X2_F{1.0F, 0.0F, 0.0F, 1.0F, 0.125F, 0.0F};
                            cblp.opacity = 1.0F;
                            cblp.opacityBrush = nullptr;
                            cblp.layerOptions = D2D1_LAYER_OPTIONS_NONE;
                            rt->PushLayer(&cblp, cb_clip_layer.get());
                            cb_clip_pushed = true;
                        }
                        const D2D1_ROUNDED_RECT cb_r{
                            D2D1_RECT_F{bx + 0.5F, by + 0.5F, bx + box - 0.5F, by + box - 0.5F}, 4.0F, 4.0F};
                        com_ptr<ID2D1Geometry> cb_stroke_geom = build_geometry_from_ref(
                            factory, core::geometry_ref{}, gfx::corner_radius{4.0, 4.0, 4.0, 4.0}, bx + 0.5F,
                            by + 0.5F, std::max(0.0F, box - 1.0F), std::max(0.0F, box - 1.0F), 0.0F);
                        if (checked)
                        {
                            rt->FillRoundedRectangle(cb_r, accent.get());
                            if (cb_stroke_geom)
                            {
                                rt->DrawGeometry(cb_stroke_geom.get(), accent.get(), 1.0F);
                            }
                            else
                            {
                                rt->DrawRoundedRectangle(cb_r, accent.get(), 1.0F);
                            }
                            const gfx::color chk_col =
                                is_disabled_colored_checked_cb
                                    ? (dark_theme ? gfx::color::from_rgba_u8(255, 255, 255, 135) : gfx::colors::white)
                                    : (dark_theme ? gfx::colors::black : gfx::colors::white);
                            if (!draw_fluent_glyph_outline(
                                    factory, rt, dw, L'\uF78C',
                                    D2D1_POINT_2F{bx + box * 0.5F, by + box * 0.5F + static_cast<FLOAT>(0.75 * ui_scale)},
                                    static_cast<FLOAT>(12.5 * ui_scale), chk_col))
                            {
                                if (auto chk = create_solid_brush(rt, chk_col))
                                {
                                    rt->DrawLine(D2D1_POINT_2F{bx + box * 0.24F, by + box * 0.52F},
                                                 D2D1_POINT_2F{bx + box * 0.44F, by + box * 0.72F}, chk.get(), 1.8F);
                                    rt->DrawLine(D2D1_POINT_2F{bx + box * 0.44F, by + box * 0.72F},
                                                 D2D1_POINT_2F{bx + box * 0.78F, by + box * 0.30F}, chk.get(), 1.8F);
                                }
                            }
                        }
                        else
                        {
                            if (eff_enabled)
                            {
                                if (auto cb_fill = create_solid_brush(
                                        rt, gfx::color::from_rgba_u8(0, 0, 0, dark_theme ? 25 : 6)))
                                {
                                    rt->FillRoundedRectangle(cb_r, cb_fill.get());
                                }
                            }
                            if (cb_stroke_geom)
                            {
                                rt->DrawGeometry(cb_stroke_geom.get(), accent.get(), 1.0F);
                            }
                            else
                            {
                                rt->DrawRoundedRectangle(cb_r, accent.get(), 1.0F);
                            }
                        }
                        if (cb_clip_pushed)
                        {
                            rt->PopLayer();
                        }
                    }
                    else
                    {
                        const D2D1_POINT_2F ctr{bx + box * 0.5F, by + box * 0.5F};
                        const FLOAT rb_r = std::max(1.0F, box * 0.5F - 0.5F);
                        constexpr FLOAT k_rb_kappa = 0.5522847498F;
                        com_ptr<ID2D1PathGeometry> rb_pg;
                        com_ptr<ID2D1GeometrySink> rb_sink;
                        const bool has_rb_pg =
                            factory != nullptr && SUCCEEDED(factory->CreatePathGeometry(rb_pg.put())) && rb_pg &&
                            SUCCEEDED(rb_pg->Open(rb_sink.put())) && rb_sink;
                        if (has_rb_pg)
                        {
                            const FLOAT off = rb_r * k_rb_kappa;
                            rb_sink->SetFillMode(D2D1_FILL_MODE_WINDING);
                            rb_sink->BeginFigure(D2D1_POINT_2F{ctr.x - rb_r, ctr.y}, D2D1_FIGURE_BEGIN_FILLED);
                            rb_sink->AddBezier(D2D1_BEZIER_SEGMENT{D2D1_POINT_2F{ctr.x - rb_r, ctr.y - off},
                                                                   D2D1_POINT_2F{ctr.x - off, ctr.y - rb_r},
                                                                   D2D1_POINT_2F{ctr.x, ctr.y - rb_r}});
                            rb_sink->AddBezier(D2D1_BEZIER_SEGMENT{D2D1_POINT_2F{ctr.x + off, ctr.y - rb_r},
                                                                   D2D1_POINT_2F{ctr.x + rb_r, ctr.y - off},
                                                                   D2D1_POINT_2F{ctr.x + rb_r, ctr.y}});
                            rb_sink->AddBezier(D2D1_BEZIER_SEGMENT{D2D1_POINT_2F{ctr.x + rb_r, ctr.y + off},
                                                                   D2D1_POINT_2F{ctr.x + off, ctr.y + rb_r},
                                                                   D2D1_POINT_2F{ctr.x, ctr.y + rb_r}});
                            rb_sink->AddBezier(D2D1_BEZIER_SEGMENT{D2D1_POINT_2F{ctr.x - off, ctr.y + rb_r},
                                                                   D2D1_POINT_2F{ctr.x - rb_r, ctr.y + off},
                                                                   D2D1_POINT_2F{ctr.x - rb_r, ctr.y}});
                            rb_sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                            (void)rb_sink->Close();
                        }
                        if (checked)
                        {
                            if (has_rb_pg)
                            {
                                rt->FillGeometry(rb_pg.get(), accent.get());
                                rt->DrawGeometry(rb_pg.get(), accent.get(), 1.0F);
                            }
                            else
                            {
                                const D2D1_ELLIPSE rb_c{ctr, rb_r, rb_r};
                                rt->FillEllipse(rb_c, accent.get());
                                rt->DrawEllipse(rb_c, accent.get(), 1.0F);
                            }
                            const FLOAT dot_r = box * 0.275F;
                            const D2D1_ELLIPSE dot_e{ctr, dot_r, dot_r};
                            if (auto dot = create_solid_brush(rt, dark_theme ? gfx::colors::black : gfx::colors::white))
                            {
                                rt->FillEllipse(dot_e, dot.get());
                            }
                            const FLOAT glyph_h = box * 0.6F;
                            if (auto glyph_stroke = create_accent_elevation_border_brush(rt, glyph_h, dark_theme))
                            {
                                glyph_stroke->SetTransform(
                                    D2D1::Matrix3x2F::Translation(ctr.x - glyph_h * 0.5F, ctr.y - glyph_h * 0.5F));
                                rt->DrawEllipse(dot_e, glyph_stroke.get(), 1.0F);
                            }
                        }
                        else
                        {
                            if (has_rb_pg)
                            {
                                if (auto fill_b = create_solid_brush(
                                        rt, gfx::color::from_rgba_u8(0, 0, 0, dark_theme ? 25 : 6)))
                                {
                                    rt->FillGeometry(rb_pg.get(), fill_b.get());
                                }
                                rt->DrawGeometry(rb_pg.get(), accent.get(), 1.0F);
                            }
                            else
                            {
                                const D2D1_ELLIPSE rb_u{ctr, rb_r, rb_r};
                                if (auto fill_b = create_solid_brush(
                                        rt, gfx::color::from_rgba_u8(0, 0, 0, dark_theme ? 25 : 6)))
                                {
                                    rt->FillEllipse(rb_u, fill_b.get());
                                }
                                rt->DrawEllipse(rb_u, accent.get(), 1.0F);
                            }
                        }
                    }
                }
                if (n.kind() == core::control_kind::radio_button && n.children().empty())
                {
                    const auto& ct = n.get<std::string>(core::prop_id::content_text);
                    const std::string& lbl = !ct.empty() ? ct : n.text();
                    draw_dwrite_text(
                        rt, dw, n, lbl,
                        D2D1_RECT_F{bx + box + 8.0F, y + rb_inset + 6.0F, std::max(bx + box + 9.0F, x + w - 4.0F),
                                    y + h},
                        fg_default, core::text_alignment::start, core::text_alignment::start, ui_scale);
                }
            }
            else if (n.kind() == core::control_kind::slider)
            {
                const double mn = n.get<double>(core::prop_id::minimum);
                const double mx = std::max(mn + 0.001, n.get<double>(core::prop_id::maximum));
                const FLOAT frac = static_cast<FLOAT>(
                    std::clamp((n.get<double>(core::prop_id::value) - mn) / (mx - mn), 0.0, 1.0));
                const FLOAT cy = std::round(y + h * 0.5F);
                const FLOAT span = std::max(1.0F, w - 18.0F);
                const FLOAT thumb_cx = std::round(x + 9.0F + span * frac);
                const gfx::color dis_col =
                    dark_theme ? gfx::color::from_rgba_u8(98, 98, 98, 255)
                               : gfx::color::from_rgba_u8(200, 200, 200, 255);
                const gfx::color max_tc =
                    n.is_prop_set(core::prop_id::maximum_track_color)
                        ? n.get<gfx::color>(core::prop_id::maximum_track_color)
                        : (!eff_enabled
                               ? (dark_theme ? gfx::color::from_rgba_u8(255, 255, 255, 63)
                                             : gfx::color::from_rgba_u8(0, 0, 0, 81))
                               : (dark_theme ? gfx::color::from_rgba_u8(255, 255, 255, 139)
                                             : gfx::color::from_rgba_u8(0, 0, 0, 114)));
                const gfx::color min_tc = n.is_prop_set(core::prop_id::minimum_track_color)
                                              ? n.get<gfx::color>(core::prop_id::minimum_track_color)
                                              : (eff_enabled ? fluent_accent : dis_col);
                const gfx::color thumb_c = n.is_prop_set(core::prop_id::thumb_color)
                                               ? n.get<gfx::color>(core::prop_id::thumb_color)
                                               : (eff_enabled ? fluent_accent : dis_col);
                if (auto track = create_solid_brush(rt, max_tc))
                {
                    rt->FillRoundedRectangle(
                        D2D1_ROUNDED_RECT{D2D1_RECT_F{x, cy - 2.0F, x + w, cy + 2.0F}, 2.0F, 2.0F},
                        track.get());
                }
                const FLOAT dec_r = thumb_cx - 9.0F;
                if (dec_r > x)
                {
                    if (auto accent = create_solid_brush(rt, min_tc))
                    {
                        rt->FillRoundedRectangle(
                            D2D1_ROUNDED_RECT{D2D1_RECT_F{x, cy - 2.0F, dec_r, cy + 2.0F}, 2.0F, 2.0F},
                            accent.get());
                    }
                }
                const bool thumb_untransformed = std::abs(rot) <= 0.001 && std::abs(sc - 1.0) <= 0.001;
                const D2D1_RECT_F thumb_outer_rect{thumb_cx - 11.0F, cy - 11.0F, thumb_cx + 11.0F, cy + 11.0F};
                const D2D1_RECT_F thumb_inner_rect{thumb_cx - 10.0F, cy - 10.0F, thumb_cx + 10.0F, cy + 10.0F};
                const D2D1_RECT_F thumb_stroke_rect{thumb_cx - 10.5F, cy - 10.5F, thumb_cx + 10.5F, cy + 10.5F};
                // WinUI 3 SliderThumb is a 22x22 Border with CornerRadius=10, BorderThickness=1:
                // outerRadius=10.5, innerRadius=9.5, Background drawn before BorderBrush.
                auto thumb_clip_geom = simplify_rounded_rect_dwmcore(
                    factory, D2D1_ROUNDED_RECT{thumb_outer_rect, 10.5F, 10.5F}, 0.5F);
                com_ptr<ID2D1Layer> thumb_clip_layer;
                bool thumb_clip_pushed = false;
                if (thumb_untransformed && thumb_clip_geom &&
                    SUCCEEDED(rt->CreateLayer(thumb_clip_layer.put())) && thumb_clip_layer)
                {
                    D2D1_LAYER_PARAMETERS tlp{};
                    tlp.contentBounds = D2D1_RECT_F{thumb_cx - 12.0F, cy - 12.0F, thumb_cx + 12.0F, cy + 12.0F};
                    tlp.geometricMask = thumb_clip_geom.get();
                    tlp.maskAntialiasMode = D2D1_ANTIALIAS_MODE_ALIASED;
                    tlp.maskTransform = D2D1_MATRIX_3X2_F{1.0F, 0.0F, 0.0F, 1.0F, -0.03125F, -0.03125F};
                    tlp.opacity = 1.0F;
                    tlp.opacityBrush = nullptr;
                    tlp.layerOptions = D2D1_LAYER_OPTIONS_NONE;
                    rt->PushLayer(&tlp, thumb_clip_layer.get());
                    thumb_clip_pushed = true;
                }
                if (auto ring = create_solid_brush(rt, dark_theme ? gfx::color::from_rgba_u8(69, 69, 69, 255)
                                                                  : gfx::colors::white))
                {
                    rt->FillRoundedRectangle(D2D1_ROUNDED_RECT{thumb_inner_rect, 9.5F, 9.5F}, ring.get());
                }
                if (auto rstroke = create_elevation_border_brush(rt, 22.0F, dark_theme))
                {
                    rstroke->SetTransform(D2D1::Matrix3x2F::Translation(thumb_cx - 11.0F, cy - 11.0F));
                    rt->DrawRoundedRectangle(D2D1_ROUNDED_RECT{thumb_stroke_rect, 10.0F, 10.0F}, rstroke.get(), 1.0F);
                }
                if (thumb_clip_pushed)
                {
                    rt->PopLayer();
                }
                // WinUI 3 SliderInnerThumb is a 12x12 Ellipse with CompositeTransform scale
                // 0.86 (Normal) or 1.167 (Disabled), rasterized through MaskCombinedRenderHelper
                // at realizationScale=(dot_sc,dot_sc) into a ceil(12*dot_sc)^2 mask and drawn
                // with linear filtering at (thumb_cx - 6*dot_sc, cy - 6*dot_sc).
                {
                    const FLOAT dot_sc = eff_enabled ? 0.86F : 1.167F;
                    const FLOAT mask_sz = std::ceil(12.0F * dot_sc);
                    const FLOAT lx = thumb_cx - 6.0F * dot_sc;
                    const FLOAT ly = cy - 6.0F * dot_sc;
                    const FLOAT ox = std::floor(lx) - 1.0F;
                    const FLOAT oy = std::floor(ly) - 1.0F;
                    const FLOAT comp_sz = mask_sz + 3.0F;
                    bool drew_dot = false;
                    com_ptr<ID2D1BitmapRenderTarget> crt;
                    com_ptr<ID2D1BitmapRenderTarget> crt_mask;
                    if (SUCCEEDED(rt->CreateCompatibleRenderTarget(D2D1_SIZE_F{mask_sz, mask_sz}, crt.put())) && crt &&
                        SUCCEEDED(rt->CreateCompatibleRenderTarget(D2D1_SIZE_F{comp_sz, comp_sz}, crt_mask.put())) &&
                        crt_mask)
                    {
                        if (auto wbr = create_solid_brush(crt.get(), gfx::colors::white))
                        {
                            crt->BeginDraw();
                            crt->Clear(D2D1_COLOR_F{0.0F, 0.0F, 0.0F, 0.0F});
                            crt->SetTransform(D2D1::Matrix3x2F::Scale(dot_sc, dot_sc));
                            crt->FillEllipse(D2D1_ELLIPSE{D2D1_POINT_2F{6.0F, 6.0F}, 6.0F, 6.0F}, wbr.get());
                            com_ptr<ID2D1Bitmap> dot_bmp;
                            if (SUCCEEDED(crt->EndDraw()) && SUCCEEDED(crt->GetBitmap(dot_bmp.put())) && dot_bmp)
                            {
                                crt_mask->BeginDraw();
                                crt_mask->Clear(D2D1_COLOR_F{0.0F, 0.0F, 0.0F, 0.0F});
                                crt_mask->DrawBitmap(
                                    dot_bmp.get(),
                                    D2D1_RECT_F{lx - ox, ly - oy, lx - ox + mask_sz, ly - oy + mask_sz}, 1.0F,
                                    D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                                com_ptr<ID2D1Bitmap> mask_bmp;
                                if (SUCCEEDED(crt_mask->EndDraw()) &&
                                    SUCCEEDED(crt_mask->GetBitmap(mask_bmp.put())) && mask_bmp)
                                {
                                    if (auto colored_br = create_solid_brush(rt, thumb_c))
                                    {
                                        const D2D1_RECT_F src_r{0.0F, 0.0F, comp_sz, comp_sz};
                                        const D2D1_RECT_F dst_r{ox, oy, ox + comp_sz, oy + comp_sz};
                                        const D2D1_ANTIALIAS_MODE prev_aa = rt->GetAntialiasMode();
                                        rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
                                        rt->FillOpacityMask(mask_bmp.get(), colored_br.get(),
                                                            D2D1_OPACITY_MASK_CONTENT_GRAPHICS, &dst_r, &src_r);
                                        rt->SetAntialiasMode(prev_aa);
                                        drew_dot = true;
                                    }
                                }
                            }
                        }
                    }
                    if (!drew_dot)
                    {
                        if (auto inner = create_solid_brush(rt, thumb_c))
                        {
                            const FLOAT fallback_r = 6.0F * dot_sc;
                            rt->FillEllipse(D2D1_ELLIPSE{D2D1_POINT_2F{thumb_cx, cy}, fallback_r, fallback_r},
                                            inner.get());
                        }
                    }
                }
            }
            else if (n.kind() == core::control_kind::switch_control || n.kind() == core::control_kind::switch_cell)
            {
                const bool active = n.is_prop_set(core::prop_id::is_on) ? n.get<bool>(core::prop_id::is_on)
                                                                        : n.get<bool>(core::prop_id::is_toggled);
                const FLOAT sc_dy = (n.kind() == core::control_kind::switch_cell) ? 2.0F : 0.0F;
                if (n.kind() == core::control_kind::switch_cell)
                {
                    draw_dwrite_text(rt, dw, n, n.text(),
                                     D2D1_RECT_F{x, y + sc_dy, std::max(x + 1.0F, x + w - 160.0F), y + h + sc_dy},
                                     dark_theme ? fg_default : gfx::colors::black, core::text_alignment::start,
                                     core::text_alignment::center, ui_scale, false, true);
                }
                const FLOAT sw_w = std::min(w, 40.0F);
                const FLOAT sw_h = std::min(h, 20.0F);
                const FLOAT sx = (n.kind() == core::control_kind::switch_control)
                                     ? x
                                     : std::max(x, x + w - 154.0F);
                const FLOAT sy = y + sc_dy + (h - sw_h) * 0.5F;
                const gfx::color on_col =
                    !eff_enabled ? (dark_theme ? gfx::color::from_rgba_u8(255, 255, 255, 40)
                                               : gfx::color::from_rgba_u8(0, 0, 0, 55))
                                 : (n.is_prop_set(core::prop_id::on_color) ? n.get<gfx::color>(core::prop_id::on_color)
                                                                           : fluent_accent);
                const D2D1_ROUNDED_RECT tr_rr{D2D1_RECT_F{sx, sy, sx + sw_w, sy + sw_h}, sw_h * 0.5F, sw_h * 0.5F};
                if (active)
                {
                    if (auto track = create_solid_brush(rt, on_col))
                    {
                        rt->FillRoundedRectangle(tr_rr, track.get());
                    }
                }
                else
                {
                    const D2D1_ROUNDED_RECT off_rr{
                        D2D1_RECT_F{sx + 0.5F, sy + 0.5F, sx + sw_w - 0.5F, sy + sw_h - 0.5F},
                        sw_h * 0.5F, (sw_h - 1.0F) * 0.5F};
                    if (eff_enabled)
                    {
                        if (auto off_fill = create_solid_brush(
                                rt, dark_theme ? gfx::color::from_rgba_u8(0, 0, 0, 25)
                                               : gfx::color::from_rgba_u8(0, 0, 0, 6)))
                        {
                            rt->FillRoundedRectangle(off_rr, off_fill.get());
                        }
                    }
                    const gfx::color off_stroke =
                        !eff_enabled ? (dark_theme ? gfx::color::from_rgba_u8(255, 255, 255, 40)
                                                   : gfx::color::from_rgba_u8(0, 0, 0, 55))
                                     : (dark_theme ? gfx::color::from_rgba_u8(255, 255, 255, 139)
                                                   : gfx::color::from_rgba_u8(0, 0, 0, 114));
                    if (auto stroke = create_solid_brush(rt, off_stroke))
                    {
                        rt->DrawRoundedRectangle(off_rr, stroke.get(), 1.0F);
                    }
                }
                const gfx::color kcol =
                    n.is_prop_set(core::prop_id::thumb_color)
                        ? n.get<gfx::color>(core::prop_id::thumb_color)
                        : (!eff_enabled
                               ? (active ? (dark_theme ? gfx::color::from_rgba_u8(255, 255, 255, 135)
                                                       : gfx::colors::white)
                                         : (dark_theme ? gfx::color::from_rgba_u8(255, 255, 255, 93)
                                                       : gfx::color::from_rgba_u8(0, 0, 0, 92)))
                               : (active ? (dark_theme ? gfx::colors::black : gfx::colors::white)
                                         : (dark_theme ? gfx::color::from_rgba_u8(255, 255, 255, 197)
                                                       : gfx::color::from_rgba_u8(0, 0, 0, 158))));
                if (auto knob = create_solid_brush(rt, kcol))
                {
                    const FLOAT kx = active ? (sx + sw_w - sw_h * 0.5F) : (sx + sw_h * 0.5F);
                    const FLOAT kr = sw_h * 0.30F;
                    rt->FillEllipse(D2D1_ELLIPSE{D2D1_POINT_2F{kx, sy + sw_h * 0.5F}, kr, kr}, knob.get());
                }
            }
            else if (n.kind() == core::control_kind::progress_bar)
            {
                const FLOAT frac = static_cast<FLOAT>(std::clamp(n.get<double>(core::prop_id::progress), 0.0, 1.0));
                const FLOAT cy = y + std::max(0.0F, (h - 3.0F) * 0.5F);
                if (auto tr = create_solid_brush(rt, dark_theme ? gfx::color::from_rgba_u8(154, 154, 154, 255)
                                                                : gfx::color::from_rgba_u8(141, 141, 141, 255)))
                {
                    rt->FillRoundedRectangle(
                        D2D1_ROUNDED_RECT{D2D1_RECT_F{x, cy + 1.0F, x + w, cy + 2.0F}, 0.5F, 0.5F}, tr.get());
                }
                const gfx::color pcol = n.is_prop_set(core::prop_id::progress_color)
                                            ? n.get<gfx::color>(core::prop_id::progress_color)
                                            : (dark_theme ? gfx::color::from_rgba_u8(76, 194, 255, 255)
                                                          : gfx::color::from_rgba_u8(0, 103, 192, 255));
                if (auto fg = create_solid_brush(rt, pcol))
                {
                    rt->FillRoundedRectangle(
                        D2D1_ROUNDED_RECT{D2D1_RECT_F{x, cy, x + std::round(w * frac), cy + 3.0F}, 1.5F, 1.5F},
                        fg.get());
                }
            }
            else if (n.kind() == core::control_kind::activity_indicator)
            {
                if (n.get<bool>(core::prop_id::is_running))
                {
                    const gfx::color acol = n.is_prop_set(core::prop_id::color)
                                                ? n.get<gfx::color>(core::prop_id::color)
                                                : fluent_accent;
                    const FLOAT min_dim = std::max(8.0F, std::min(w, h));
                    // WinUI 3 ProgressRing Lottie composition geometry (80x80 artboard, r=35, stroke=7.5).
                    const FLOAT stroke_w = std::max(1.0F, min_dim * (7.5F / 80.0F));
                    const FLOAT rx = std::max(2.0F, min_dim * (35.0F / 80.0F));
                    const FLOAT cx = x + w * 0.5F;
                    const FLOAT cy = y + h * 0.5F;
                    constexpr FLOAT k_half_sweep = 0.78539816F; // 45 deg half-sweep (90 deg arc at progress=0.25)
                    const FLOAT x0 = cx - rx * std::cos(k_half_sweep);
                    const FLOAT y0 = cy + rx * std::sin(k_half_sweep);
                    const FLOAT y1 = cy - rx * std::sin(k_half_sweep);
                    com_ptr<ID2D1PathGeometry> arc_pg;
                    com_ptr<ID2D1GeometrySink> sink;
                    if (SUCCEEDED(factory->CreatePathGeometry(arc_pg.put())) && arc_pg &&
                        SUCCEEDED(arc_pg->Open(sink.put())) && sink)
                    {
                        sink->BeginFigure(D2D1_POINT_2F{x0, y0}, D2D1_FIGURE_BEGIN_HOLLOW);
                        sink->AddArc(D2D1_ARC_SEGMENT{
                            D2D1_POINT_2F{x0, y1},
                            D2D1_SIZE_F{rx, rx},
                            0.0F,
                            D2D1_SWEEP_DIRECTION_CLOCKWISE,
                            D2D1_ARC_SIZE_SMALL});
                        sink->EndFigure(D2D1_FIGURE_END_OPEN);
                        if (SUCCEEDED(sink->Close()))
                        {
                            D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties();
                            props.startCap = D2D1_CAP_STYLE_ROUND;
                            props.endCap = D2D1_CAP_STYLE_ROUND;
                            com_ptr<ID2D1StrokeStyle> ss_round;
                            (void)factory->CreateStrokeStyle(&props, nullptr, 0U, ss_round.put());
                            if (auto ab = create_solid_brush(rt, acol))
                            {
                                const D2D1_ANTIALIAS_MODE prev_aa = rt->GetAntialiasMode();
                                rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
                                rt->DrawGeometry(arc_pg.get(), ab.get(), stroke_w, ss_round.get());
                                rt->SetAntialiasMode(prev_aa);
                            }
                        }
                    }
                }
            }
            else if (n.kind() == core::control_kind::stepper || n.kind() == core::control_kind::picker ||
                     n.kind() == core::control_kind::date_picker || n.kind() == core::control_kind::time_picker)
            {
                auto paint_field_chrome = [&](FLOAT fx, FLOAT fy, FLOAT fw, FLOAT fh, bool draw_border = true,
                                              bool allow_custom_bg = true,
                                              std::optional<gfx::color> fallback_bg = std::nullopt,
                                              bool flat_border = false, ID2D1RenderTarget* dst_rt = nullptr) {
                    ID2D1RenderTarget* tgt = (dst_rt != nullptr) ? dst_rt : rt;
                    const FLOAT fr = std::max(rad_x, 4.0F);
                    D2D1_MATRIX_3X2_F cur_xf{};
                    tgt->GetTransform(&cur_xf);
                    D2D1_MATRIX_3X2_F tr = cur_xf;
                    tr.dx = fx * cur_xf.m11 + fy * cur_xf.m21 + cur_xf.dx;
                    tr.dy = fx * cur_xf.m12 + fy * cur_xf.m22 + cur_xf.dy;
                    tgt->SetTransform(&tr);
                    com_ptr<ID2D1Layer> st_corner_clip_layer;
                    bool st_corner_clip_pushed = false;
                    if ((n.kind() == core::control_kind::stepper || n.kind() == core::control_kind::time_picker) &&
                        draw_border && fr <= 4.01F && fw >= 12.0F && fh >= 12.0F)
                    {
                        const D2D1_RECT_F st_box{0.0F, 0.0F, fw, fh};
                        com_ptr<ID2D1RoundedRectangleGeometry> st_clip_rr;
                        if (SUCCEEDED(factory->CreateRoundedRectangleGeometry(
                                D2D1_ROUNDED_RECT{st_box, 5.0F, 5.0F}, st_clip_rr.put())) &&
                            st_clip_rr && SUCCEEDED(tgt->CreateLayer(st_corner_clip_layer.put())) &&
                            st_corner_clip_layer)
                        {
                            D2D1_LAYER_PARAMETERS sclp{};
                            sclp.contentBounds = st_box;
                            sclp.geometricMask = st_clip_rr.get();
                            sclp.maskAntialiasMode = D2D1_ANTIALIAS_MODE_ALIASED;
                            sclp.maskTransform = D2D1_MATRIX_3X2_F{1.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F};
                            sclp.opacity = 1.0F;
                            sclp.opacityBrush = nullptr;
                            sclp.layerOptions = D2D1_LAYER_OPTIONS_NONE;
                            tgt->PushLayer(&sclp, st_corner_clip_layer.get());
                            st_corner_clip_pushed = true;
                        }
                    }
                    const FLOAT bi = (draw_border && (n.kind() == core::control_kind::picker ||
                                                      n.kind() == core::control_kind::time_picker ||
                                                      n.kind() == core::control_kind::date_picker ||
                                                      n.kind() == core::control_kind::stepper))
                                         ? 1.0F
                                         : 0.0F;
                    com_ptr<ID2D1Brush> f_brush;
                    if (allow_custom_bg)
                    {
                        f_brush = create_d2d_brush(tgt, n.get<gfx::paint>(core::prop_id::background),
                                                   std::max(1.0F, fw - 2.0F * bi),
                                                   std::max(1.0F, fh - 2.0F * bi),
                                                   n.kind() == core::control_kind::time_picker);
                        if (!f_brush && n.is_prop_set(core::prop_id::background_color))
                        {
                            if (auto sb = create_solid_brush(tgt, n.get<gfx::color>(core::prop_id::background_color)))
                            {
                                sb->QueryInterface(__uuidof(ID2D1Brush), f_brush.put_void());
                            }
                        }
                    }
                    if (!f_brush)
                    {
                        const gfx::color default_chrome_bg =
                            (dark_theme && (n.kind() == core::control_kind::time_picker ||
                                            n.kind() == core::control_kind::date_picker))
                                ? gfx::color::from_rgba_u8(255, 255, 255, 15)
                                : field_bg;
                        if (auto sb = create_solid_brush(tgt, fallback_bg.value_or(default_chrome_bg)))
                        {
                            sb->QueryInterface(__uuidof(ID2D1Brush), f_brush.put_void());
                        }
                    }
                    if (f_brush)
                    {
                        if (bi > 0.0F)
                        {
                            f_brush->SetTransform(D2D1::Matrix3x2F::Translation(bi, bi));
                        }
                        const FLOAT fill_r = std::max(0.0F, fr - bi * 0.5F);
                        tgt->FillRoundedRectangle(
                            D2D1_ROUNDED_RECT{D2D1_RECT_F{bi, bi, std::max(bi, fw - bi), std::max(bi, fh - bi)},
                                              fill_r, fill_r},
                            f_brush.get());
                    }
                    if (draw_border)
                    {
                        com_ptr<ID2D1Brush> br;
                        if (flat_border)
                        {
                            const gfx::color dis_stroke = dark_theme ? gfx::color::from_rgba_u8(255, 255, 255, 18)
                                                                     : gfx::color::from_rgba_u8(0, 0, 0, 15);
                            if (auto sb = create_solid_brush(tgt, dis_stroke))
                            {
                                sb->QueryInterface(__uuidof(ID2D1Brush), br.put_void());
                            }
                        }
                        else
                        {
                            br = create_elevation_border_brush(tgt, fh, dark_theme);
                        }
                        if (br)
                        {
                            tgt->DrawRoundedRectangle(
                                D2D1_ROUNDED_RECT{D2D1_RECT_F{0.5F, 0.5F, std::max(1.0F, fw - 0.5F),
                                                              std::max(1.0F, fh - 0.5F)},
                                                  fr, fr},
                                br.get(), 1.0F);
                        }
                    }
                    if (st_corner_clip_pushed)
                    {
                        tgt->PopLayer();
                    }
                    tgt->SetTransform(&cur_xf);
                };
                const bool chrome_untransformed = std::abs(rot) <= 0.001 && std::abs(sc - 1.0) <= 0.001;

                if (n.kind() == core::control_kind::stepper)
                {
                    const double st_min = n.get<double>(core::prop_id::minimum);
                    const double st_max = n.get<double>(core::prop_id::maximum);
                    const double st_val = n.get<double>(core::prop_id::value);
                    const bool minus_en = eff_enabled && (st_val > st_min + 1e-9);
                    const bool plus_en = eff_enabled && (st_val < st_max - 1e-9);
                    const FLOAT pill_w = n.is_prop_set(core::prop_id::width_request) ? w : std::min(w, 64.0F);
                    const FLOAT left_w = std::max(12.0F, pill_w * (30.0F / 64.0F));
                    const FLOAT right_w = std::max(12.0F, pill_w - left_w);
                    const FLOAT btn_h = std::min(h, 32.0F);
                    const FLOAT btn_y = y + (h - btn_h) * 0.5F;
                    const gfx::color st_en_bg =
                        dark_theme ? gfx::color::from_rgba_u8(32, 32, 32, 255) : gfx::colors::white;
                    const gfx::color st_dis_bg = dark_theme ? gfx::color::from_rgba_u8(42, 42, 42, 255)
                                                            : gfx::color::from_rgba_u8(253, 253, 253, 255);
                    const gfx::color st_dis_fg = dark_theme ? gfx::color::from_rgba_u8(255, 255, 255, 92)
                                                            : gfx::color::from_rgba_u8(0, 0, 0, 92);
                    paint_field_chrome(x, btn_y, left_w, btn_h, true, minus_en, minus_en ? st_en_bg : st_dis_bg,
                                       !minus_en);
                    paint_field_chrome(x + left_w, btn_y, right_w, btn_h, true, plus_en,
                                       plus_en ? st_en_bg : st_dis_bg, !plus_en);
                    draw_dwrite_text(rt, dw, n, "-", D2D1_RECT_F{x, btn_y - 1.0F, x + left_w, btn_y + btn_h - 1.0F},
                                     minus_en ? fg_default : st_dis_fg, core::text_alignment::center,
                                     core::text_alignment::center, ui_scale, false, false, false, true);
                    draw_dwrite_text(rt, dw, n, "+",
                                     D2D1_RECT_F{x + left_w, btn_y - 1.0F, x + left_w + right_w, btn_y + btn_h - 1.0F},
                                     plus_en ? fg_default : st_dis_fg, core::text_alignment::center,
                                     core::text_alignment::center, ui_scale, false, false, false, true);
                }
                else if (n.kind() == core::control_kind::picker)
                {
                    const std::string& p_title = n.get<std::string>(core::prop_id::title);
                    const bool has_t = !p_title.empty() && h > 40.0F;
                    const FLOAT box_y = has_t ? (y + 27.0F) : y;
                    const FLOAT box_h = std::max(20.0F, h - (has_t ? 27.0F : 0.0F));
                    if (has_t)
                    {
                        const gfx::color tcol =
                            (n.is_prop_set(core::prop_id::title_color) &&
                             n.get<gfx::color>(core::prop_id::title_color).a > 0.0F)
                                ? n.get<gfx::color>(core::prop_id::title_color)
                                : fg_default;
                        draw_dwrite_text(rt, dw, n, p_title, D2D1_RECT_F{x, y, x + w, y + 22.0F}, tcol,
                                         core::text_alignment::start, core::text_alignment::start, ui_scale, true);
                    }
                    const bool use_pk_crt =
                        dark_theme && no_opaque_anc_bg && chrome_untransformed &&
                        !n.is_prop_set(core::prop_id::background_color) && !n.is_prop_set(core::prop_id::background);
                    com_ptr<ID2D1BitmapRenderTarget> pk_crt;
                    bool pk_crt_open = false;
                    const FLOAT pk_ox = std::floor(x);
                    const FLOAT pk_oy = std::floor(box_y);
                    const FLOAT pk_bmp_w = std::ceil(x + w) - pk_ox;
                    const FLOAT pk_bmp_h = std::ceil(box_y + box_h) - pk_oy;
                    if (use_pk_crt && pk_bmp_w >= 2.0F && pk_bmp_h >= 2.0F && pk_bmp_w <= 2048.0F &&
                        pk_bmp_h <= 2048.0F &&
                        SUCCEEDED(rt->CreateCompatibleRenderTarget(D2D1_SIZE_F{pk_bmp_w, pk_bmp_h}, pk_crt.put())) &&
                        pk_crt)
                    {
                        pk_crt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
                        pk_crt->BeginDraw();
                        pk_crt->Clear(D2D1_COLOR_F{0.0F, 0.0F, 0.0F, 0.0F});
                        pk_crt->SetTransform(D2D1::Matrix3x2F::Translation(-pk_ox, -pk_oy));
                        pk_crt_open = true;
                    }
                    ID2D1RenderTarget* pk_rt = pk_crt_open ? pk_crt.get() : rt;
                    paint_field_chrome(x, box_y, w, box_h, true, true,
                                       pk_crt_open ? std::optional<gfx::color>(gfx::color::from_rgba_u8(255, 255, 255, 15))
                                                   : std::nullopt,
                                       false, pk_rt);
                    const auto& items = !n.get<core::string_list>(core::prop_id::items).empty()
                                            ? n.get<core::string_list>(core::prop_id::items)
                                            : n.get<core::string_list>(core::prop_id::items_source);
                    const auto idx = n.get<std::int32_t>(core::prop_id::selected_index);
                    if (idx >= 0 && static_cast<std::size_t>(idx) < items.size())
                    {
                        draw_dwrite_text(pk_rt, dw, n, items[static_cast<std::size_t>(idx)],
                                         D2D1_RECT_F{x + 12.0F, box_y - 1.0F, std::max(x + 13.0F, x + w - 26.0F),
                                                     box_y + box_h - 1.0F},
                                         fg_default, core::text_alignment::start, core::text_alignment::center,
                                         ui_scale);
                    }
                    const gfx::color chv_col =
                        dark_theme ? gfx::color::from_rgba_u8(255, 255, 255, 197)
                                   : gfx::color::from_rgba_u8(0, 0, 0, 158);
                    if (auto chv = create_solid_brush(pk_rt, chv_col))
                    {
                        const FLOAT ix = std::floor(x + w - 20.0F);
                        const FLOAT iy = std::floor(box_y + box_h * 0.5F);
                        const FLOAT px = std::max(1.0F, static_cast<FLOAT>(std::round(ui_scale)));
                        for (int k = 0; k < 4; ++k)
                        {
                            const FLOAT kf = static_cast<FLOAT>(k);
                            const FLOAT py = iy + (-2.0F + kf) * px;
                            const FLOAT lx = ix + (-4.0F + kf) * px;
                            const FLOAT rx = ix + (3.0F - kf) * px;
                            pk_rt->FillRectangle(D2D1_RECT_F{lx, py, lx + px, py + px}, chv.get());
                            pk_rt->FillRectangle(D2D1_RECT_F{rx, py, rx + px, py + px}, chv.get());
                        }
                    }
                    if (pk_crt_open)
                    {
                        com_ptr<ID2D1Bitmap> pk_bmp;
                        if (SUCCEEDED(pk_crt->EndDraw()) && SUCCEEDED(pk_crt->GetBitmap(pk_bmp.put())) && pk_bmp)
                        {
                            rt->DrawBitmap(pk_bmp.get(),
                                           D2D1_RECT_F{pk_ox, pk_oy, pk_ox + pk_bmp_w, pk_oy + pk_bmp_h}, 1.0F,
                                           D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
                        }
                    }
                }
                else if (n.kind() == core::control_kind::date_picker)
                {
                    const std::string lbl = format_maui_date_win(n.get<std::string>(core::prop_id::date_text),
                                                                 n.get<std::string>(core::prop_id::minimum_date),
                                                                 n.get<std::string>(core::prop_id::maximum_date),
                                                                 n.get<std::string>(core::prop_id::format));
                    FLOAT pill_w = n.is_prop_set(core::prop_id::width_request) ? w : std::min(w, 111.0F);
                    if (!n.is_prop_set(core::prop_id::width_request) && !lbl.empty())
                    {
                        const double dp_raw_fs =
                            n.is_prop_set(core::prop_id::font_size) ? n.get<double>(core::prop_id::font_size) : 14.0;
                        const FLOAT dp_fs = static_cast<FLOAT>(
                            (std::isfinite(dp_raw_fs) && dp_raw_fs > 0.0 ? dp_raw_fs : 14.0) * ui_scale);
                        const auto dp_attrs = static_cast<std::uint8_t>(
                            n.is_prop_set(core::prop_id::font_attributes)
                                ? n.get<core::font_attributes>(core::prop_id::font_attributes)
                                : core::font_attributes::none);
                        const DWRITE_FONT_WEIGHT dp_wt =
                            (dp_attrs & static_cast<std::uint8_t>(core::font_attributes::bold)) != 0U
                                ? DWRITE_FONT_WEIGHT_BOLD
                                : DWRITE_FONT_WEIGHT_NORMAL;
                        const DWRITE_FONT_STYLE dp_st =
                            (dp_attrs & static_cast<std::uint8_t>(core::font_attributes::italic)) != 0U
                                ? DWRITE_FONT_STYLE_ITALIC
                                : DWRITE_FONT_STYLE_NORMAL;
                        const std::wstring dp_fam =
                            n.is_prop_set(core::prop_id::font_family) &&
                                    !n.get<std::string>(core::prop_id::font_family).empty()
                                ? to_wide_checked(n.get<std::string>(core::prop_id::font_family))
                                : std::wstring{};
                        com_ptr<IDWriteTextFormat> dp_fmt = create_winui_text_format(dw, dp_fam, dp_wt, dp_st, dp_fs);
                        if (dp_fmt)
                        {
                            const std::wstring wlbl = to_wide_checked(lbl);
                            com_ptr<IDWriteTextLayout> dp_layout;
                            if (SUCCEEDED(dw->CreateTextLayout(wlbl.c_str(), static_cast<UINT32>(wlbl.size()),
                                                               dp_fmt.get(), 65536.0F, 65536.0F, dp_layout.put())) &&
                                dp_layout)
                            {
                                DWRITE_TEXT_METRICS dp_tm{};
                                if (SUCCEEDED(dp_layout->GetMetrics(&dp_tm)))
                                {
                                    const FLOAT measured_w = std::ceil(dp_tm.widthIncludingTrailingWhitespace) + 44.0F;
                                    pill_w = std::min(w, std::max(90.0F, measured_w));
                                }
                            }
                        }
                    }
                    const gfx::color dp_dis_bg = dark_theme ? gfx::color::from_rgba_u8(255, 255, 255, 11)
                                                            : gfx::color::from_rgba_u8(249, 249, 249, 77);
                    const gfx::color dp_dis_fg = dark_theme ? gfx::color::from_rgba_u8(255, 255, 255, 93)
                                                            : gfx::color::from_rgba_u8(0, 0, 0, 92);
                    const gfx::color dp_fg = eff_enabled ? fg_default : dp_dis_fg;
                    const bool dp_force_fg = !eff_enabled;
                    const bool use_dp_crt =
                        (dark_theme || !eff_enabled) && no_opaque_anc_bg && chrome_untransformed &&
                        !n.is_prop_set(core::prop_id::background_color) && !n.is_prop_set(core::prop_id::background);
                    com_ptr<ID2D1BitmapRenderTarget> dp_crt;
                    bool dp_crt_open = false;
                    const FLOAT dp_ox = std::floor(x);
                    const FLOAT dp_oy = std::floor(y);
                    const FLOAT dp_bmp_w = std::ceil(x + pill_w) - dp_ox;
                    const FLOAT dp_bmp_h = std::ceil(y + h) - dp_oy;
                    if (use_dp_crt && dp_bmp_w >= 2.0F && dp_bmp_h >= 2.0F && dp_bmp_w <= 2048.0F &&
                        dp_bmp_h <= 2048.0F &&
                        SUCCEEDED(rt->CreateCompatibleRenderTarget(D2D1_SIZE_F{dp_bmp_w, dp_bmp_h}, dp_crt.put())) &&
                        dp_crt)
                    {
                        dp_crt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
                        dp_crt->BeginDraw();
                        dp_crt->Clear(D2D1_COLOR_F{0.0F, 0.0F, 0.0F, 0.0F});
                        dp_crt->SetTransform(D2D1::Matrix3x2F::Translation(-dp_ox, -dp_oy));
                        dp_crt_open = true;
                    }
                    ID2D1RenderTarget* dp_rt = dp_crt_open ? dp_crt.get() : rt;
                    paint_field_chrome(x, y, pill_w, h, true, eff_enabled,
                                       eff_enabled ? std::nullopt : std::optional<gfx::color>(dp_dis_bg), !eff_enabled,
                                       dp_rt);
                    draw_dwrite_text(dp_rt, dw, n, lbl,
                                     D2D1_RECT_F{x + 12.0F, y - 1.0F, std::max(x + 13.0F, x + pill_w - 24.0F),
                                                 y + h - 1.0F},
                                     dp_fg, core::text_alignment::start, core::text_alignment::center, ui_scale,
                                     dp_force_fg);
                    if (pill_w > 34.0F)
                    {
                        const bool has_dp_tc =
                            n.is_prop_set(core::prop_id::text_color) &&
                            n.get<gfx::color>(core::prop_id::text_color).a > 0.0F;
                        const gfx::color ic_col =
                            !eff_enabled
                                ? dp_dis_fg
                                : (has_dp_tc ? n.get<gfx::color>(core::prop_id::text_color)
                                             : (dark_theme ? gfx::color::from_rgba_u8(255, 255, 255, 255)
                                                           : gfx::color::from_rgba_u8(0, 0, 0, 228)));
                        const D2D1_RECT_F glyph_rect{x + pill_w - 23.5F, y, x + pill_w - 8.5F, y + h};
                        if (!draw_fluent_icon_glyph(dp_rt, dw, L'\uE787', glyph_rect,
                                                    static_cast<FLOAT>(12.0 * ui_scale), ic_col))
                        {
                            if (auto ic = create_solid_brush(dp_rt, ic_col))
                            {
                                const FLOAT ix = x + pill_w - 22.0F;
                                const FLOAT iy = y + (h - 11.0F) * 0.5F;
                                dp_rt->DrawRoundedRectangle(
                                    D2D1_ROUNDED_RECT{D2D1_RECT_F{ix, iy, ix + 11.0F, iy + 11.0F}, 1.5F, 1.5F},
                                    ic.get(), 1.0F);
                                dp_rt->DrawLine(D2D1_POINT_2F{ix, iy + 3.5F}, D2D1_POINT_2F{ix + 11.0F, iy + 3.5F},
                                                ic.get(), 1.0F);
                            }
                        }
                    }
                    if (dp_crt_open)
                    {
                        com_ptr<ID2D1Bitmap> dp_bmp;
                        if (SUCCEEDED(dp_crt->EndDraw()) && SUCCEEDED(dp_crt->GetBitmap(dp_bmp.put())) && dp_bmp)
                        {
                            rt->DrawBitmap(dp_bmp.get(),
                                           D2D1_RECT_F{dp_ox, dp_oy, dp_ox + dp_bmp_w, dp_oy + dp_bmp_h}, 1.0F,
                                           D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
                        }
                    }
                }
                else
                {
                    const FLOAT pill_w = n.is_prop_set(core::prop_id::width_request) ? w : std::min(w, 242.0F);
                    const gfx::color tp_dis_bg = dark_theme ? gfx::color::from_rgba_u8(255, 255, 255, 11)
                                                            : gfx::color::from_rgba_u8(249, 249, 249, 77);
                    const gfx::color tp_dis_fg = dark_theme ? gfx::color::from_rgba_u8(255, 255, 255, 93)
                                                            : gfx::color::from_rgba_u8(0, 0, 0, 92);
                    const gfx::color tp_fg = eff_enabled ? fg_default : tp_dis_fg;
                    const bool tp_force_fg = !eff_enabled;
                    const bool use_tp_crt =
                        (dark_theme || !eff_enabled) && no_opaque_anc_bg && chrome_untransformed &&
                        !n.is_prop_set(core::prop_id::background_color) && !n.is_prop_set(core::prop_id::background);
                    com_ptr<ID2D1BitmapRenderTarget> tp_crt;
                    bool tp_crt_open = false;
                    const FLOAT tp_ox = std::floor(x);
                    const FLOAT tp_oy = std::floor(y);
                    const FLOAT tp_bmp_w = std::ceil(x + pill_w) - tp_ox;
                    const FLOAT tp_bmp_h = std::ceil(y + h) - tp_oy;
                    if (use_tp_crt && tp_bmp_w >= 2.0F && tp_bmp_h >= 2.0F && tp_bmp_w <= 2048.0F &&
                        tp_bmp_h <= 2048.0F &&
                        SUCCEEDED(rt->CreateCompatibleRenderTarget(D2D1_SIZE_F{tp_bmp_w, tp_bmp_h}, tp_crt.put())) &&
                        tp_crt)
                    {
                        tp_crt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
                        tp_crt->BeginDraw();
                        tp_crt->Clear(D2D1_COLOR_F{0.0F, 0.0F, 0.0F, 0.0F});
                        tp_crt->SetTransform(D2D1::Matrix3x2F::Translation(-tp_ox, -tp_oy));
                        tp_crt_open = true;
                    }
                    ID2D1RenderTarget* tp_rt = tp_crt_open ? tp_crt.get() : rt;
                    paint_field_chrome(x, y, pill_w, h, true, eff_enabled,
                                       eff_enabled ? std::nullopt : std::optional<gfx::color>(tp_dis_bg), !eff_enabled,
                                       tp_rt);
                    int hh = 0;
                    int mm = 0;
                    const std::string& tt = n.get<std::string>(core::prop_id::time_text);
                    if (!tt.empty())
                    {
                        const std::size_t c1 = tt.find(':');
                        if (c1 != std::string::npos)
                        {
                            std::int32_t vh = 0;
                            std::int32_t vm = 0;
                            const std::size_t c2 = tt.find(':', c1 + 1);
                            if (core::parse_exact_sv(std::string_view(tt).substr(0, c1), vh))
                            {
                                hh = std::clamp(static_cast<int>(vh), 0, 23);
                            }
                            const std::string_view m_sv = (c2 != std::string::npos)
                                                              ? std::string_view(tt).substr(c1 + 1, c2 - c1 - 1)
                                                              : std::string_view(tt).substr(c1 + 1);
                            if (core::parse_exact_sv(m_sv, vm))
                            {
                                mm = std::clamp(static_cast<int>(vm), 0, 59);
                            }
                        }
                    }
                    const std::string& tp_fmt = n.get<std::string>(core::prop_id::format);
                    const bool is_24h = (tp_fmt.find('H') != std::string::npos);
                    char mm_buf[8]{};
                    std::snprintf(mm_buf, sizeof(mm_buf), "%02d", mm);
                    const std::string s1(mm_buf);
                    const gfx::color tp_div_col = dark_theme ? gfx::color::from_rgba_u8(255, 255, 255, 18)
                                                             : gfx::color::from_rgba_u8(0, 0, 0, 15);
                    if (is_24h)
                    {
                        const std::string s0 = std::to_string(hh);
                        const FLOAT col_w = pill_w * 0.5F;
                        const FLOAT div_x = std::floor(x + col_w) + 0.5F;
                        draw_dwrite_text(tp_rt, dw, n, s0, D2D1_RECT_F{x + 1.0F, y - 2.0F, div_x - 0.5F, y + h - 2.0F},
                                         tp_fg, core::text_alignment::center, core::text_alignment::center, ui_scale,
                                         tp_force_fg);
                        draw_dwrite_text(tp_rt, dw, n, s1,
                                         D2D1_RECT_F{div_x + 0.5F, y - 2.0F, x + pill_w - 1.0F, y + h - 2.0F}, tp_fg,
                                         core::text_alignment::center, core::text_alignment::center, ui_scale,
                                         tp_force_fg);
                        if (auto sep = create_solid_brush(tp_rt, tp_div_col))
                        {
                            tp_rt->DrawLine(D2D1_POINT_2F{div_x, y + 1.0F}, D2D1_POINT_2F{div_x, y + h - 1.0F},
                                            sep.get(), 1.0F);
                        }
                    }
                    else
                    {
                        const int h12 = (hh % 12 == 0) ? 12 : (hh % 12);
                        const std::string s0 = std::to_string(h12);
                        const std::string s2 = (hh >= 12) ? "PM" : "AM";
                        const FLOAT col_w = pill_w / 3.0F;
                        const FLOAT div1_x = std::floor(x + col_w) + 0.5F;
                        const FLOAT div2_x = std::floor(x + col_w * 2.0F) + 0.5F;
                        draw_dwrite_text(tp_rt, dw, n, s0, D2D1_RECT_F{x + 1.0F, y - 2.0F, div1_x - 0.5F, y + h - 2.0F},
                                         tp_fg, core::text_alignment::center, core::text_alignment::center, ui_scale,
                                         tp_force_fg);
                        draw_dwrite_text(tp_rt, dw, n, s1,
                                         D2D1_RECT_F{div1_x + 0.5F, y - 2.0F, div2_x - 0.5F, y + h - 2.0F}, tp_fg,
                                         core::text_alignment::center, core::text_alignment::center, ui_scale,
                                         tp_force_fg);
                        draw_dwrite_text(tp_rt, dw, n, s2,
                                         D2D1_RECT_F{div2_x + 0.5F, y - 2.0F, x + pill_w - 1.0F, y + h - 2.0F}, tp_fg,
                                         core::text_alignment::center, core::text_alignment::center, ui_scale,
                                         tp_force_fg);
                        if (auto sep = create_solid_brush(tp_rt, tp_div_col))
                        {
                            tp_rt->DrawLine(D2D1_POINT_2F{div1_x, y + 1.0F}, D2D1_POINT_2F{div1_x, y + h - 1.0F},
                                            sep.get(), 1.0F);
                            tp_rt->DrawLine(D2D1_POINT_2F{div2_x, y + 1.0F}, D2D1_POINT_2F{div2_x, y + h - 1.0F},
                                            sep.get(), 1.0F);
                        }
                    }
                    if (tp_crt_open)
                    {
                        com_ptr<ID2D1Bitmap> tp_bmp;
                        if (SUCCEEDED(tp_crt->EndDraw()) && SUCCEEDED(tp_crt->GetBitmap(tp_bmp.put())) && tp_bmp)
                        {
                            rt->DrawBitmap(tp_bmp.get(),
                                           D2D1_RECT_F{tp_ox, tp_oy, tp_ox + tp_bmp_w, tp_oy + tp_bmp_h}, 1.0F,
                                           D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
                        }
                    }
                }
            }
            else if (n.kind() == core::control_kind::image || n.kind() == core::control_kind::image_button)
            {
                if (defer_geom_clip)
                {
                    const auto& clip_ref = n.get<core::geometry_ref>(core::prop_id::clip);
                    if (clip_ref.ptr)
                    {
                        if (auto clip_geom = build_clip_geometry(factory, clip_ref, 0.0F, 0.0F, w, h))
                        {
                            if (SUCCEEDED(rt->CreateLayer(node_clip_layer.put())) && node_clip_layer)
                            {
                                const D2D1_SIZE_F rt_sz = rt->GetSize();
                                const FLOAT cb_l = std::max(0.0F, box_rect.left);
                                const FLOAT cb_t = std::max(0.0F, box_rect.top);
                                const FLOAT cb_r = std::max(cb_l, std::min(rt_sz.width, box_rect.right));
                                const FLOAT cb_b = std::max(cb_t, std::min(rt_sz.height, box_rect.bottom));
                                D2D1_LAYER_PARAMETERS clp{};
                                clp.contentBounds = D2D1_RECT_F{cb_l, cb_t, cb_r, cb_b};
                                clp.geometricMask = clip_geom.get();
                                clp.maskAntialiasMode = D2D1_ANTIALIAS_MODE_ALIASED;
                                clp.maskTransform = D2D1::Matrix3x2F::Translation(x, y);
                                clp.opacity = 1.0F;
                                clp.opacityBrush = nullptr;
                                clp.layerOptions = D2D1_LAYER_OPTIONS_NONE;
                                rt->PushLayer(&clp, node_clip_layer.get());
                                node_geom_clip_pushed = true;
                            }
                        }
                    }
                }
                const auto& src_a = n.get<core::image_source_spec>(core::prop_id::source);
                const auto& src_b = n.get<core::image_source_spec>(core::prop_id::image_source_prop);
                const gfx::thickness ip = n.padding();
                const FLOAT ibw = (n.kind() == core::control_kind::image_button)
                                      ? static_cast<FLOAT>(std::max(0.0, resolve_border_thickness(n, true)))
                                      : 0.0F;
                const FLOAT iw = std::max(1.0F, w - static_cast<FLOAT>(ip.left + ip.right) - ibw * 2.0F);
                const FLOAT ih = std::max(1.0F, h - static_cast<FLOAT>(ip.top + ip.bottom) - ibw * 2.0F);
                const FLOAT ix = x + static_cast<FLOAT>(ip.left) + ibw;
                const FLOAT iy = y + static_cast<FLOAT>(ip.top) + ibw;
                const core::image_aspect img_asp = n.get<core::image_aspect>(core::prop_id::aspect);
                const bool is_ib = (n.kind() == core::control_kind::image_button);
                const bool clip_ib_fill = is_ib && img_asp == core::image_aspect::aspect_fill;
                const D2D1_RECT_F img_clip_box = clip_ib_fill ? D2D1_RECT_F{ix, iy, ix + iw, iy + ih} : box_rect;
                const FLOAT img_clip_r = (!is_border && is_ib && !clip_ib_fill) ? rad_x : 0.0F;
                const bool img_auto_sized =
                    !n.is_prop_set(core::prop_id::width_request) && !n.is_prop_set(core::prop_id::height_request);
                draw_image_source_d2d(rt, factory, dw, wic, n.context(), src_a, src_b, img_asp,
                                      D2D1_RECT_F{ix, iy, ix + iw, iy + ih}, img_clip_box, img_clip_r, is_ib,
                                      img_auto_sized);
            }
            else if (is_shape)
            {
                D2D1_MATRIX_3X2_F cur_xf{};
                rt->GetTransform(&cur_xf);
                D2D1_MATRIX_3X2_F tr = cur_xf;
                tr.dx = x * cur_xf.m11 + y * cur_xf.m21 + cur_xf.dx;
                tr.dy = x * cur_xf.m12 + y * cur_xf.m22 + cur_xf.dy;
                rt->SetTransform(&tr);

                auto fill_shape_geom = [&](ID2D1Geometry* geom, ID2D1Brush* br, ID2D1RenderTarget* target_rt = nullptr) {
                    ID2D1RenderTarget* eff_rt = (target_rt != nullptr) ? target_rt : rt;
                    if (geom == nullptr || br == nullptr || eff_rt == nullptr)
                    {
                        return;
                    }
                    com_ptr<ID2D1Layer> sl;
                    if (SUCCEEDED(eff_rt->CreateLayer(sl.put())) && sl)
                    {
                        com_ptr<ID2D1PathGeometry> combined_mask;
                        ID2D1Geometry* mask_geom = geom;
                        if (factory != nullptr && w > 0.0F && h > 0.0F)
                        {
                            com_ptr<ID2D1RectangleGeometry> lb_geom;
                            com_ptr<ID2D1PathGeometry> mask_pg;
                            com_ptr<ID2D1GeometrySink> mask_sink;
                            if (SUCCEEDED(factory->CreateRectangleGeometry(D2D1_RECT_F{0.0F, 0.0F, w, h},
                                                                           lb_geom.put())) &&
                                lb_geom && SUCCEEDED(factory->CreatePathGeometry(mask_pg.put())) && mask_pg &&
                                SUCCEEDED(mask_pg->Open(mask_sink.put())) && mask_sink &&
                                SUCCEEDED(lb_geom->CombineWithGeometry(geom, D2D1_COMBINE_MODE_INTERSECT, nullptr,
                                                                       mask_sink.get())) &&
                                SUCCEEDED(mask_sink->Close()))
                            {
                                combined_mask = std::move(mask_pg);
                                mask_geom = combined_mask.get();
                            }
                        }
                        D2D1_LAYER_PARAMETERS lp{};
                        lp.contentBounds = D2D1_RECT_F{0.0F, 0.0F, w, h};
                        lp.geometricMask = mask_geom;
                        lp.maskAntialiasMode = D2D1_ANTIALIAS_MODE_PER_PRIMITIVE;
                        lp.maskTransform = D2D1_MATRIX_3X2_F{1.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F};
                        lp.opacity = 1.0F;
                        lp.opacityBrush = nullptr;
                        lp.layerOptions = D2D1_LAYER_OPTIONS_NONE;
                        eff_rt->PushLayer(&lp, sl.get());
                        eff_rt->FillGeometry(geom, br);
                        eff_rt->PopLayer();
                    }
                    else
                    {
                        eff_rt->FillGeometry(geom, br);
                    }
                };
                constexpr FLOAT k_maui_bezier_ratio = 0.551784777779014F;
                auto build_maui_rounded_rect_path = [&](FLOAT rx, FLOAT ry, FLOAT rw, FLOAT rh, FLOAT tl, FLOAT tr_c,
                                                        FLOAT bl, FLOAT br_c) -> com_ptr<ID2D1PathGeometry> {
                    com_ptr<ID2D1PathGeometry> out_pg;
                    com_ptr<ID2D1GeometrySink> out_sink;
                    if (rw <= 0.0F || rh <= 0.0F || FAILED(factory->CreatePathGeometry(out_pg.put())) || !out_pg ||
                        FAILED(out_pg->Open(out_sink.put())) || !out_sink)
                    {
                        return {};
                    }
                    const FLOAT max_cr = std::min(rw * 0.5F, rh * 0.5F);
                    tl = std::clamp(tl, 0.0F, max_cr);
                    tr_c = std::clamp(tr_c, 0.0F, max_cr);
                    bl = std::clamp(bl, 0.0F, max_cr);
                    br_c = std::clamp(br_c, 0.0F, max_cr);
                    const FLOAT min_x = rx;
                    const FLOAT min_y = ry;
                    const FLOAT max_x = rx + rw;
                    const FLOAT max_y = ry + rh;
                    const FLOAT tl_off = tl - tl * k_maui_bezier_ratio;
                    const FLOAT tr_off = tr_c - tr_c * k_maui_bezier_ratio;
                    const FLOAT bl_off = bl - bl * k_maui_bezier_ratio;
                    const FLOAT br_off = br_c - br_c * k_maui_bezier_ratio;
                    out_sink->SetFillMode(D2D1_FILL_MODE_WINDING);
                    out_sink->BeginFigure(D2D1_POINT_2F{min_x, min_y + tl}, D2D1_FIGURE_BEGIN_FILLED);
                    out_sink->AddBezier(D2D1_BEZIER_SEGMENT{D2D1_POINT_2F{min_x, min_y + tl_off},
                                                            D2D1_POINT_2F{min_x + tl_off, min_y},
                                                            D2D1_POINT_2F{min_x + tl, min_y}});
                    out_sink->AddLine(D2D1_POINT_2F{max_x - tr_c, min_y});
                    out_sink->AddBezier(D2D1_BEZIER_SEGMENT{D2D1_POINT_2F{max_x - tr_off, min_y},
                                                            D2D1_POINT_2F{max_x, min_y + tr_off},
                                                            D2D1_POINT_2F{max_x, min_y + tr_c}});
                    out_sink->AddLine(D2D1_POINT_2F{max_x, max_y - br_c});
                    out_sink->AddBezier(D2D1_BEZIER_SEGMENT{D2D1_POINT_2F{max_x, max_y - br_off},
                                                            D2D1_POINT_2F{max_x - br_off, max_y},
                                                            D2D1_POINT_2F{max_x - br_c, max_y}});
                    out_sink->AddLine(D2D1_POINT_2F{min_x + bl, max_y});
                    out_sink->AddBezier(D2D1_BEZIER_SEGMENT{D2D1_POINT_2F{min_x + bl_off, max_y},
                                                            D2D1_POINT_2F{min_x, max_y - bl_off},
                                                            D2D1_POINT_2F{min_x, max_y - bl}});
                    out_sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                    if (FAILED(out_sink->Close()))
                    {
                        return {};
                    }
                    return out_pg;
                };
                auto build_maui_ellipse_path = [&](FLOAT ex, FLOAT ey, FLOAT ew, FLOAT eh) -> com_ptr<ID2D1PathGeometry> {
                    com_ptr<ID2D1PathGeometry> out_pg;
                    com_ptr<ID2D1GeometrySink> out_sink;
                    if (ew <= 0.0F || eh <= 0.0F || FAILED(factory->CreatePathGeometry(out_pg.put())) || !out_pg ||
                        FAILED(out_pg->Open(out_sink.put())) || !out_sink)
                    {
                        return {};
                    }
                    const FLOAT min_x = ex;
                    const FLOAT min_y = ey;
                    const FLOAT max_x = ex + ew;
                    const FLOAT max_y = ey + eh;
                    const FLOAT mid_x = ex + ew * 0.5F;
                    const FLOAT mid_y = ey + eh * 0.5F;
                    const FLOAT off_x = (ew * 0.5F) * k_maui_bezier_ratio;
                    const FLOAT off_y = (eh * 0.5F) * k_maui_bezier_ratio;
                    const D2D1_POINT_2F el_segs[4][4] = {
                        {D2D1_POINT_2F{min_x, mid_y}, D2D1_POINT_2F{min_x, mid_y - off_y},
                         D2D1_POINT_2F{mid_x - off_x, min_y}, D2D1_POINT_2F{mid_x, min_y}},
                        {D2D1_POINT_2F{mid_x, min_y}, D2D1_POINT_2F{mid_x + off_x, min_y},
                         D2D1_POINT_2F{max_x, mid_y - off_y}, D2D1_POINT_2F{max_x, mid_y}},
                        {D2D1_POINT_2F{max_x, mid_y}, D2D1_POINT_2F{max_x, mid_y + off_y},
                         D2D1_POINT_2F{mid_x + off_x, max_y}, D2D1_POINT_2F{mid_x, max_y}},
                        {D2D1_POINT_2F{mid_x, max_y}, D2D1_POINT_2F{mid_x - off_x, max_y},
                         D2D1_POINT_2F{min_x, mid_y + off_y}, D2D1_POINT_2F{min_x, mid_y}},
                    };
                    // Mirror MAUI Shape.TransformPathForBounds (Aspect=Stretch.Fill) using
                    // PathF.GetBoundsByFlattening(1.0) forward-difference bounds.
                    FLOAT pb_l = el_segs[0][0].x;
                    FLOAT pb_t = el_segs[0][0].y;
                    FLOAT pb_r = pb_l;
                    FLOAT pb_b = pb_t;
                    auto expand_el_bounds = [&](FLOAT px_b, FLOAT py_b) noexcept {
                        if (px_b < pb_l) pb_l = px_b;
                        if (py_b < pb_t) pb_t = py_b;
                        if (px_b > pb_r) pb_r = px_b;
                        if (py_b > pb_b) pb_b = py_b;
                    };
                    auto el_decasteljau = [](const D2D1_POINT_2F (&pts)[4], FLOAT u_t) noexcept {
                        const FLOAT u_s = 1.0F - u_t;
                        FLOAT vx0 = u_s * pts[0].x + u_t * pts[1].x;
                        FLOAT vy0 = u_s * pts[0].y + u_t * pts[1].y;
                        FLOAT vx1 = u_s * pts[1].x + u_t * pts[2].x;
                        FLOAT vy1 = u_s * pts[1].y + u_t * pts[2].y;
                        const FLOAT vx2 = u_s * pts[2].x + u_t * pts[3].x;
                        const FLOAT vy2 = u_s * pts[2].y + u_t * pts[3].y;
                        vx0 = u_s * vx0 + u_t * vx1;
                        vy0 = u_s * vy0 + u_t * vy1;
                        vx1 = u_s * vx1 + u_t * vx2;
                        vy1 = u_s * vy1 + u_t * vy2;
                        return D2D1_POINT_2F{u_s * vx0 + u_t * vx1, u_s * vy0 + u_t * vy1};
                    };
                    for (int si = 0; si < 4; ++si)
                    {
                        const auto& seg = el_segs[si];
                        double r_curve = 0.0;
                        for (int ci = 1; ci <= 2; ++ci)
                        {
                            const FLOAT dx_c = (seg[ci - 1].x + seg[ci + 1].x) * 0.5F - seg[ci].x;
                            const FLOAT dy_c = (seg[ci - 1].y + seg[ci + 1].y) * 0.5F - seg[ci].y;
                            const double len_c = std::sqrt(static_cast<double>(dx_c * dx_c + dy_c * dy_c));
                            if (len_c > r_curve)
                            {
                                r_curve = len_c;
                            }
                        }
                        if (r_curve <= 0.5)
                        {
                            expand_el_bounds(seg[3].x, seg[3].y);
                        }
                        else
                        {
                            int num_pts = static_cast<int>(std::sqrt(r_curve)) + 3;
                            if (num_pts > 1000)
                            {
                                num_pts = 1000;
                            }
                            const FLOAT step_d = 1.0F / static_cast<FLOAT>(num_pts);
                            D2D1_POINT_2F vecs[4]{seg[0], {}, {}, {}};
                            for (int vi = 1; vi <= 3; ++vi)
                            {
                                vecs[vi] = el_decasteljau(seg, static_cast<FLOAT>(vi) * step_d);
                                expand_el_bounds(vecs[vi].x, vecs[vi].y);
                            }
                            for (int vi = 1; vi <= 3; ++vi)
                            {
                                for (int vk = 0; vk <= (3 - vi); ++vk)
                                {
                                    vecs[vk].x = vecs[vk + 1].x - vecs[vk].x;
                                    vecs[vk].y = vecs[vk + 1].y - vecs[vk].y;
                                }
                            }
                            for (int vi = 4; vi <= num_pts; ++vi)
                            {
                                for (int vk = 1; vk <= 3; ++vk)
                                {
                                    vecs[vk].x += vecs[vk - 1].x;
                                    vecs[vk].y += vecs[vk - 1].y;
                                }
                                expand_el_bounds(vecs[3].x, vecs[3].y);
                            }
                        }
                    }
                    const FLOAT pb_w = pb_r - pb_l;
                    const FLOAT pb_h = pb_b - pb_t;
                    FLOAT ws = 1.0F;
                    FLOAT hs = 1.0F;
                    FLOAT tx = 0.0F;
                    FLOAT ty = 0.0F;
                    if (pb_w > 0.0F && pb_h > 0.0F)
                    {
                        ws = ew / pb_w;
                        hs = eh / pb_h;
                        tx = static_cast<FLOAT>(static_cast<double>(ex) - static_cast<double>(ws * pb_l));
                        ty = static_cast<FLOAT>(static_cast<double>(ey) - static_cast<double>(hs * pb_t));
                    }
                    auto xf_el = [&](const D2D1_POINT_2F& pt) noexcept {
                        return D2D1_POINT_2F{pt.x * ws + tx, pt.y * hs + ty};
                    };
                    out_sink->SetFillMode(D2D1_FILL_MODE_WINDING);
                    out_sink->BeginFigure(xf_el(el_segs[0][0]), D2D1_FIGURE_BEGIN_FILLED);
                    for (int si = 0; si < 4; ++si)
                    {
                        out_sink->AddBezier(D2D1_BEZIER_SEGMENT{
                            xf_el(el_segs[si][1]), xf_el(el_segs[si][2]), xf_el(el_segs[si][3])});
                    }
                    out_sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                    if (FAILED(out_sink->Close()))
                    {
                        return {};
                    }
                    return out_pg;
                };

                if (n.kind() == core::control_kind::indicator_view)
                {
                    const int cnt = std::max(0, std::min(n.get<std::int32_t>(core::prop_id::count_prop),
                                                         n.get<std::int32_t>(core::prop_id::maximum_visible)));
                    const bool hide_single = n.get<bool>(core::prop_id::hide_single);
                    if (cnt > 0 && !(hide_single && cnt == 1))
                    {
                        const FLOAT dot =
                            static_cast<FLOAT>(std::clamp(n.get<double>(core::prop_id::indicator_size), 2.0, 48.0));
                        const FLOAT gap = 8.0F;
                        const FLOAT total_w =
                            static_cast<FLOAT>(cnt) * dot + static_cast<FLOAT>(cnt - 1) * gap;
                        const FLOAT sx = std::round(x + (w - total_w) * 0.5F) - x;
                        const FLOAT dot_top = std::round(y + (h - dot) * 0.5F) - y;
                        const FLOAT cy = dot_top + dot * 0.5F;
                        const int pos = n.get<std::int32_t>(core::prop_id::position);
                        const gfx::color base_c =
                            n.is_prop_set(core::prop_id::indicator_color)
                                ? n.get<gfx::color>(core::prop_id::indicator_color)
                                : gfx::color::from_rgba_u8(211, 211, 211, 255);
                        const gfx::color sel_c =
                            n.is_prop_set(core::prop_id::selected_indicator_color)
                                ? n.get<gfx::color>(core::prop_id::selected_indicator_color)
                                : gfx::color::from_rgba_u8(0, 0, 0, 255);
                        const auto shp = n.get<core::indicator_shape>(core::prop_id::indicators_shape);
                        for (int i = 0; i < cnt; ++i)
                        {
                            const FLOAT ix = sx + static_cast<FLOAT>(i) * (dot + gap);
                            if (auto db = create_solid_brush(rt, (i == pos) ? sel_c : base_c))
                            {
                                if (shp == core::indicator_shape::square)
                                {
                                    rt->FillRectangle(
                                        D2D1_RECT_F{ix, dot_top, ix + dot, dot_top + dot}, db.get());
                                }
                                else
                                {
                                    rt->FillEllipse(
                                        D2D1_ELLIPSE{D2D1_POINT_2F{ix + dot * 0.5F, cy}, dot * 0.5F, dot * 0.5F},
                                        db.get());
                                }
                            }
                        }
                    }
                }
                else if (n.kind() == core::control_kind::box_view)
                {
                    const auto& bv_paint = n.get<gfx::paint>(core::prop_id::background);
                    const bool bv_is_gradient = std::holds_alternative<gfx::linear_gradient_paint>(bv_paint) ||
                                                std::holds_alternative<gfx::radial_gradient_paint>(bv_paint);
                    auto br = create_d2d_brush(rt, bv_paint, w, h);
                    if (!br)
                    {
                        const gfx::color bc = n.is_prop_set(core::prop_id::color)
                                                  ? n.get<gfx::color>(core::prop_id::color)
                                                  : n.get<gfx::color>(core::prop_id::background_color);
                        if (auto sb = create_solid_brush(rt, bc))
                        {
                            sb->QueryInterface(__uuidof(ID2D1Brush), br.put_void());
                        }
                    }
                    if (br)
                    {
                        if (rad_x <= 0.0F && std::abs(rot) <= 0.001 && std::abs(sc - 1.0) <= 0.001)
                        {
                            const FLOAT rx0 = std::round(x) - x;
                            const FLOAT ry0 = std::round(y) - y;
                            const FLOAT bw = std::max(1.0F, std::round(w));
                            const FLOAT bh = std::max(1.0F, std::round(h));
                            const D2D1_RECT_F bv_rect{rx0, ry0, rx0 + bw, ry0 + bh};
                            bool bv_drawn = false;
                            if (bv_is_gradient && bw <= 2048.0F && bh <= 2048.0F)
                            {
                                com_ptr<ID2D1RoundedRectangleGeometry> bv_rr;
                                if (SUCCEEDED(factory->CreateRoundedRectangleGeometry(
                                        D2D1_ROUNDED_RECT{D2D1_RECT_F{0.0F, 0.0F, w, h}, 0.0F, 0.0F}, bv_rr.put())) &&
                                    bv_rr)
                                {
                                    com_ptr<ID2D1BitmapRenderTarget> bv_crt;
                                    if (SUCCEEDED(rt->CreateCompatibleRenderTarget(D2D1_SIZE_F{bw, bh}, bv_crt.put())) &&
                                        bv_crt)
                                    {
                                        bv_crt->BeginDraw();
                                        bv_crt->Clear(D2D1_COLOR_F{0.0F, 0.0F, 0.0F, 0.0F});
                                        auto bv_crt_br = create_d2d_brush(bv_crt.get(), bv_paint, w, h);
                                        if (bv_crt_br)
                                        {
                                            fill_shape_geom(bv_rr.get(), bv_crt_br.get(), bv_crt.get());
                                        }
                                        com_ptr<ID2D1Bitmap> bv_bmp;
                                        if (SUCCEEDED(bv_crt->EndDraw()) &&
                                            SUCCEEDED(bv_crt->GetBitmap(bv_bmp.put())) && bv_bmp)
                                        {
                                            rt->DrawBitmap(bv_bmp.get(), bv_rect, 1.0F,
                                                           D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
                                            bv_drawn = true;
                                        }
                                    }
                                    if (!bv_drawn)
                                    {
                                        fill_shape_geom(bv_rr.get(), br.get());
                                        bv_drawn = true;
                                    }
                                }
                            }
                            if (!bv_drawn)
                            {
                                rt->FillRectangle(bv_rect, br.get());
                            }
                        }
                        else if (rad_x > 0.0F)
                        {
                            if (auto bv_pg = build_maui_rounded_rect_path(
                                    0.0F, 0.0F, w, h, static_cast<FLOAT>(cr.top_left),
                                    static_cast<FLOAT>(cr.top_right), static_cast<FLOAT>(cr.bottom_left),
                                    static_cast<FLOAT>(cr.bottom_right)))
                            {
                                fill_shape_geom(bv_pg.get(), br.get());
                            }
                            else
                            {
                                rt->FillRoundedRectangle(
                                    D2D1_ROUNDED_RECT{D2D1_RECT_F{0.0F, 0.0F, w, h}, rad_x, rad_x}, br.get());
                            }
                        }
                        else
                        {
                            com_ptr<ID2D1RectangleGeometry> bv_rg;
                            if (SUCCEEDED(factory->CreateRectangleGeometry(D2D1_RECT_F{0.0F, 0.0F, w, h}, bv_rg.put())) &&
                                bv_rg)
                            {
                                fill_shape_geom(bv_rg.get(), br.get());
                            }
                            else
                            {
                                rt->FillRectangle(D2D1_RECT_F{0.0F, 0.0F, w, h}, br.get());
                            }
                        }
                    }
                }
                else
                {
                    const double sw_d = n.get<double>(core::prop_id::stroke_thickness);
                    const FLOAT sw =
                        (std::isfinite(sw_d) && sw_d > 0.0) ? static_cast<FLOAT>(sw_d) : 0.0F;
                    const FLOAT half = sw * 0.5F;
                    auto fill_b = create_d2d_brush(rt, n.get<gfx::paint>(core::prop_id::fill), w, h);
                    auto stroke_b = create_d2d_brush(rt, n.get<gfx::paint>(core::prop_id::stroke), w, h);
                    const FLOAT stroke_sw = (stroke_b && sw > 0.0F) ? sw : 0.0F;
                    const FLOAT shape_half = stroke_sw * 0.5F;
                    auto ss = create_stroke_style(factory, n, sw);

                    if (n.kind() == core::control_kind::ellipse)
                    {
                        if (auto el_pg = build_maui_ellipse_path(shape_half, shape_half, std::max(1.0F, w - stroke_sw),
                                                                 std::max(1.0F, h - stroke_sw)))
                        {
                            bool el_drawn_via_crt = false;
                            const FLOAT el_bw = std::ceil(w);
                            const FLOAT el_bh = std::ceil(h);
                            if (std::abs(rot) <= 0.001 && std::abs(sc - 1.0) <= 0.001 &&
                                el_bw >= 2.0F && el_bh >= 2.0F && el_bw <= 2048.0F && el_bh <= 2048.0F &&
                                std::abs(x - std::round(x)) <= 0.001F && std::abs(y - std::round(y)) <= 0.001F)
                            {
                                com_ptr<ID2D1BitmapRenderTarget> el_crt;
                                if (SUCCEEDED(rt->CreateCompatibleRenderTarget(D2D1_SIZE_F{el_bw, el_bh},
                                                                               el_crt.put())) &&
                                    el_crt)
                                {
                                    el_crt->BeginDraw();
                                    el_crt->Clear(D2D1_COLOR_F{0.0F, 0.0F, 0.0F, 0.0F});
                                    auto el_fill_b =
                                        create_d2d_brush(el_crt.get(), n.get<gfx::paint>(core::prop_id::fill), w, h);
                                    auto el_stroke_b =
                                        create_d2d_brush(el_crt.get(), n.get<gfx::paint>(core::prop_id::stroke), w, h);
                                    if (el_fill_b)
                                    {
                                        fill_shape_geom(el_pg.get(), el_fill_b.get(), el_crt.get());
                                    }
                                    if (el_stroke_b && sw > 0.0F)
                                    {
                                        el_crt->DrawGeometry(el_pg.get(), el_stroke_b.get(), sw, ss.get());
                                    }
                                    com_ptr<ID2D1Bitmap> el_bmp;
                                    if (SUCCEEDED(el_crt->EndDraw()) &&
                                        SUCCEEDED(el_crt->GetBitmap(el_bmp.put())) && el_bmp)
                                    {
                                        rt->DrawBitmap(el_bmp.get(), D2D1_RECT_F{0.0F, 0.0F, el_bw, el_bh}, 1.0F,
                                                       D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
                                        el_drawn_via_crt = true;
                                    }
                                }
                            }
                            if (!el_drawn_via_crt)
                            {
                                if (fill_b)
                                {
                                    fill_shape_geom(el_pg.get(), fill_b.get());
                                }
                                if (stroke_b && sw > 0.0F)
                                {
                                    rt->DrawGeometry(el_pg.get(), stroke_b.get(), sw, ss.get());
                                }
                            }
                        }
                        else
                        {
                            const D2D1_ELLIPSE el{D2D1_POINT_2F{w * 0.5F, h * 0.5F},
                                                  std::max(0.5F, (w - stroke_sw) * 0.5F),
                                                  std::max(0.5F, (h - stroke_sw) * 0.5F)};
                            if (fill_b)
                            {
                                rt->FillEllipse(el, fill_b.get());
                            }
                            if (stroke_b && sw > 0.0F)
                            {
                                rt->DrawEllipse(el, stroke_b.get(), sw, ss.get());
                            }
                        }
                    }
                    else if (n.kind() == core::control_kind::rectangle)
                    {
                        const double rx_d = n.get<double>(core::prop_id::radius_x);
                        const double ry_d = n.get<double>(core::prop_id::radius_y);
                        const double max_r_d = std::max(rx_d, ry_d);
                        const FLOAT r_v = max_r_d > 0.0 ? static_cast<FLOAT>(max_r_d) : rad_x;
                        const D2D1_RECT_F rbox{shape_half, shape_half, std::max(shape_half, w - shape_half),
                                               std::max(shape_half, h - shape_half)};
                        if (r_v <= 0.0F)
                        {
                            if (fill_b)
                            {
                                rt->FillRectangle(rbox, fill_b.get());
                            }
                            if (stroke_b && sw > 0.0F)
                            {
                                rt->DrawRectangle(rbox, stroke_b.get(), sw, ss.get());
                            }
                        }
                        else
                        {
                            if (auto rr_pg = build_maui_rounded_rect_path(
                                    shape_half, shape_half, std::max(0.0F, w - stroke_sw),
                                    std::max(0.0F, h - stroke_sw), r_v, r_v, r_v, r_v))
                            {
                                if (fill_b)
                                {
                                    fill_shape_geom(rr_pg.get(), fill_b.get());
                                }
                                if (stroke_b && sw > 0.0F)
                                {
                                    rt->DrawGeometry(rr_pg.get(), stroke_b.get(), sw, ss.get());
                                }
                            }
                            else
                            {
                                const D2D1_ROUNDED_RECT rr{rbox, r_v, r_v};
                                if (fill_b)
                                {
                                    rt->FillRoundedRectangle(rr, fill_b.get());
                                }
                                if (stroke_b && sw > 0.0F)
                                {
                                    rt->DrawRoundedRectangle(rr, stroke_b.get(), sw, ss.get());
                                }
                            }
                        }
                    }
                    else if (n.kind() == core::control_kind::line)
                    {
                        if (stroke_b && sw > 0.0F)
                        {
                            const FLOAT x1 = static_cast<FLOAT>(n.get<double>(core::prop_id::x1));
                            const FLOAT y1 = static_cast<FLOAT>(n.get<double>(core::prop_id::y1));
                            const FLOAT x2 = static_cast<FLOAT>(n.get<double>(core::prop_id::x2));
                            const FLOAT y2 = static_cast<FLOAT>(n.get<double>(core::prop_id::y2));
                            const FLOAT min_lx = std::min(x1, x2);
                            const FLOAT max_lx = std::max(x1, x2);
                            const FLOAT min_ly = std::min(y1, y2);
                            const FLOAT max_ly = std::max(y1, y2);
                            const FLOAT tx = (half > min_lx)
                                                 ? (half - min_lx)
                                                 : ((max_lx > w - half) ? ((w - half) - max_lx) : 0.0F);
                            const FLOAT ty = (half > min_ly)
                                                 ? (half - min_ly)
                                                 : ((max_ly > h - half) ? ((h - half) - max_ly) : 0.0F);
                            rt->PushAxisAlignedClip(D2D1_RECT_F{0.0F, 0.0F, w, h}, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                            rt->DrawLine(D2D1_POINT_2F{x1 + tx, y1 + ty}, D2D1_POINT_2F{x2 + tx, y2 + ty},
                                         stroke_b.get(), sw, ss.get());
                            rt->PopAxisAlignedClip();
                        }
                    }
                    else if (n.kind() == core::control_kind::polygon || n.kind() == core::control_kind::polyline ||
                             n.kind() == core::control_kind::path_shape)
                    {
                        com_ptr<ID2D1PathGeometry> pg;
                        com_ptr<ID2D1GeometrySink> sink;
                        if (SUCCEEDED(factory->CreatePathGeometry(pg.put())) && pg && SUCCEEDED(pg->Open(sink.put())) &&
                            sink)
                        {
                            sink->SetFillMode(
                                n.get<core::fill_rule>(core::prop_id::fill_rule_prop) == core::fill_rule::non_zero
                                    ? D2D1_FILL_MODE_WINDING
                                    : D2D1_FILL_MODE_ALTERNATE);
                            bool figure_open = false;
                            auto close_cur = [&](bool closed) {
                                if (figure_open)
                                {
                                    sink->EndFigure(closed ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
                                    figure_open = false;
                                }
                            };
                            if (n.kind() == core::control_kind::polygon || n.kind() == core::control_kind::polyline)
                            {
                                const auto& pts = n.get<core::point_list>(core::prop_id::points);
                                if (!pts.empty())
                                {
                                    double min_x = pts[0].x;
                                    double min_y = pts[0].y;
                                    double max_x = pts[0].x;
                                    double max_y = pts[0].y;
                                    for (std::size_t i = 1; i < pts.size(); ++i)
                                    {
                                        min_x = std::min(min_x, pts[i].x);
                                        min_y = std::min(min_y, pts[i].y);
                                        max_x = std::max(max_x, pts[i].x);
                                        max_y = std::max(max_y, pts[i].y);
                                    }
                                    FLOAT ox = 0.0F;
                                    FLOAT oy = 0.0F;
                                    if (w > sw && h > sw)
                                    {
                                        const FLOAT vb_right = w - half;
                                        const FLOAT vb_bottom = h - half;
                                        if (min_x < static_cast<double>(half))
                                        {
                                            ox = half - static_cast<FLOAT>(min_x);
                                        }
                                        else if (max_x > static_cast<double>(vb_right))
                                        {
                                            ox = vb_right - static_cast<FLOAT>(max_x);
                                        }
                                        if (min_y < static_cast<double>(half))
                                        {
                                            oy = half - static_cast<FLOAT>(min_y);
                                        }
                                        else if (max_y > static_cast<double>(vb_bottom))
                                        {
                                            oy = vb_bottom - static_cast<FLOAT>(max_y);
                                        }
                                    }
                                    sink->BeginFigure(
                                        D2D1_POINT_2F{static_cast<FLOAT>(pts[0].x) + ox,
                                                      static_cast<FLOAT>(pts[0].y) + oy},
                                        D2D1_FIGURE_BEGIN_FILLED);
                                    figure_open = true;
                                    for (std::size_t i = 1; i < pts.size(); ++i)
                                    {
                                        sink->AddLine(D2D1_POINT_2F{static_cast<FLOAT>(pts[i].x) + ox,
                                                                    static_cast<FLOAT>(pts[i].y) + oy});
                                    }
                                    close_cur(n.kind() == core::control_kind::polygon);
                                }
                            }
                            else
                            {
                                const gfx::path parsed = gfx::path::parse_svg(n.get<std::string>(core::prop_id::path_data));
                                const auto& ops = parsed.operations();
                                const auto& pts = parsed.points();
                                const auto stretch = n.get<core::stretch_mode>(core::prop_id::shape_aspect);
                                FLOAT sx_p = 1.0F;
                                FLOAT sy_p = 1.0F;
                                FLOAT tx_p = 0.0F;
                                FLOAT ty_p = 0.0F;
                                if (stretch != core::stretch_mode::none)
                                {
                                    const gfx::rect b = parsed.bounds();
                                    if (b.width > 0.001 && b.height > 0.001)
                                    {
                                        sx_p = std::max(0.01F, (w - stroke_sw) / static_cast<FLOAT>(b.width));
                                        sy_p = std::max(0.01F, (h - stroke_sw) / static_cast<FLOAT>(b.height));
                                        if (stretch == core::stretch_mode::uniform)
                                        {
                                            const FLOAT u = std::min(sx_p, sy_p);
                                            sx_p = u;
                                            sy_p = u;
                                        }
                                        else if (stretch == core::stretch_mode::uniform_to_fill)
                                        {
                                            const FLOAT u = std::max(sx_p, sy_p);
                                            sx_p = u;
                                            sy_p = u;
                                        }
                                        tx_p = shape_half - static_cast<FLOAT>(b.x) * sx_p;
                                        ty_p = shape_half - static_cast<FLOAT>(b.y) * sy_p;
                                        if (stretch == core::stretch_mode::uniform)
                                        {
                                            tx_p += ((w - stroke_sw) - static_cast<FLOAT>(b.width) * sx_p) * 0.5F;
                                            ty_p += ((h - stroke_sw) - static_cast<FLOAT>(b.height) * sy_p) * 0.5F;
                                        }
                                    }
                                }
                                const double path_rot_deg = n.get<double>(core::prop_id::path_render_rotation);
                                const bool has_path_rot = std::abs(path_rot_deg) > 1e-6;
                                if (stretch == core::stretch_mode::none && !has_path_rot && w > stroke_sw &&
                                    h > stroke_sw)
                                {
                                    const gfx::rect b = parsed.bounds();
                                    if (b.width > 0.001 && b.height > 0.001)
                                    {
                                        const FLOAT vb_right = w - shape_half;
                                        const FLOAT vb_bottom = h - shape_half;
                                        if (b.x < static_cast<double>(shape_half))
                                        {
                                            tx_p = shape_half - static_cast<FLOAT>(b.x);
                                        }
                                        else if (b.x + b.width > static_cast<double>(vb_right))
                                        {
                                            tx_p = vb_right - static_cast<FLOAT>(b.x + b.width);
                                        }
                                        if (b.y < static_cast<double>(shape_half))
                                        {
                                            ty_p = shape_half - static_cast<FLOAT>(b.y);
                                        }
                                        else if (b.y + b.height > static_cast<double>(vb_bottom))
                                        {
                                            ty_p = vb_bottom - static_cast<FLOAT>(b.y + b.height);
                                        }
                                    }
                                }
                                const double path_rot_rad = path_rot_deg * 0.017453292519943295;
                                const FLOAT pr_cos = static_cast<FLOAT>(std::cos(path_rot_rad));
                                const FLOAT pr_sin = static_cast<FLOAT>(std::sin(path_rot_rad));
                                auto map_pt = [&](gfx::point p) -> D2D1_POINT_2F {
                                    const FLOAT px = tx_p + static_cast<FLOAT>(p.x) * sx_p;
                                    const FLOAT py = ty_p + static_cast<FLOAT>(p.y) * sy_p;
                                    if (!has_path_rot)
                                    {
                                        return D2D1_POINT_2F{px, py};
                                    }
                                    return D2D1_POINT_2F{px * pr_cos - py * pr_sin, px * pr_sin + py * pr_cos};
                                };
                                std::size_t pi = 0U;
                                for (const auto op : ops)
                                {
                                    switch (op)
                                    {
                                        case gfx::path_op::move:
                                            if (pi < pts.size())
                                            {
                                                close_cur(false);
                                                sink->BeginFigure(map_pt(pts[pi]), D2D1_FIGURE_BEGIN_FILLED);
                                                figure_open = true;
                                                ++pi;
                                            }
                                            break;
                                        case gfx::path_op::line:
                                            if (pi < pts.size() && figure_open)
                                            {
                                                sink->AddLine(map_pt(pts[pi]));
                                                ++pi;
                                            }
                                            break;
                                        case gfx::path_op::quad:
                                            if (pi + 1U < pts.size() && figure_open)
                                            {
                                                sink->AddQuadraticBezier(
                                                    D2D1_QUADRATIC_BEZIER_SEGMENT{map_pt(pts[pi]), map_pt(pts[pi + 1U])});
                                                pi += 2U;
                                            }
                                            break;
                                        case gfx::path_op::cubic:
                                            if (pi + 2U < pts.size() && figure_open)
                                            {
                                                sink->AddBezier(D2D1_BEZIER_SEGMENT{
                                                    map_pt(pts[pi]), map_pt(pts[pi + 1U]), map_pt(pts[pi + 2U])});
                                                pi += 3U;
                                            }
                                            break;
                                        case gfx::path_op::close:
                                            close_cur(true);
                                            break;
                                    }
                                }
                                close_cur(false);
                            }
                            if (SUCCEEDED(sink->Close()))
                            {
                                const bool clip_shape_bounds =
                                    (n.kind() == core::control_kind::polygon ||
                                     n.kind() == core::control_kind::polyline) ||
                                    (n.kind() == core::control_kind::path_shape &&
                                     std::abs(n.get<double>(core::prop_id::path_render_rotation)) > 1e-6);
                                if (clip_shape_bounds)
                                {
                                    rt->PushAxisAlignedClip(D2D1::RectF(0.0F, 0.0F, w, h),
                                                            D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                                }
                                if (fill_b && n.kind() != core::control_kind::polyline)
                                {
                                    fill_shape_geom(pg.get(), fill_b.get());
                                }
                                if (stroke_b && sw > 0.0F)
                                {
                                    rt->DrawGeometry(pg.get(), stroke_b.get(), sw, ss.get());
                                }
                                if (clip_shape_bounds)
                                {
                                    rt->PopAxisAlignedClip();
                                }
                            }
                        }
                    }
                }
                rt->SetTransform(&cur_xf);
            }

            bool tb_content_clip_pushed = false;
            if (n.kind() == core::control_kind::grid && n.get<bool>(core::prop_id::is_title_bar) &&
                n.context() != nullptr)
            {
                const gfx::thickness tbm = n.context()->title_bar_content_margin;
                if (tbm.left > 0.0 || tbm.top > 0.0 || tbm.right > 0.0 || tbm.bottom > 0.0)
                {
                    const FLOAT cl = x + static_cast<FLOAT>(tbm.left);
                    const FLOAT ct = y + static_cast<FLOAT>(tbm.top);
                    const FLOAT cr_x = std::max(cl, x + w - static_cast<FLOAT>(tbm.right));
                    const FLOAT cb = std::max(ct, y + h - static_cast<FLOAT>(tbm.bottom));
                    rt->PushAxisAlignedClip(D2D1_RECT_F{cl, ct, cr_x, cb}, D2D1_ANTIALIAS_MODE_ALIASED);
                    tb_content_clip_pushed = true;
                }
            }
            if (n.kind() != core::control_kind::radio_button || !n.children().empty())
            {
                for (const auto& ch : n.children())
                {
                    if (ch)
                    {
                        render_node_d2d(rt, factory, dw, wic, *ch, child_offset_x, child_offset_y, ui_scale, dark_theme,
                                        eff_enabled, propagate_container_opacity ? eff_opacity : 1.0F);
                    }
                }
            }
            if (tb_content_clip_pushed)
            {
                rt->PopAxisAlignedClip();
            }
            if (border_clip_pushed)
            {
                rt->PopLayer();
            }
            if (cv_single_list_selected)
            {
                const gfx::thickness cv_m = n.margin();
                const FLOAT slot_x = orig_x - static_cast<FLOAT>(cv_m.left);
                const FLOAT slot_y = orig_y - static_cast<FLOAT>(cv_m.top);
                const FLOAT slot_h = h + static_cast<FLOAT>(cv_m.top + cv_m.bottom);
                const FLOAT bar_h = std::min(16.0F, slot_h * 0.7F);
                const FLOAT bar_y = std::ceil(slot_y + (slot_h - bar_h) * 0.5F);
                if (auto bar_br = create_solid_brush(rt, fluent_accent))
                {
                    rt->FillRoundedRectangle(
                        D2D1_ROUNDED_RECT{D2D1_RECT_F{slot_x + 4.0F, bar_y, slot_x + 7.0F, bar_y + bar_h}, 1.5F,
                                          1.5F},
                        bar_br.get());
                }
            }
            if (cv_multi_list_item || cv_multi_grid_item)
            {
                const gfx::thickness cv_m = n.margin();
                const FLOAT slot_x = orig_x - static_cast<FLOAT>(cv_m.left);
                const FLOAT slot_y = orig_y - static_cast<FLOAT>(cv_m.top);
                const FLOAT slot_w = orig_w + static_cast<FLOAT>(cv_m.left + cv_m.right);
                const FLOAT slot_h = h + static_cast<FLOAT>(cv_m.top + cv_m.bottom);
                const FLOAT cb_sz = 20.0F;
                const FLOAT cv_cb_x =
                    std::round(cv_multi_grid_item ? (slot_x + slot_w - 24.0F) : (orig_x + 14.0F));
                const FLOAT cv_cb_y =
                    std::round(cv_multi_grid_item ? (slot_y + 4.0F) : (orig_y + (h - cb_sz) * 0.5F));
                const D2D1_ROUNDED_RECT cb_rr{D2D1_RECT_F{cv_cb_x, cv_cb_y, cv_cb_x + cb_sz, cv_cb_y + cb_sz}, 3.0F,
                                              3.0F};
                if (cv_multi_grid_item && cv_item_selected)
                {
                    const gfx::color ring_col =
                        dark_theme ? gfx::color::from_rgba_u8(69, 69, 69, 255) : gfx::colors::white;
                    if (auto ring_br = create_solid_brush(rt, ring_col))
                    {
                        rt->DrawRoundedRectangle(
                            D2D1_ROUNDED_RECT{
                                D2D1_RECT_F{slot_x + 2.0F, slot_y + 2.0F,
                                            std::max(slot_x + 3.0F, slot_x + slot_w - 2.0F),
                                            std::max(slot_y + 3.0F, slot_y + slot_h - 2.0F)},
                                3.0F, 3.0F},
                            ring_br.get(), 2.0F);
                    }
                    if (auto frame_br = create_solid_brush(rt, fluent_accent))
                    {
                        const D2D1_RECT_F frame_clip_box{slot_x, slot_y, slot_x + slot_w, slot_y + slot_h};
                        com_ptr<ID2D1RoundedRectangleGeometry> frame_clip_rr;
                        com_ptr<ID2D1Layer> frame_clip_layer;
                        bool frame_clip_pushed = false;
                        if (SUCCEEDED(factory->CreateRoundedRectangleGeometry(
                                D2D1_ROUNDED_RECT{frame_clip_box, 5.0F, 5.0F}, frame_clip_rr.put())) &&
                            frame_clip_rr && SUCCEEDED(rt->CreateLayer(frame_clip_layer.put())) && frame_clip_layer)
                        {
                            D2D1_LAYER_PARAMETERS fclp{};
                            fclp.contentBounds = frame_clip_box;
                            fclp.geometricMask = frame_clip_rr.get();
                            fclp.maskAntialiasMode = D2D1_ANTIALIAS_MODE_ALIASED;
                            fclp.maskTransform = D2D1_MATRIX_3X2_F{1.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F};
                            fclp.opacity = 1.0F;
                            fclp.opacityBrush = nullptr;
                            fclp.layerOptions = D2D1_LAYER_OPTIONS_NONE;
                            rt->PushLayer(&fclp, frame_clip_layer.get());
                            frame_clip_pushed = true;
                        }
                        rt->DrawRoundedRectangle(
                            D2D1_ROUNDED_RECT{
                                D2D1_RECT_F{slot_x + 1.0F, slot_y + 1.0F, slot_x + slot_w - 1.0F,
                                            slot_y + slot_h - 1.0F},
                                4.0F, 4.0F},
                            frame_br.get(), 2.0F);
                        if (frame_clip_pushed)
                        {
                            rt->PopLayer();
                        }
                    }
                }
                const D2D1_RECT_F cb_box{cv_cb_x, cv_cb_y, cv_cb_x + cb_sz, cv_cb_y + cb_sz};
                const bool cb_slot_clip_pushed = (slot_h > 0.0F && slot_w > 0.0F);
                if (cb_slot_clip_pushed)
                {
                    rt->PushAxisAlignedClip(D2D1_RECT_F{slot_x, slot_y, slot_x + slot_w, slot_y + slot_h},
                                            D2D1_ANTIALIAS_MODE_ALIASED);
                }
                com_ptr<ID2D1RoundedRectangleGeometry> cb_clip_rr;
                com_ptr<ID2D1Layer> cb_clip_layer;
                bool cb_clip_pushed = false;
                if (SUCCEEDED(factory->CreateRoundedRectangleGeometry(D2D1_ROUNDED_RECT{cb_box, 4.0F, 4.0F},
                                                                      cb_clip_rr.put())) &&
                    cb_clip_rr && SUCCEEDED(rt->CreateLayer(cb_clip_layer.put())) && cb_clip_layer)
                {
                    D2D1_LAYER_PARAMETERS cblp{};
                    cblp.contentBounds = cb_box;
                    cblp.geometricMask = cb_clip_rr.get();
                    cblp.maskAntialiasMode = D2D1_ANTIALIAS_MODE_ALIASED;
                    cblp.maskTransform = D2D1_MATRIX_3X2_F{1.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F};
                    cblp.opacity = 1.0F;
                    cblp.opacityBrush = nullptr;
                    cblp.layerOptions = D2D1_LAYER_OPTIONS_NONE;
                    rt->PushLayer(&cblp, cb_clip_layer.get());
                    cb_clip_pushed = true;
                }
                if (cv_item_selected)
                {
                    if (auto fill_br = create_solid_brush(rt, fluent_accent))
                    {
                        rt->FillRoundedRectangle(cb_rr, fill_br.get());
                    }
                    const gfx::color chk_col = dark_theme ? gfx::colors::black : gfx::colors::white;
                    const D2D1_RECT_F chk_rect{cv_cb_x, cv_cb_y, cv_cb_x + cb_sz, cv_cb_y + cb_sz};
                    if (!draw_fluent_icon_glyph(rt, dw, L'\uE73E', chk_rect, static_cast<FLOAT>(16.0 * ui_scale),
                                                chk_col))
                    {
                        if (auto chk_br = create_solid_brush(rt, chk_col))
                        {
                            rt->DrawLine(D2D1_POINT_2F{cv_cb_x + 4.2F, cv_cb_y + 9.2F},
                                         D2D1_POINT_2F{cv_cb_x + 7.8F, cv_cb_y + 12.8F}, chk_br.get(), 1.8F);
                            rt->DrawLine(D2D1_POINT_2F{cv_cb_x + 7.8F, cv_cb_y + 12.8F},
                                         D2D1_POINT_2F{cv_cb_x + 14.0F, cv_cb_y + 5.2F}, chk_br.get(), 1.8F);
                        }
                    }
                }
                else
                {
                    const D2D1_ROUNDED_RECT cb_stroke_rr{
                        D2D1_RECT_F{cv_cb_x + 0.5F, cv_cb_y + 0.5F, cv_cb_x + cb_sz - 0.5F, cv_cb_y + cb_sz - 0.5F},
                        3.0F, 3.0F};
                    const D2D1_ROUNDED_RECT cb_fill_rr{
                        D2D1_RECT_F{cv_cb_x + 1.0F, cv_cb_y + 1.0F, cv_cb_x + cb_sz - 1.0F, cv_cb_y + cb_sz - 1.0F},
                        2.5F, 2.5F};
                    const gfx::color cb_fill_col =
                        dark_theme ? (cv_multi_grid_item ? gfx::color::from_rgba_u8(0, 0, 0, 16)
                                                         : gfx::color::from_rgba_u8(0, 0, 0, 26))
                                   : (cv_multi_grid_item ? gfx::colors::white : gfx::color::from_rgba_u8(0, 0, 0, 6));
                    if (auto fill_br = create_solid_brush(rt, cb_fill_col))
                    {
                        rt->FillRoundedRectangle(cb_fill_rr, fill_br.get());
                    }
                    const gfx::color cb_stroke_col = dark_theme ? gfx::color::from_rgba_u8(255, 255, 255, 139)
                                                                : gfx::color::from_rgba_u8(0, 0, 0, 114);
                    if (auto st_br = create_solid_brush(rt, cb_stroke_col))
                    {
                        rt->DrawRoundedRectangle(cb_stroke_rr, st_br.get(), 1.0F);
                    }
                }
                if (cb_clip_pushed)
                {
                    rt->PopLayer();
                }
                if (cb_slot_clip_pushed)
                {
                    rt->PopAxisAlignedClip();
                }
            }
            if (node_axis_clip_pushed)
            {
                rt->PopAxisAlignedClip();
            }
            if (node_geom_clip_pushed)
            {
                rt->PopLayer();
            }
            if (cv_vlist_clip_pushed)
            {
                rt->PopLayer();
            }
            if (cv_hgrid_clip_pushed)
            {
                rt->PopAxisAlignedClip();
            }
            if (opacity_pushed)
            {
                rt->PopLayer();
            }
            rt->SetTransform(&old_xf);
        }

        class winui3_peer final : public ui::native_peer
        {
        public:
            explicit winui3_peer(core::control_kind kind) : kind_(kind) {}

            ~winui3_peer() override
            {
                winui3_peer::unmount();
            }

            void mount(ui::node& owner, core::node_handle handle) override
            {
                ensure_window_classes_and_controls();
                handle_ = handle;
                context_ = owner.context();
                ctx_token_ = register_context(context_);

                const HWND parking = get_parking_hwnd();
                const HINSTANCE hinst = GetModuleHandleW(nullptr);
                const wchar_t* cls = k_container_class;
                DWORD style = WS_CHILD;

                switch (kind_)
                {
                    case core::control_kind::label:
                    case core::control_kind::text_cell:
                    case core::control_kind::date_picker:
                    case core::control_kind::time_picker:
                    case core::control_kind::image:
                    case core::control_kind::web_view:
                    case core::control_kind::hybrid_web_view:
                        cls = L"STATIC";
                        style |= SS_LEFT | SS_NOTIFY;
                        break;
                    case core::control_kind::button:
                    case core::control_kind::image_button:
                        cls = L"BUTTON";
                        style |= BS_PUSHBUTTON;
                        break;
                    case core::control_kind::check_box:
                    case core::control_kind::switch_control:
                    case core::control_kind::switch_cell:
                        cls = L"BUTTON";
                        style |= BS_AUTOCHECKBOX;
                        break;
                    case core::control_kind::radio_button:
                        cls = L"BUTTON";
                        style |= BS_AUTORADIOBUTTON;
                        break;
                    case core::control_kind::entry:
                    case core::control_kind::entry_cell:
                    case core::control_kind::search_bar:
                        cls = L"EDIT";
                        style |= ES_AUTOHSCROLL | WS_BORDER;
                        break;
                    case core::control_kind::editor:
                        cls = L"EDIT";
                        style |= ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_BORDER;
                        break;
                    case core::control_kind::slider:
                        cls = TRACKBAR_CLASSW;
                        style |= TBS_HORZ | TBS_BOTH;
                        break;
                    case core::control_kind::progress_bar:
                        cls = PROGRESS_CLASSW;
                        break;
                    case core::control_kind::activity_indicator:
                        cls = PROGRESS_CLASSW;
                        style |= PBS_MARQUEE;
                        break;
                    case core::control_kind::stepper:
                        cls = UPDOWN_CLASSW;
                        style |= UDS_HORZ | UDS_ARROWKEYS;
                        break;
                    case core::control_kind::picker:
                        cls = L"COMBOBOX";
                        style |= CBS_DROPDOWNLIST | WS_VSCROLL;
                        break;
                    case core::control_kind::box_view:
                    case core::control_kind::ellipse:
                    case core::control_kind::rectangle:
                    case core::control_kind::line:
                    case core::control_kind::polygon:
                    case core::control_kind::polyline:
                    case core::control_kind::path_shape:
                    case core::control_kind::indicator_view:
                        cls = k_shape_class;
                        break;
                    default:
                        cls = k_container_class;
                        break;
                }

                hwnd_ = CreateWindowExW(0, cls, L"", style, 0, 0, 100, 32, parking, nullptr, hinst, nullptr);
                if (hwnd_ != nullptr)
                {
                    SetWindowLongPtrW(hwnd_, GWLP_USERDATA, static_cast<LONG_PTR>(handle.raw));
                    SetPropW(hwnd_, k_ctx_prop, reinterpret_cast<HANDLE>(ctx_token_));
                    if (kind_ == core::control_kind::progress_bar)
                    {
                        SendMessageW(hwnd_, PBM_SETRANGE32, 0, 1000);
                    }
                    else if (kind_ == core::control_kind::slider)
                    {
                        SendMessageW(hwnd_, TBM_SETRANGEMIN, FALSE, 0);
                        SendMessageW(hwnd_, TBM_SETRANGEMAX, TRUE, 100);
                    }
                    else if (kind_ == core::control_kind::stepper)
                    {
                        SendMessageW(hwnd_, UDM_SETRANGE32, 0, 10000);
                    }
                }
            }

            void unmount() noexcept override
            {
                if (hwnd_ != nullptr)
                {
                    if (IsWindow(hwnd_) != FALSE)
                    {
                        SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
                        RemovePropW(hwnd_, k_ctx_prop);
                        DestroyWindow(hwnd_);
                    }
                    hwnd_ = nullptr;
                }
                unregister_context(ctx_token_);
                ctx_token_ = 0U;
                context_ = nullptr;
                handle_ = {};
            }

            void flush_properties(ui::node& owner, const core::prop_dirty_mask& dirty_mask) override
            {
                if (hwnd_ == nullptr || IsWindow(hwnd_) == FALSE)
                {
                    return;
                }

                if (dirty_mask.test(core::prop_id::is_visible))
                {
                    ShowWindow(hwnd_, owner.is_visible() ? SW_SHOWNOACTIVATE : SW_HIDE);
                }
                if (dirty_mask.test(core::prop_id::is_enabled))
                {
                    EnableWindow(hwnd_, owner.is_effectively_enabled() ? TRUE : FALSE);
                }

                if (kind_ == core::control_kind::web_view || kind_ == core::control_kind::hybrid_web_view)
                {
                    if (dirty_mask.test(core::prop_id::source) || dirty_mask.test(core::prop_id::text))
                    {
                        const auto& sp = owner.get<core::image_source_spec>(core::prop_id::source);
                        const std::string& candidate = !sp.source.empty() ? sp.source : owner.text();
                        const std::wstring wide =
                            os::browser::validate_http_url(candidate) ? to_wide_checked(candidate) : std::wstring{};
                        SetWindowTextW(hwnd_, wide.c_str());
                    }
                }
                else if (kind_ == core::control_kind::date_picker)
                {
                    if (dirty_mask.test(core::prop_id::date_text) || dirty_mask.test(core::prop_id::minimum_date) ||
                        dirty_mask.test(core::prop_id::maximum_date) || dirty_mask.test(core::prop_id::format) ||
                        dirty_mask.test(core::prop_id::text) || display_text_.empty())
                    {
                        display_text_ = format_maui_date_win(owner.get<std::string>(core::prop_id::date_text),
                                                             owner.get<std::string>(core::prop_id::minimum_date),
                                                             owner.get<std::string>(core::prop_id::maximum_date),
                                                             owner.get<std::string>(core::prop_id::format));
                        SetWindowTextW(hwnd_, to_wide_checked(display_text_).c_str());
                    }
                }
                else if (kind_ == core::control_kind::time_picker)
                {
                    if (dirty_mask.test(core::prop_id::time_text) || dirty_mask.test(core::prop_id::format) ||
                        dirty_mask.test(core::prop_id::text) || display_text_.empty())
                    {
                        display_text_ = format_maui_time_win(owner.get<std::string>(core::prop_id::time_text),
                                                             owner.get<std::string>(core::prop_id::format));
                        SetWindowTextW(hwnd_, to_wide_checked(display_text_).c_str());
                    }
                }
                else if (kind_ == core::control_kind::radio_button)
                {
                    if (dirty_mask.test(core::prop_id::content_text) || dirty_mask.test(core::prop_id::text))
                    {
                        const auto& ct = owner.get<std::string>(core::prop_id::content_text);
                        display_text_ = !ct.empty() ? ct : owner.text();
                        SetWindowTextW(hwnd_, to_wide_checked(display_text_).c_str());
                    }
                }
                else if (kind_ == core::control_kind::label || kind_ == core::control_kind::text_cell)
                {
                    if (dirty_mask.test(core::prop_id::text) || dirty_mask.test(core::prop_id::formatted_text))
                    {
                        const std::wstring wide = label_display_text(owner);
                        formatted_spans_ = owner.get<core::formatted_text_spans>(core::prop_id::formatted_text);
                        if (!formatted_spans_.empty())
                        {
                            display_text_.clear();
                            for (const auto& sp : formatted_spans_)
                            {
                                display_text_.append(sp.text);
                            }
                        }
                        else
                        {
                            display_text_ = owner.text();
                        }
                        SetWindowTextW(hwnd_, wide.c_str());
                    }
                    if (dirty_mask.test(core::prop_id::horizontal_text_alignment))
                    {
                        const auto align = owner.get<core::text_alignment>(core::prop_id::horizontal_text_alignment);
                        LONG_PTR st = GetWindowLongPtrW(hwnd_, GWL_STYLE);
                        st &= ~(static_cast<LONG_PTR>(SS_LEFT) | SS_CENTER | SS_RIGHT);
                        st |= (align == core::text_alignment::center ? SS_CENTER
                               : align == core::text_alignment::end  ? SS_RIGHT
                                                                     : SS_LEFT);
                        SetWindowLongPtrW(hwnd_, GWL_STYLE, st);
                    }
                }
                else if (kind_ == core::control_kind::button || kind_ == core::control_kind::image_button)
                {
                    if (dirty_mask.test(core::prop_id::text))
                    {
                        display_text_ = owner.text();
                        SetWindowTextW(hwnd_, to_wide_checked(display_text_).c_str());
                    }
                }
                else if (kind_ == core::control_kind::entry || kind_ == core::control_kind::entry_cell ||
                         kind_ == core::control_kind::search_bar || kind_ == core::control_kind::editor)
                {
                    if (dirty_mask.test(core::prop_id::text) || dirty_mask.test(core::prop_id::placeholder))
                    {
                        display_text_ =
                            !owner.text().empty() ? owner.text() : owner.get<std::string>(core::prop_id::placeholder);
                    }
                }
                if (dirty_mask.test(core::prop_id::font_size) || dirty_mask.test(core::prop_id::font_attributes) ||
                    dirty_mask.test(core::prop_id::font_family) ||
                    dirty_mask.test(core::prop_id::line_break_mode_prop) || dirty_mask.test(core::prop_id::max_lines) ||
                    dirty_mask.test(core::prop_id::padding) ||
                    dirty_mask.test(core::prop_id::border_width) ||
                    dirty_mask.test(core::prop_id::character_spacing) ||
                    dirty_mask.test(core::prop_id::horizontal_options))
                {
                    font_size_ = owner.is_prop_set(core::prop_id::font_size)
                                     ? owner.get<double>(core::prop_id::font_size)
                                     : 14.0;
                    font_attrs_ = owner.is_prop_set(core::prop_id::font_attributes)
                                      ? owner.get<core::font_attributes>(core::prop_id::font_attributes)
                                      : core::font_attributes::none;
                    font_family_ = owner.get<std::string>(core::prop_id::font_family);
                    line_break_mode_ = owner.get<core::line_break_mode>(core::prop_id::line_break_mode_prop);
                    max_lines_ = owner.is_prop_set(core::prop_id::max_lines)
                                     ? owner.get<std::int32_t>(core::prop_id::max_lines)
                                     : -1;
                    padding_ = owner.padding();
                    border_width_ = owner.get<double>(core::prop_id::border_width);
                    character_spacing_ = owner.is_prop_set(core::prop_id::character_spacing)
                                             ? owner.get<double>(core::prop_id::character_spacing)
                                             : 0.0;
                    h_fill_ = owner.get<core::layout_options>(core::prop_id::horizontal_options).alignment ==
                              core::layout_alignment::fill;
                }
                if ((kind_ == core::control_kind::image || kind_ == core::control_kind::image_button ||
                     kind_ == core::control_kind::button) &&
                    (dirty_mask.test(core::prop_id::source) || dirty_mask.test(core::prop_id::image_source_prop)))
                {
                    const auto& sa = owner.get<core::image_source_spec>(core::prop_id::source);
                    const auto& sb = owner.get<core::image_source_spec>(core::prop_id::image_source_prop);
                    image_size_ = probe_image_source_size(context_, sa, sb, is_font_image_);
                }
                if (kind_ == core::control_kind::entry || kind_ == core::control_kind::entry_cell ||
                         kind_ == core::control_kind::search_bar || kind_ == core::control_kind::editor)
                {
                    if (dirty_mask.test(core::prop_id::text))
                    {
                        const std::wstring wide = to_wide_checked(owner.text());
                        const int cur_len = GetWindowTextLengthW(hwnd_);
                        std::wstring cur_buf(static_cast<std::size_t>(std::max(0, cur_len)) + 1U, L'\0');
                        const int copied = GetWindowTextW(hwnd_, cur_buf.data(), static_cast<int>(cur_buf.size()));
                        if (copied >= 0)
                        {
                            cur_buf.resize(static_cast<std::size_t>(copied));
                        }
                        if (cur_buf != wide)
                        {
                            g_suppress_text_changed = true;
                            SetWindowTextW(hwnd_, wide.c_str());
                            g_suppress_text_changed = false;
                        }
                    }
                    if (dirty_mask.test(core::prop_id::placeholder) && kind_ != core::control_kind::editor)
                    {
                        const std::wstring ph = to_wide_checked(owner.get<std::string>(core::prop_id::placeholder));
                        SendMessageW(hwnd_, EM_SETCUEBANNER, FALSE, reinterpret_cast<LPARAM>(ph.c_str()));
                    }
                    if (dirty_mask.test(core::prop_id::is_password) && kind_ != core::control_kind::editor)
                    {
                        const wchar_t pch = owner.get<bool>(core::prop_id::is_password) ? L'\x25CF' : L'\0';
                        SendMessageW(hwnd_, EM_SETPASSWORDCHAR, static_cast<WPARAM>(pch), 0);
                    }
                    if (dirty_mask.test(core::prop_id::is_read_only))
                    {
                        SendMessageW(hwnd_, EM_SETREADONLY,
                                     owner.get<bool>(core::prop_id::is_read_only) ? TRUE : FALSE, 0);
                    }
                }

                if (kind_ == core::control_kind::slider)
                {
                    if (dirty_mask.test(core::prop_id::minimum) || dirty_mask.test(core::prop_id::maximum))
                    {
                        const int mn = static_cast<int>(std::lround(owner.get<double>(core::prop_id::minimum) * 100.0));
                        const int mx = std::max(
                            mn + 1, static_cast<int>(std::lround(owner.get<double>(core::prop_id::maximum) * 100.0)));
                        SendMessageW(hwnd_, TBM_SETRANGEMIN, FALSE, static_cast<LPARAM>(mn));
                        SendMessageW(hwnd_, TBM_SETRANGEMAX, TRUE, static_cast<LPARAM>(mx));
                    }
                    if (dirty_mask.test(core::prop_id::value))
                    {
                        const int val = static_cast<int>(std::lround(owner.get<double>(core::prop_id::value) * 100.0));
                        SendMessageW(hwnd_, TBM_SETPOS, TRUE, static_cast<LPARAM>(val));
                    }
                }
                else if (kind_ == core::control_kind::stepper)
                {
                    if (dirty_mask.test(core::prop_id::minimum) || dirty_mask.test(core::prop_id::maximum))
                    {
                        const int mn = static_cast<int>(std::lround(owner.get<double>(core::prop_id::minimum)));
                        const int mx =
                            std::max(mn + 1, static_cast<int>(std::lround(owner.get<double>(core::prop_id::maximum))));
                        SendMessageW(hwnd_, UDM_SETRANGE32, static_cast<WPARAM>(mn), static_cast<LPARAM>(mx));
                    }
                    if (dirty_mask.test(core::prop_id::value))
                    {
                        const int val = static_cast<int>(std::lround(owner.get<double>(core::prop_id::value)));
                        SendMessageW(hwnd_, UDM_SETPOS32, 0, static_cast<LPARAM>(val));
                    }
                }
                else if (kind_ == core::control_kind::progress_bar && dirty_mask.test(core::prop_id::progress))
                {
                    const int pos = static_cast<int>(
                        std::lround(std::clamp(owner.get<double>(core::prop_id::progress), 0.0, 1.0) * 1000.0));
                    SendMessageW(hwnd_, PBM_SETPOS, static_cast<WPARAM>(pos), 0);
                }
                else if (kind_ == core::control_kind::activity_indicator && dirty_mask.test(core::prop_id::is_running))
                {
                    SendMessageW(hwnd_, PBM_SETMARQUEE, owner.get<bool>(core::prop_id::is_running) ? TRUE : FALSE, 30);
                }
                else if ((kind_ == core::control_kind::check_box || kind_ == core::control_kind::radio_button) &&
                         dirty_mask.test(core::prop_id::is_checked))
                {
                    SendMessageW(hwnd_, BM_SETCHECK,
                                 owner.get<bool>(core::prop_id::is_checked) ? BST_CHECKED : BST_UNCHECKED, 0);
                }
                else if ((kind_ == core::control_kind::switch_control || kind_ == core::control_kind::switch_cell) &&
                         (dirty_mask.test(core::prop_id::is_toggled) || dirty_mask.test(core::prop_id::is_on)))
                {
                    const bool active = owner.is_prop_set(core::prop_id::is_on)
                                            ? owner.get<bool>(core::prop_id::is_on)
                                            : owner.get<bool>(core::prop_id::is_toggled);
                    SendMessageW(hwnd_, BM_SETCHECK, active ? BST_CHECKED : BST_UNCHECKED, 0);
                }
                else if (kind_ == core::control_kind::picker)
                {
                    if (dirty_mask.test(core::prop_id::items) || dirty_mask.test(core::prop_id::items_source))
                    {
                        SendMessageW(hwnd_, CB_RESETCONTENT, 0, 0);
                        const auto& list = !owner.get<core::string_list>(core::prop_id::items).empty()
                                               ? owner.get<core::string_list>(core::prop_id::items)
                                               : owner.get<core::string_list>(core::prop_id::items_source);
                        for (const auto& item : list)
                        {
                            const std::wstring w = to_wide_checked(item);
                            SendMessageW(hwnd_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(w.c_str()));
                        }
                    }
                    if (dirty_mask.test(core::prop_id::selected_index))
                    {
                        const auto idx = owner.get<std::int32_t>(core::prop_id::selected_index);
                        SendMessageW(hwnd_, CB_SETCURSEL, static_cast<WPARAM>(idx >= 0 ? idx : -1), 0);
                    }
                    if (dirty_mask.test(core::prop_id::title))
                    {
                        has_title_ = !owner.get<std::string>(core::prop_id::title).empty();
                    }
                }
                if (kind_ == core::control_kind::text_cell && dirty_mask.test(core::prop_id::detail))
                {
                    has_detail_ = !owner.get<std::string>(core::prop_id::detail).empty();
                }
                if (kind_ == core::control_kind::entry_cell && dirty_mask.test(core::prop_id::cell_label))
                {
                    has_cell_label_ = !owner.get<std::string>(core::prop_id::cell_label).empty();
                }
            }

            [[nodiscard]] gfx::size measure(double width_constraint, double height_constraint) override
            {
                if (kind_ == core::control_kind::box_view)
                {
                    return {40.0, 40.0};
                }
                if (kind_ == core::control_kind::web_view || kind_ == core::control_kind::hybrid_web_view)
                {
                    return {300.0, 200.0};
                }
                if (kind_ == core::control_kind::activity_indicator)
                {
                    return {32.0, 32.0};
                }
                if (kind_ == core::control_kind::image)
                {
                    double iw = image_size_.width;
                    double ih = image_size_.height;
                    if (iw <= 0.0 || ih <= 0.0)
                    {
                        return {0.0, 0.0};
                    }
                    double s = 1.0;
                    if (is_font_image_)
                    {
                        const bool fin_w = std::isfinite(width_constraint);
                        const bool fin_h = std::isfinite(height_constraint);
                        if (fin_w && fin_h)
                        {
                            s = std::min(width_constraint / iw, height_constraint / ih);
                        }
                        else if (fin_w)
                        {
                            s = width_constraint / iw;
                        }
                        else if (fin_h)
                        {
                            s = height_constraint / ih;
                        }
                        else
                        {
                            s = 1.0;
                        }
                    }
                    else
                    {
                        const bool fin_w = std::isfinite(width_constraint);
                        const bool fin_h = std::isfinite(height_constraint);
                        if (fin_w && !fin_h && h_fill_)
                        {
                            s = width_constraint / iw;
                        }
                        else
                        {
                            const double sw = fin_w ? (width_constraint / iw) : 1.0;
                            const double sh = fin_h ? (height_constraint / ih) : 1.0;
                            s = std::min({1.0, sw, sh});
                        }
                    }
                    return {std::round(iw * std::max(0.0, s)), std::round(ih * std::max(0.0, s))};
                }
                if (kind_ == core::control_kind::image_button)
                {
                    const double iw = image_size_.width > 0.0 ? image_size_.width : 0.0;
                    const double ih = image_size_.height > 0.0 ? image_size_.height : 0.0;
                    const double pad_x = padding_.left + padding_.right;
                    const double pad_y = padding_.top + padding_.bottom;
                    const double eff_ib_bw = border_width_ > 0.0 ? border_width_ : 1.0;
                    const double bw_extra = 2.0 * eff_ib_bw;
                    return {iw + pad_x + bw_extra, ih + pad_y + bw_extra};
                }

                double w = 0.0;
                double h = 0.0;
                std::wstring wide = to_wide_checked(display_text_);
                if (wide.empty() && hwnd_ != nullptr && IsWindow(hwnd_) != FALSE)
                {
                    const int len = GetWindowTextLengthW(hwnd_);
                    if (len > 0)
                    {
                        wide.resize(static_cast<std::size_t>(len) + 1U, L'\0');
                        const int copied = GetWindowTextW(hwnd_, wide.data(), static_cast<int>(wide.size()));
                        if (copied > 0)
                        {
                            wide.resize(static_cast<std::size_t>(copied));
                        }
                        else
                        {
                            wide.clear();
                        }
                    }
                }
                const bool has_btn_icon = (kind_ == core::control_kind::button) && image_size_.width > 0.0 &&
                                          image_size_.height > 0.0;
                const double eff_btn_bw = (kind_ == core::control_kind::button)
                                              ? (border_width_ > 0.0 ? border_width_ : 1.0)
                                              : std::max(0.0, border_width_);
                const double extra_w =
                    (kind_ == core::control_kind::button)
                        ? ((padding_.left + padding_.right > 0.0 ? (padding_.left + padding_.right) : 22.0) +
                           2.0 * eff_btn_bw)
                        : 0.0;
                const double extra_h =
                    (kind_ == core::control_kind::button)
                        ? ((padding_.top + padding_.bottom > 0.0 ? (padding_.top + padding_.bottom) : 11.0) +
                           2.0 * eff_btn_bw)
                        : 0.0;

                if (!wide.empty())
                {
                    if (IDWriteFactory* const dw = shared_dwrite_factory())
                    {
                        const FLOAT fs = static_cast<FLOAT>(
                            std::isfinite(font_size_) && font_size_ > 0.0 ? font_size_ : 14.0);
                        const auto bits = static_cast<std::uint8_t>(font_attrs_);
                        const DWRITE_FONT_WEIGHT wt =
                            (bits & static_cast<std::uint8_t>(core::font_attributes::bold)) != 0U
                                ? DWRITE_FONT_WEIGHT_BOLD
                                : DWRITE_FONT_WEIGHT_NORMAL;
                        const DWRITE_FONT_STYLE st =
                            (bits & static_cast<std::uint8_t>(core::font_attributes::italic)) != 0U
                                ? DWRITE_FONT_STYLE_ITALIC
                                : DWRITE_FONT_STYLE_NORMAL;
                        const std::wstring custom_fam = !font_family_.empty() ? to_wide_checked(font_family_) : std::wstring{};
                        const std::wstring eff_fam =
                            (custom_fam.empty() && !display_text_.empty() &&
                             (kind_ == core::control_kind::editor || kind_ == core::control_kind::entry))
                                ? std::wstring(L"Segoe UI Variable Small")
                                : custom_fam;
                        com_ptr<IDWriteTextFormat> fmt = create_winui_text_format(dw, eff_fam, wt, st, fs);
                        if (fmt)
                        {
                            const bool no_wrap = (line_break_mode_ == core::line_break_mode::no_wrap ||
                                                  line_break_mode_ == core::line_break_mode::head_truncation ||
                                                  line_break_mode_ == core::line_break_mode::middle_truncation ||
                                                  line_break_mode_ == core::line_break_mode::tail_truncation);
                            (void)fmt->SetWordWrapping(no_wrap ? DWRITE_WORD_WRAPPING_NO_WRAP
                                                               : DWRITE_WORD_WRAPPING_WRAP);
                            const FLOAT avail_w =
                                std::isfinite(width_constraint)
                                    ? static_cast<FLOAT>(std::max(1.0, width_constraint - extra_w))
                                    : 65536.0F;
                            const FLOAT avail_h =
                                std::isfinite(height_constraint)
                                    ? static_cast<FLOAT>(std::max(1.0, height_constraint - extra_h))
                                    : 65536.0F;
                            com_ptr<IDWriteTextLayout> layout;
                            const HRESULT m_layout_hr = dw->CreateTextLayout(wide.c_str(), static_cast<UINT32>(wide.size()),
                                                                             fmt.get(), avail_w, avail_h, layout.put());
                            if (SUCCEEDED(m_layout_hr) && layout)
                            {
                                if (!wide.empty())
                                {
                                    com_ptr<IDWriteTextLayout1> pk_layout1;
                                    if (SUCCEEDED(layout->QueryInterface(__uuidof(IDWriteTextLayout1),
                                                                         pk_layout1.put_void())) &&
                                        pk_layout1)
                                    {
                                        (void)pk_layout1->SetPairKerning(
                                            TRUE, DWRITE_TEXT_RANGE{0U, static_cast<UINT32>(wide.size())});
                                    }
                                }
                                if (kind_ != core::control_kind::radio_button && character_spacing_ > 0.0 &&
                                    std::isfinite(character_spacing_))
                                {
                                    com_ptr<IDWriteTextLayout1> layout1;
                                    if (SUCCEEDED(layout->QueryInterface(__uuidof(IDWriteTextLayout1),
                                                                         layout1.put_void())) &&
                                        layout1)
                                    {
                                        const DWRITE_TEXT_RANGE all{0U, static_cast<UINT32>(wide.size())};
                                        (void)layout1->SetCharacterSpacing(
                                            0.0F,
                                            static_cast<FLOAT>(std::round(character_spacing_ * 62.4) * 0.001 * fs),
                                            0.0F, all);
                                    }
                                }
                                if ((kind_ == core::control_kind::label || kind_ == core::control_kind::text_cell) &&
                                    !formatted_spans_.empty())
                                {
                                    UINT32 pos = 0U;
                                    for (const auto& sp : formatted_spans_)
                                    {
                                        const std::wstring sw = to_wide_checked(sp.text);
                                        const UINT32 slen = static_cast<UINT32>(sw.size());
                                        if (slen > 0U && pos + slen <= wide.size())
                                        {
                                            const DWRITE_TEXT_RANGE dr{pos, slen};
                                            if (sp.font_size > 0.0 && std::isfinite(sp.font_size))
                                            {
                                                (void)layout->SetFontSize(static_cast<FLOAT>(sp.font_size), dr);
                                            }
                                            const auto spb = static_cast<std::uint8_t>(sp.font_attrs);
                                            if ((spb & static_cast<std::uint8_t>(core::font_attributes::bold)) != 0U)
                                            {
                                                (void)layout->SetFontWeight(DWRITE_FONT_WEIGHT_BOLD, dr);
                                            }
                                            if ((spb & static_cast<std::uint8_t>(core::font_attributes::italic)) != 0U)
                                            {
                                                (void)layout->SetFontStyle(DWRITE_FONT_STYLE_ITALIC, dr);
                                            }
                                            if (!sp.font_family.empty())
                                            {
                                                const std::wstring wf =
                                                    resolve_win_font_family(to_wide_checked(sp.font_family));
                                                if (!wf.empty())
                                                {
                                                    (void)layout->SetFontFamilyName(wf.c_str(), dr);
                                                }
                                            }
                                            if (sp.font_size > 0.0 && std::isfinite(sp.font_size) &&
                                                sp.font_family.empty() && eff_fam.empty() &&
                                                st == DWRITE_FONT_STYLE_NORMAL &&
                                                (spb & static_cast<std::uint8_t>(core::font_attributes::italic)) == 0U)
                                            {
                                                com_ptr<IDWriteTextLayout4> layout4;
                                                if (SUCCEEDED(layout->QueryInterface(__uuidof(IDWriteTextLayout4),
                                                                                     layout4.put_void())) &&
                                                    layout4)
                                                {
                                                    const FLOAT sp_fs_f = static_cast<FLOAT>(sp.font_size);
                                                    const FLOAT sp_opsz = std::clamp(sp_fs_f * 0.75F, 5.0F, 36.0F);
                                                    const DWRITE_FONT_WEIGHT sp_wt =
                                                        ((spb & static_cast<std::uint8_t>(core::font_attributes::bold)) !=
                                                         0U)
                                                            ? DWRITE_FONT_WEIGHT_BOLD
                                                            : wt;
                                                    const DWRITE_FONT_AXIS_VALUE sp_axes[2] = {
                                                        {DWRITE_FONT_AXIS_TAG_WEIGHT, static_cast<FLOAT>(sp_wt)},
                                                        {DWRITE_FONT_AXIS_TAG_OPTICAL_SIZE, sp_opsz},
                                                    };
                                                    (void)layout4->SetFontAxisValues(sp_axes, 2U, dr);
                                                }
                                            }
                                            if (std::abs(sp.character_spacing) > 1e-6 &&
                                                std::isfinite(sp.character_spacing))
                                            {
                                                com_ptr<IDWriteTextLayout1> layout1;
                                                if (SUCCEEDED(layout->QueryInterface(__uuidof(IDWriteTextLayout1),
                                                                                     layout1.put_void())) &&
                                                    layout1)
                                                {
                                                    const double sp_fs =
                                                        (sp.font_size > 0.0 && std::isfinite(sp.font_size))
                                                            ? sp.font_size
                                                            : static_cast<double>(fs);
                                                    const double sp_cs_dip =
                                                        std::round(sp.character_spacing * 62.4) * 0.001 * sp_fs;
                                                    const FLOAT sp_cs_ideal =
                                                        static_cast<FLOAT>(std::round(sp_cs_dip * 300.0) / 300.0);
                                                    (void)layout1->SetCharacterSpacing(0.0F, sp_cs_ideal, 0.0F, dr);
                                                }
                                            }
                                        }
                                        pos += slen;
                                    }
                                }
                                DWRITE_TEXT_METRICS tm{};
                                if (SUCCEEDED(layout->GetMetrics(&tm)))
                                {
                                    w = static_cast<double>(std::ceil(tm.widthIncludingTrailingWhitespace));
                                    h = (tm.lineCount <= 1U && font_size_ >= 11.0 && font_size_ <= 14.0 &&
                                         formatted_spans_.empty())
                                            ? static_cast<double>(std::floor(tm.height + 0.4F))
                                            : static_cast<double>(std::ceil(tm.height));
                                    if ((kind_ == core::control_kind::label || kind_ == core::control_kind::text_cell) &&
                                        max_lines_ > 0 && tm.lineCount > static_cast<UINT32>(max_lines_))
                                    {
                                        std::vector<DWRITE_LINE_METRICS> lms(tm.lineCount);
                                        UINT32 actual_lines = 0U;
                                        if (SUCCEEDED(layout->GetLineMetrics(lms.data(), tm.lineCount, &actual_lines)) &&
                                            actual_lines >= static_cast<UINT32>(max_lines_))
                                        {
                                            FLOAT sum_h = 0.0F;
                                            for (UINT32 li = 0U; li < static_cast<UINT32>(max_lines_); ++li)
                                            {
                                                sum_h += lms[li].height;
                                            }
                                            h = static_cast<double>(std::ceil(sum_h));
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
                if (has_btn_icon)
                {
                    const double gap = !wide.empty() ? 10.0 : 0.0;
                    w = image_size_.width + gap + w;
                    h = std::max(image_size_.height, h);
                }
                switch (kind_)
                {
                    case core::control_kind::button:
                        w = std::max(w + extra_w, 24.0);
                        h = std::max(h + extra_h, 32.0);
                        break;
                    case core::control_kind::entry_cell:
                        w = std::max(w + 20.0, 200.0);
                        h = has_cell_label_ ? 57.0 : 32.0;
                        break;
                    case core::control_kind::text_cell:
                        w = std::max(w, 200.0);
                        h = has_detail_ ? 40.0 : 32.0;
                        break;
                    case core::control_kind::search_bar:
                    case core::control_kind::entry:
                    case core::control_kind::editor:
                        w = std::max(w + 20.0, 120.0);
                        h = std::max(h + 13.0, 32.0);
                        break;
                    case core::control_kind::slider:
                        w = std::max(w, 100.0);
                        h = std::max(h, 32.0);
                        break;
                    case core::control_kind::check_box:
                        w = std::max(w, 120.0);
                        h = std::max(h, 32.0);
                        break;
                    case core::control_kind::switch_control:
                        w = std::max(w, 40.0);
                        h = std::max(h, 40.0);
                        break;
                    case core::control_kind::switch_cell:
                        w = std::max(w, 200.0);
                        h = std::max(h, 40.0);
                        break;
                    case core::control_kind::radio_button:
                    {
                        const double bw2 = 2.0 * std::max(0.0, border_width_);
                        w = std::max(w + 38.0 + bw2, 120.0);
                        h = std::max(h + 8.0 + bw2, 32.0 + bw2);
                        break;
                    }
                    case core::control_kind::progress_bar:
                        w = std::max(w, 100.0);
                        h = std::max(h, 3.0);
                        break;
                    case core::control_kind::stepper:
                        w = std::max(w, 88.0);
                        h = std::max(h, 32.0);
                        break;
                    case core::control_kind::picker:
                        w = std::max(w + 28.0, 110.0);
                        h = std::max(h + 12.0, has_title_ ? 59.0 : 32.0);
                        break;
                    case core::control_kind::date_picker:
                        w = std::max(w + 44.0, 90.0);
                        h = std::max(h + 12.0, 32.0);
                        break;
                    case core::control_kind::time_picker:
                        w = std::max(w + 28.0, 110.0);
                        h = std::max(h + 11.0, 30.0);
                        break;
                    default:
                        w += extra_w;
                        if (kind_ == core::control_kind::label || kind_ == core::control_kind::text_cell)
                        {
                            h = (h > 0.0) ? (h + extra_h) : 19.0;
                        }
                        else
                        {
                            h = std::max(h + extra_h, 0.0);
                        }
                        break;
                }
                return {w, h};
            }

            void arrange(gfx::rect bounds) override
            {
                if (hwnd_ == nullptr || IsWindow(hwnd_) == FALSE)
                {
                    return;
                }
                const int x = static_cast<int>(std::lround(bounds.x));
                const int y = static_cast<int>(std::lround(bounds.y));
                const int w = std::max(0, static_cast<int>(std::lround(bounds.width)));
                const int h = std::max(0, static_cast<int>(std::lround(bounds.height)));
                const int ah = (kind_ == core::control_kind::picker) ? std::max(h, 160) : h;
                MoveWindow(hwnd_, x, y, w, ah, TRUE);
            }

            void insert_child_peer(std::size_t index, native_peer& child) override
            {
                (void)index;
                auto& wchild = static_cast<winui3_peer&>(child);
                if (hwnd_ != nullptr && wchild.hwnd_ != nullptr && IsWindow(hwnd_) != FALSE &&
                    IsWindow(wchild.hwnd_) != FALSE)
                {
                    SetParent(wchild.hwnd_, hwnd_);
                }
            }

            void remove_child_peer(native_peer& child) override
            {
                auto& wchild = static_cast<winui3_peer&>(child);
                if (wchild.hwnd_ != nullptr && IsWindow(wchild.hwnd_) != FALSE &&
                    GetParent(wchild.hwnd_) == hwnd_)
                {
                    SetParent(wchild.hwnd_, get_parking_hwnd());
                }
            }

            void set_window_content_peer(native_peer* content) override
            {
                if (hwnd_ == nullptr || IsWindow(hwnd_) == FALSE || content == nullptr)
                {
                    return;
                }
                auto* const wchild = static_cast<winui3_peer*>(content);
                if (wchild->hwnd_ != nullptr && IsWindow(wchild->hwnd_) != FALSE)
                {
                    SetParent(wchild->hwnd_, hwnd_);
                }
            }

            [[nodiscard]] bool swipe_view_ignores_content_margin() const noexcept override
            {
                return kind_ == core::control_kind::swipe_view;
            }

            [[nodiscard]] double swipe_view_min_height() const noexcept override
            {
                return (kind_ == core::control_kind::swipe_view) ? 40.0 : 0.0;
            }

            [[nodiscard]] double section_header_height() const noexcept override
            {
                return (kind_ == core::control_kind::table_section) ? 57.0 : 40.0;
            }

            [[nodiscard]] double table_section_spacing() const noexcept override
            {
                return 2.0;
            }

            [[nodiscard]] gfx::thickness view_cell_padding() const noexcept override
            {
                return (kind_ == core::control_kind::view_cell) ? gfx::thickness{0.0, 2.0, 0.0, 2.0} : gfx::thickness{};
            }

            [[nodiscard]] void* native_widget_handle() const noexcept override
            {
                return static_cast<void*>(hwnd_);
            }

        private:
            core::control_kind kind_;
            core::node_handle handle_{};
            ui::ui_context* context_{nullptr};
            std::uintptr_t ctx_token_{0U};
            HWND hwnd_{nullptr};
            double font_size_{14.0};
            core::font_attributes font_attrs_{core::font_attributes::none};
            std::string font_family_;
            core::line_break_mode line_break_mode_{core::line_break_mode::word_wrap};
            std::int32_t max_lines_{-1};
            gfx::thickness padding_{};
            double border_width_{0.0};
            double character_spacing_{0.0};
            core::formatted_text_spans formatted_spans_;
            std::string display_text_;
            gfx::size image_size_{};
            bool is_font_image_{false};
            bool h_fill_{true};
            bool has_title_{false};
            bool has_detail_{false};
            bool has_cell_label_{false};
        };

        class winui3_peer_factory final : public ui::native_peer_factory
        {
        public:
            [[nodiscard]] std::unique_ptr<ui::native_peer> create_peer(core::control_kind kind) override
            {
                return std::make_unique<winui3_peer>(kind);
            }
        };

        class winui3_dispatcher final : public core::dispatcher
        {
        public:
            explicit winui3_dispatcher(HWND msg_hwnd, DWORD ui_thread_id) noexcept
                : msg_hwnd_(msg_hwnd), ui_thread_id_(ui_thread_id)
            {
            }

            [[nodiscard]] bool is_on_ui_thread() const noexcept override
            {
                return GetCurrentThreadId() == ui_thread_id_;
            }

            void post(core::move_only_function<void()> fn) override
            {
                if (!fn || msg_hwnd_ == nullptr || IsWindow(msg_hwnd_) == FALSE)
                {
                    return;
                }
                auto* const heap_fn = new core::move_only_function<void()>(std::move(fn));
                if (PostMessageW(msg_hwnd_, k_wm_post_callback, 0, reinterpret_cast<LPARAM>(heap_fn)) == FALSE)
                {
                    delete heap_fn;
                }
            }

        private:
            HWND msg_hwnd_{nullptr};
            DWORD ui_thread_id_{0U};
        };

        class winui3_frame_clock final : public core::frame_clock
        {
        public:
            explicit winui3_frame_clock(HWND msg_hwnd) noexcept : msg_hwnd_(msg_hwnd) {}

            ~winui3_frame_clock() override
            {
                winui3_frame_clock::stop();
            }

            void start() override
            {
                if (running_ || msg_hwnd_ == nullptr || IsWindow(msg_hwnd_) == FALSE)
                {
                    return;
                }
                running_ = true;
                SetWindowLongPtrW(msg_hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
                SetTimer(msg_hwnd_, k_frame_timer_id, 16U, nullptr);
            }

            void stop() override
            {
                running_ = false;
                if (msg_hwnd_ != nullptr && IsWindow(msg_hwnd_) != FALSE)
                {
                    KillTimer(msg_hwnd_, k_frame_timer_id);
                    SetWindowLongPtrW(msg_hwnd_, GWLP_USERDATA, 0);
                }
            }

            [[nodiscard]] bool is_running() const noexcept override
            {
                return running_;
            }

        private:
            HWND msg_hwnd_{nullptr};
            bool running_{false};
        };
    } // namespace

    std::unique_ptr<platform_runtime> create_platform_runtime()
    {
        ensure_window_classes_and_controls();
        const HINSTANCE hinst = GetModuleHandleW(nullptr);
        HWND msg_hwnd = CreateWindowExW(
            0, k_msg_class, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, hinst, nullptr);
        const DWORD ui_tid = GetCurrentThreadId();
        auto msg_owner = std::shared_ptr<void>(msg_hwnd, [](void* p) {
            HWND h = static_cast<HWND>(p);
            if (h != nullptr && IsWindow(h) != FALSE)
            {
                DestroyWindow(h);
            }
        });
        auto quit_flag = std::make_shared<std::atomic<bool>>(false);

        auto rt = std::make_unique<platform_runtime>();
        rt->backend_name = "windows_winui3";
        rt->title_bar_content_margin = {0.0, 0.0, 150.0, 0.0};
        rt->collection_group_header_inset = {12.0, 8.0, 12.0, 18.0};
        rt->collection_group_header_min_height = 48.0;
        rt->collection_empty_group_header_height = 0.0;
        rt->collection_ungrouped_items_top_inset = 0.0;
        rt->collection_pin_footer_to_bottom = true;
        rt->collection_horizontal_grid_uniform_first_width = true;
        rt->collection_horizontal_grid_min_row_height = 44.0;
        rt->collection_grid_group_footer_as_item = true;
        rt->named_font_large = 32.0;
        rt->activity_indicator_min_size = 16.0;
        rt->check_box_min_width = 120.0;
        rt->default_empty_view_font_size = 14.0;
        rt->dispatcher = std::make_unique<winui3_dispatcher>(msg_hwnd, ui_tid);
        rt->frame_clock = std::make_unique<winui3_frame_clock>(msg_hwnd);
        rt->peer_factory = std::make_unique<winui3_peer_factory>();
        rt->request_quit = [msg_hwnd, ui_tid, quit_flag, msg_owner]() {
            (void)msg_owner;
            quit_flag->store(true, std::memory_order_release);
            if (GetCurrentThreadId() == ui_tid)
            {
                PostQuitMessage(0);
            }
            else if (msg_hwnd != nullptr && IsWindow(msg_hwnd) != FALSE)
            {
                PostThreadMessageW(ui_tid, WM_QUIT, 0, 0);
            }
        };
        rt->run_loop = [quit_flag, msg_owner](const std::function<void()>& on_ready) -> int {
            (void)msg_owner;
            if (on_ready)
            {
                on_ready();
            }
            MSG msg{};
            while (!quit_flag->load(std::memory_order_acquire))
            {
                const BOOL rc = GetMessageW(&msg, nullptr, 0U, 0U);
                if (rc <= 0)
                {
                    break;
                }
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            return 0;
        };
        rt->capture_png = [](ui::node& root, gfx::size viewport, double top_inset, double scale, bool dark_theme,
                             std::string_view png_path, double ui_scale, double bottom_inset) -> bool {
            if (png_path.empty() || !core::is_valid_utf8(png_path) || core::contains_nul(png_path) ||
                !std::isfinite(viewport.width) || !std::isfinite(viewport.height) || viewport.width <= 0.0 ||
                viewport.height <= 0.0)
            {
                return false;
            }
            const std::wstring wpath = to_wide_checked(png_path);
            if (wpath.empty())
            {
                return false;
            }
            const double safe_scale = std::isfinite(scale) ? std::clamp(scale, 0.25, 4.0) : 1.0;
            const double safe_ui_scale = (std::isfinite(ui_scale) && ui_scale > 0.0) ? ui_scale : 1.0;
            const double safe_inset = std::isfinite(top_inset) ? std::max(0.0, top_inset) : 0.0;
            const double safe_bottom = std::isfinite(bottom_inset) ? std::max(0.0, bottom_inset) : 0.0;

            layout::layout_subtree(
                root, {0.0, safe_inset, viewport.width, std::max(0.0, viewport.height - safe_inset - safe_bottom)});

            const UINT px_w = static_cast<UINT>(std::max(1L, std::lround(viewport.width * safe_scale)));
            const UINT px_h = static_cast<UINT>(std::max(1L, std::lround(viewport.height * safe_scale)));

            com_init_guard com_guard;
            com_ptr<IWICImagingFactory> wic;
            if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                        __uuidof(IWICImagingFactory), wic.put_void())) ||
                !wic)
            {
                return false;
            }
            com_ptr<IWICBitmap> wic_bmp;
            if (FAILED(wic->CreateBitmap(px_w, px_h, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnDemand,
                                         wic_bmp.put())) ||
                !wic_bmp)
            {
                return false;
            }

            com_ptr<IDWriteFactory> dw_factory;
            if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                           reinterpret_cast<IUnknown**>(dw_factory.put()))) ||
                !dw_factory)
            {
                return false;
            }

            D2D1_MATRIX_3X2_F base_xf{};
            base_xf.m11 = static_cast<FLOAT>(safe_scale);
            base_xf.m22 = static_cast<FLOAT>(safe_scale);
            const D2D1_COLOR_F clear_col =
                dark_theme ? D2D1_COLOR_F{32.0F / 255.0F, 32.0F / 255.0F, 32.0F / 255.0F, 1.0F}
                           : D2D1_COLOR_F{1.0F, 1.0F, 1.0F, 1.0F};

            bool rendered_via_warp = false;
            D2D1_FACTORY_OPTIONS fo{};
            com_ptr<ID2D1Factory1> d2d_factory1;
            if (SUCCEEDED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), &fo,
                                            d2d_factory1.put_void())) &&
                d2d_factory1)
            {
                const D3D_FEATURE_LEVEL feature_levels[] = {
                    D3D_FEATURE_LEVEL_11_1,
                    D3D_FEATURE_LEVEL_11_0,
                    D3D_FEATURE_LEVEL_10_1,
                    D3D_FEATURE_LEVEL_10_0,
                };
                com_ptr<ID3D11Device> d3d_dev;
                com_ptr<ID3D11DeviceContext> d3d_ctx;
                com_ptr<IDXGIDevice> dxgi_dev;
                com_ptr<ID2D1Device> d2d_dev;
                com_ptr<ID2D1DeviceContext> d2d_dc;
                com_ptr<ID3D11Texture2D> rt_tex;
                com_ptr<IDXGISurface> dxgi_surf;
                com_ptr<ID2D1Bitmap1> target_bmp;
                D3D11_TEXTURE2D_DESC td{};
                td.Width = px_w;
                td.Height = px_h;
                td.MipLevels = 1U;
                td.ArraySize = 1U;
                td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
                td.SampleDesc.Count = 1U;
                td.SampleDesc.Quality = 0U;
                td.Usage = D3D11_USAGE_DEFAULT;
                td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
                D2D1_BITMAP_PROPERTIES1 bp{};
                bp.pixelFormat.format = DXGI_FORMAT_B8G8R8A8_UNORM;
                bp.pixelFormat.alphaMode = D2D1_ALPHA_MODE_PREMULTIPLIED;
                bp.dpiX = 96.0F;
                bp.dpiY = 96.0F;
                bp.bitmapOptions = D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW;

                if (SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                                feature_levels, static_cast<UINT>(sizeof(feature_levels) / sizeof(feature_levels[0])),
                                                D3D11_SDK_VERSION, d3d_dev.put(), nullptr, d3d_ctx.put())) &&
                    d3d_dev && d3d_ctx &&
                    SUCCEEDED(d3d_dev->QueryInterface(__uuidof(IDXGIDevice), dxgi_dev.put_void())) && dxgi_dev &&
                    SUCCEEDED(d2d_factory1->CreateDevice(dxgi_dev.get(), d2d_dev.put())) && d2d_dev &&
                    SUCCEEDED(d2d_dev->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, d2d_dc.put())) && d2d_dc &&
                    SUCCEEDED(d3d_dev->CreateTexture2D(&td, nullptr, rt_tex.put())) && rt_tex &&
                    SUCCEEDED(rt_tex->QueryInterface(__uuidof(IDXGISurface), dxgi_surf.put_void())) && dxgi_surf &&
                    SUCCEEDED(d2d_dc->CreateBitmapFromDxgiSurface(dxgi_surf.get(), &bp, target_bmp.put())) && target_bmp)
                {
                    d2d_dc->SetTarget(target_bmp.get());
                    d2d_dc->BeginDraw();
                    d2d_dc->SetTransform(&base_xf);
                    d2d_dc->Clear(clear_col);
                    render_node_d2d(d2d_dc.get(), d2d_factory1.get(), dw_factory.get(), wic.get(), root, 0.0, 0.0,
                                    safe_ui_scale, dark_theme);
                    if (FAILED(d2d_dc->EndDraw()))
                    {
                        return false;
                    }
                    d2d_dc->SetTarget(nullptr);
                    target_bmp.reset();
                    d2d_dc.reset();

                    D3D11_TEXTURE2D_DESC sd = td;
                    sd.Usage = D3D11_USAGE_STAGING;
                    sd.BindFlags = 0U;
                    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                    com_ptr<ID3D11Texture2D> staging_tex;
                    if (FAILED(d3d_dev->CreateTexture2D(&sd, nullptr, staging_tex.put())) || !staging_tex)
                    {
                        return false;
                    }
                    d3d_ctx->CopyResource(staging_tex.get(), rt_tex.get());
                    D3D11_MAPPED_SUBRESOURCE mapped{};
                    if (FAILED(d3d_ctx->Map(staging_tex.get(), 0U, D3D11_MAP_READ, 0U, &mapped)) ||
                        mapped.pData == nullptr)
                    {
                        return false;
                    }
                    WICRect lock_rect{0, 0, static_cast<INT>(px_w), static_cast<INT>(px_h)};
                    com_ptr<IWICBitmapLock> wic_lock;
                    UINT dst_stride = 0U;
                    UINT dst_sz = 0U;
                    WICInProcPointer dst_ptr = nullptr;
                    const bool lock_ok =
                        SUCCEEDED(wic_bmp->Lock(&lock_rect, WICBitmapLockWrite, wic_lock.put())) && wic_lock &&
                        SUCCEEDED(wic_lock->GetStride(&dst_stride)) &&
                        SUCCEEDED(wic_lock->GetDataPointer(&dst_sz, &dst_ptr)) && dst_ptr != nullptr;
                    if (lock_ok)
                    {
                        const auto* const src_base = static_cast<const std::uint8_t*>(mapped.pData);
                        const auto row_bytes = static_cast<std::size_t>(px_w) * 4U;
                        for (UINT row = 0U; row < px_h; ++row)
                        {
                            std::memcpy(dst_ptr + static_cast<std::size_t>(row) * dst_stride,
                                        src_base + static_cast<std::size_t>(row) * mapped.RowPitch, row_bytes);
                        }
                    }
                    wic_lock.reset();
                    d3d_ctx->Unmap(staging_tex.get(), 0U);
                    if (!lock_ok)
                    {
                        return false;
                    }
                    rendered_via_warp = true;
                }
            }

            if (!rendered_via_warp)
            {
                com_ptr<ID2D1Factory> d2d_factory;
                if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), nullptr,
                                             d2d_factory.put_void())) ||
                    !d2d_factory)
                {
                    return false;
                }
                D2D1_RENDER_TARGET_PROPERTIES rt_props{};
                rt_props.type = D2D1_RENDER_TARGET_TYPE_SOFTWARE;
                rt_props.pixelFormat.format = DXGI_FORMAT_B8G8R8A8_UNORM;
                rt_props.pixelFormat.alphaMode = D2D1_ALPHA_MODE_PREMULTIPLIED;
                rt_props.dpiX = 96.0F;
                rt_props.dpiY = 96.0F;
                com_ptr<ID2D1RenderTarget> d2d_rt;
                if (FAILED(d2d_factory->CreateWicBitmapRenderTarget(wic_bmp.get(), &rt_props, d2d_rt.put())) || !d2d_rt)
                {
                    return false;
                }
                d2d_rt->BeginDraw();
                d2d_rt->SetTransform(&base_xf);
                d2d_rt->Clear(clear_col);
                render_node_d2d(d2d_rt.get(), d2d_factory.get(), dw_factory.get(), wic.get(), root, 0.0, 0.0,
                                safe_ui_scale, dark_theme);
                if (FAILED(d2d_rt->EndDraw()))
                {
                    return false;
                }
                d2d_rt.reset();
            }

            com_ptr<IWICStream> stream;
            com_ptr<IWICBitmapEncoder> encoder;
            com_ptr<IWICBitmapFrameEncode> frame;
            if (FAILED(wic->CreateStream(stream.put())) || !stream ||
                FAILED(stream->InitializeFromFilename(wpath.c_str(), GENERIC_WRITE)) ||
                FAILED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.put())) || !encoder ||
                FAILED(encoder->Initialize(stream.get(), WICBitmapEncoderNoCache)) ||
                FAILED(encoder->CreateNewFrame(frame.put(), nullptr)) || !frame ||
                FAILED(frame->Initialize(nullptr)) || FAILED(frame->SetSize(px_w, px_h)))
            {
                return false;
            }
            WICPixelFormatGUID pf = GUID_WICPixelFormat32bppPBGRA;
            if (FAILED(frame->SetPixelFormat(&pf)) ||
                FAILED(frame->WriteSource(wic_bmp.get(), nullptr)) ||
                FAILED(frame->Commit()) ||
                FAILED(encoder->Commit()))
            {
                return false;
            }
            return true;
        };
        return rt;
    }
} // namespace natui::hosting
