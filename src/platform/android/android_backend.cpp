#include "natui/hosting/backend.hpp"

#include <jni.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

#include "jni_checked.hpp"
#include "natui/core/charconv_sv.hpp"
#include "natui/core/schema.hpp"
#include "natui/core/utf8.hpp"
#include "natui/gfx/path.hpp"
#include "natui/gfx/svg_document.hpp"
#include "natui/layout/layout_engine.hpp"
#include "natui/os/boundaries.hpp"
#include "natui/ui/node.hpp"

namespace natui::hosting
{
    namespace
    {
        std::atomic<JavaVM*> g_jvm{nullptr};
        jclass g_bridge_class{nullptr};
        std::mutex g_bridge_mutex;

        // Opaque uint64 context token table so raw ui_context pointers never cross JNI directly.
        std::mutex g_ctx_mutex;
        std::unordered_map<std::uint64_t, ui::ui_context*> g_ctx_map;
        std::atomic<std::uint64_t> g_next_ctx_token{1};

        [[nodiscard]] std::uint64_t register_ctx(ui::ui_context* ctx)
        {
            if (ctx == nullptr)
            {
                return 0;
            }
            const std::scoped_lock lock(g_ctx_mutex);
            for (const auto& [tok, ptr] : g_ctx_map)
            {
                if (ptr == ctx)
                {
                    return tok;
                }
            }
            const std::uint64_t tok = g_next_ctx_token.fetch_add(1, std::memory_order_relaxed);
            g_ctx_map.emplace(tok, ctx);
            return tok;
        }

        [[nodiscard]] ui::ui_context* lookup_ctx(std::uint64_t tok)
        {
            if (tok == 0)
            {
                return nullptr;
            }
            const std::scoped_lock lock(g_ctx_mutex);
            const auto it = g_ctx_map.find(tok);
            return it != g_ctx_map.end() ? it->second : nullptr;
        }

        [[nodiscard]] JNIEnv* current_jni_env(bool& attached_here) noexcept
        {
            attached_here = false;
            JavaVM* const jvm = g_jvm.load(std::memory_order_acquire);
            if (jvm == nullptr)
            {
                return nullptr;
            }
            JNIEnv* env = nullptr;
            const jint st = jvm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6);
            if (st == JNI_OK && env != nullptr)
            {
                return env;
            }
            if (st == JNI_EDETACHED)
            {
                if (jvm->AttachCurrentThread(&env, nullptr) == JNI_OK && env != nullptr)
                {
                    attached_here = true;
                    return env;
                }
            }
            return nullptr;
        }

        void detach_if_needed(bool attached_here) noexcept
        {
            if (attached_here)
            {
                if (JavaVM* const jvm = g_jvm.load(std::memory_order_acquire))
                {
                    (void)jvm->DetachCurrentThread();
                }
            }
        }

        [[nodiscard]] jclass get_bridge_class(JNIEnv* env) noexcept
        {
            const std::scoped_lock lock(g_bridge_mutex);
            if (g_bridge_class != nullptr || env == nullptr)
            {
                return g_bridge_class;
            }
            jclass const local = env->FindClass("dev/natui/NatuiBridge");
            if (android_detail::clear_if_exception(env) || local == nullptr)
            {
                return nullptr;
            }
            g_bridge_class = static_cast<jclass>(env->NewGlobalRef(local));
            env->DeleteLocalRef(local);
            return g_bridge_class;
        }

        [[nodiscard]] jstring make_jstring_checked(JNIEnv* env, std::string_view utf8) noexcept
        {
            if (env == nullptr || !core::is_valid_utf8(utf8) || core::contains_nul(utf8))
            {
                return env != nullptr ? env->NewStringUTF("") : nullptr;
            }
            std::string owned(utf8);
            jstring const s = env->NewStringUTF(owned.c_str());
            if (android_detail::clear_if_exception(env))
            {
                return nullptr;
            }
            return s;
        }

        [[nodiscard]] jint to_java_argb(gfx::color c) noexcept
        {
            return static_cast<jint>(c.to_argb());
        }

        [[nodiscard]] jfloatArray make_jfloat_array(JNIEnv* env, const std::vector<float>& vals) noexcept
        {
            if (env == nullptr || vals.empty())
            {
                return nullptr;
            }
            jfloatArray const arr = env->NewFloatArray(static_cast<jsize>(vals.size()));
            if (android_detail::clear_if_exception(env) || arr == nullptr)
            {
                return nullptr;
            }
            env->SetFloatArrayRegion(arr, 0, static_cast<jsize>(vals.size()), vals.data());
            if (android_detail::clear_if_exception(env))
            {
                return nullptr;
            }
            return arr;
        }

        [[nodiscard]] std::string to_lower_alnum_ascii(std::string_view s)
        {
            std::string out;
            out.reserve(s.size());
            for (const char ch : s)
            {
                const auto uc = static_cast<unsigned char>(ch);
                if ((uc >= 'a' && uc <= 'z') || (uc >= '0' && uc <= '9'))
                {
                    out.push_back(static_cast<char>(uc));
                }
                else if (uc >= 'A' && uc <= 'Z')
                {
                    out.push_back(static_cast<char>(uc + ('a' - 'A')));
                }
            }
            return out;
        }

        [[nodiscard]] std::string resolve_font_path(const ui::ui_context* ctx, std::string_view family)
        {
            if (ctx == nullptr || ctx->asset_root.empty() || family.empty())
            {
                return {};
            }
            const std::filesystem::path fonts_dir = std::filesystem::path(ctx->asset_root) / "Fonts";
            std::error_code ec;
            if (!std::filesystem::is_directory(fonts_dir, ec))
            {
                return {};
            }
            const std::string target_norm = to_lower_alnum_ascii(family);
            for (const auto& entry : std::filesystem::directory_iterator(fonts_dir, ec))
            {
                if (ec || !entry.is_regular_file(ec))
                {
                    continue;
                }
                const auto& p = entry.path();
                if (p.extension() == ".ttf" || p.extension() == ".otf")
                {
                    if (to_lower_alnum_ascii(p.stem().string()) == target_norm ||
                        to_lower_alnum_ascii(p.filename().string()) == target_norm)
                    {
                        return p.string();
                    }
                }
            }
            return {};
        }

        [[nodiscard]] bool is_html_extension_ci(const std::filesystem::path& p)
        {
            const std::string ext = p.extension().string();
            if (ext.size() != 4 && ext.size() != 5)
            {
                return false;
            }
            auto lower = [](unsigned char ch) noexcept -> unsigned char {
                return (ch >= 'A' && ch <= 'Z') ? static_cast<unsigned char>(ch + ('a' - 'A')) : ch;
            };
            return ext[0] == '.' && lower(static_cast<unsigned char>(ext[1])) == 'h' &&
                   lower(static_cast<unsigned char>(ext[2])) == 't' &&
                   lower(static_cast<unsigned char>(ext[3])) == 'm' &&
                   (ext.size() == 4 || lower(static_cast<unsigned char>(ext[4])) == 'l');
        }

        [[nodiscard]] bool try_read_local_webview_html(const ui::ui_context* ctx, std::string_view raw_url,
                                                       std::string& out_html)
        {
            out_html.clear();
            if (ctx == nullptr || ctx->asset_root.empty() || raw_url.empty())
            {
                return false;
            }
            if (raw_url.front() == '/' || raw_url.front() == '\\' ||
                raw_url.find("..") != std::string_view::npos ||
                raw_url.find(':') != std::string_view::npos ||
                raw_url.find('\\') != std::string_view::npos)
            {
                return false;
            }
            std::error_code ec;
            const std::filesystem::path raw_root =
                std::filesystem::weakly_canonical(std::filesystem::path(ctx->asset_root) / "Raw", ec);
            if (ec || raw_root.empty() || !std::filesystem::is_directory(raw_root, ec) || ec)
            {
                return false;
            }
            const std::filesystem::path target =
                std::filesystem::weakly_canonical(raw_root / std::filesystem::path(raw_url), ec);
            if (ec || target.empty() || !is_html_extension_ci(target))
            {
                return false;
            }
            const std::filesystem::path rel = std::filesystem::relative(target, raw_root, ec);
            if (ec || rel.empty() || rel.is_absolute())
            {
                return false;
            }
            const auto first_seg = rel.begin();
            if (first_seg == rel.end() || *first_seg == ".." || *first_seg == ".")
            {
                return false;
            }
            if (!std::filesystem::is_regular_file(target, ec) || ec)
            {
                return false;
            }
            const auto fsz = std::filesystem::file_size(target, ec);
            constexpr std::uintmax_t kMaxHtmlBytes = std::uintmax_t{4} * 1024U * 1024U;
            if (ec || fsz == 0 || fsz > kMaxHtmlBytes)
            {
                return false;
            }
            std::ifstream ifs(target, std::ios::binary);
            if (!ifs.is_open())
            {
                return false;
            }
            std::string buf(static_cast<std::size_t>(fsz), '\0');
            if (!ifs.read(buf.data(), static_cast<std::streamsize>(fsz)))
            {
                return false;
            }
            if (!core::is_valid_utf8(buf))
            {
                return false;
            }
            out_html = std::move(buf);
            return true;
        }

        [[nodiscard]] bool try_resolve_hybrid_root_dir(const ui::ui_context* ctx, std::string_view hybrid_root,
                                                       std::string& out_dir)
        {
            out_dir.clear();
            if (ctx == nullptr || ctx->asset_root.empty() || hybrid_root.empty())
            {
                return false;
            }
            if (hybrid_root.front() == '/' || hybrid_root.front() == '\\' ||
                hybrid_root.find("..") != std::string_view::npos ||
                hybrid_root.find(':') != std::string_view::npos ||
                hybrid_root.find('\\') != std::string_view::npos)
            {
                return false;
            }
            std::error_code ec;
            const std::filesystem::path raw_root =
                std::filesystem::weakly_canonical(std::filesystem::path(ctx->asset_root) / "Raw", ec);
            if (ec || raw_root.empty() || !std::filesystem::is_directory(raw_root, ec) || ec)
            {
                return false;
            }
            const std::filesystem::path target_dir =
                std::filesystem::weakly_canonical(raw_root / std::filesystem::path(hybrid_root), ec);
            if (ec || target_dir.empty() || !std::filesystem::is_directory(target_dir, ec) || ec)
            {
                return false;
            }
            const std::filesystem::path rel = std::filesystem::relative(target_dir, raw_root, ec);
            if (ec || rel.empty() || rel.is_absolute())
            {
                return false;
            }
            const auto first_seg = rel.begin();
            if (first_seg == rel.end() || *first_seg == ".." || *first_seg == ".")
            {
                return false;
            }
            if (!std::filesystem::is_regular_file(target_dir / "index.html", ec) || ec)
            {
                return false;
            }
            out_dir = target_dir.string();
            return true;
        }

        struct simple_ymd
        {
            int year{2000};
            int month{1};
            int day{1};
        };

        [[nodiscard]] std::optional<simple_ymd> try_parse_ymd(std::string_view text) noexcept
        {
            if (text.empty())
            {
                return std::nullopt;
            }
            const std::size_t tpos = text.find_first_of(" T");
            if (tpos != std::string_view::npos)
            {
                text = text.substr(0, tpos);
            }
            const char sep = (text.find('-') != std::string_view::npos) ? '-' : '/';
            const std::size_t s1 = text.find(sep);
            const std::size_t s2 = (s1 != std::string_view::npos) ? text.find(sep, s1 + 1) : std::string_view::npos;
            if (s1 == std::string_view::npos || s2 == std::string_view::npos)
            {
                return std::nullopt;
            }
            int a = 0;
            int b = 0;
            int c = 0;
            if (!core::parse_exact_sv(text.substr(0, s1), a) ||
                !core::parse_exact_sv(text.substr(s1 + 1, s2 - s1 - 1), b) ||
                !core::parse_exact_sv(text.substr(s2 + 1), c))
            {
                return std::nullopt;
            }
            simple_ymd out;
            if (s1 == 4)
            {
                out.year = a;
                out.month = b;
                out.day = c;
            }
            else
            {
                out.month = a;
                out.day = b;
                out.year = c;
            }
            if (out.month < 1 || out.month > 12 || out.day < 1 || out.day > 31)
            {
                return std::nullopt;
            }
            return out;
        }

        [[nodiscard]] int compare_ymd(simple_ymd a, simple_ymd b) noexcept
        {
            if (a.year != b.year) return a.year < b.year ? -1 : 1;
            if (a.month != b.month) return a.month < b.month ? -1 : 1;
            if (a.day != b.day) return a.day < b.day ? -1 : 1;
            return 0;
        }

        [[nodiscard]] std::string format_two_digits(int v)
        {
            return (v < 10 ? "0" : "") + std::to_string(v);
        }

        [[nodiscard]] std::string format_maui_date(std::string_view date_text, std::string_view min_text,
                                                   std::string_view max_text, std::string_view fmt)
        {
            simple_ymd d{};
            if (const auto parsed = try_parse_ymd(date_text))
            {
                d = *parsed;
            }
            else
            {
                const std::time_t now = std::time(nullptr);
                std::tm local_tm{};
#if defined(_WIN32)
                (void)localtime_s(&local_tm, &now);
#else
                (void)localtime_r(&now, &local_tm);
#endif
                d.year = local_tm.tm_year + 1900;
                d.month = local_tm.tm_mon + 1;
                d.day = local_tm.tm_mday;
            }
            if (const auto mn = try_parse_ymd(min_text); mn && compare_ymd(d, *mn) < 0)
            {
                d = *mn;
            }
            if (const auto mx = try_parse_ymd(max_text); mx && compare_ymd(d, *mx) > 0)
            {
                d = *mx;
            }

            if (fmt == "yyyy/MM/dd")
            {
                return std::to_string(d.year) + "/" + format_two_digits(d.month) + "/" + format_two_digits(d.day);
            }
            if (fmt == "yyyy-MM-dd")
            {
                return std::to_string(d.year) + "-" + format_two_digits(d.month) + "-" + format_two_digits(d.day);
            }
            if (fmt == "MM/dd/yyyy")
            {
                return format_two_digits(d.month) + "/" + format_two_digits(d.day) + "/" + std::to_string(d.year);
            }
            if (fmt == "dd/MM/yyyy")
            {
                return format_two_digits(d.day) + "/" + format_two_digits(d.month) + "/" + std::to_string(d.year);
            }
            // Default short date style "M/d/yyyy" (MAUI Android en-US default)
            return std::to_string(d.month) + "/" + std::to_string(d.day) + "/" + std::to_string(d.year);
        }

        [[nodiscard]] std::string format_maui_time(std::string_view time_text, std::string_view fmt)
        {
            int h = 0;
            int m = 0;
            int s = 0;
            if (!time_text.empty())
            {
                const std::size_t c1 = time_text.find(':');
                if (c1 != std::string_view::npos && core::parse_exact_sv(time_text.substr(0, c1), h))
                {
                    const std::size_t c2 = time_text.find(':', c1 + 1);
                    if (c2 != std::string_view::npos)
                    {
                        (void)core::parse_exact_sv(time_text.substr(c1 + 1, c2 - c1 - 1), m);
                        (void)core::parse_exact_sv(time_text.substr(c2 + 1), s);
                    }
                    else
                    {
                        (void)core::parse_exact_sv(time_text.substr(c1 + 1), m);
                    }
                }
            }
            h = std::clamp(h, 0, 23);
            m = std::clamp(m, 0, 59);
            s = std::clamp(s, 0, 59);
            const bool pm = h >= 12;
            const int h12 = (h % 12 == 0) ? 12 : (h % 12);

            if (fmt == "HH:mm")
            {
                return format_two_digits(h) + ":" + format_two_digits(m);
            }
            if (fmt == "hh:mm")
            {
                return format_two_digits(h12) + ":" + format_two_digits(m);
            }
            if (fmt == "H:mm")
            {
                return std::to_string(h) + ":" + format_two_digits(m);
            }
            if (fmt == "T")
            {
                return std::to_string(h12) + ":" + format_two_digits(m) + ":" + format_two_digits(s) +
                       (pm ? " PM" : " AM");
            }
            return std::to_string(h12) + ":" + format_two_digits(m) + (pm ? " PM" : " AM");
        }

        [[nodiscard]] std::string resolve_asset_image_path(const ui::ui_context* ctx,
                                                           const core::image_source_spec& sp)
        {
            if (sp.is_font || sp.source.empty() || sp.source.starts_with("http://") ||
                sp.source.starts_with("https://"))
            {
                return {};
            }
            if (ctx == nullptr || ctx->asset_root.empty())
            {
                return {};
            }
            std::error_code ec;
            const std::filesystem::path base = std::filesystem::path(ctx->asset_root) / "Images" / sp.source;
            if (std::filesystem::is_regular_file(base, ec))
            {
                return base.string();
            }
            if (!base.has_extension())
            {
                for (const std::string_view ext : {".png", ".jpg", ".gif", ".svg"})
                {
                    const std::string cand = base.string() + std::string(ext);
                    if (std::filesystem::is_regular_file(cand, ec))
                    {
                        return cand;
                    }
                }
            }
            else
            {
                const std::filesystem::path svg_fb = std::filesystem::path(base).replace_extension(".svg");
                if (std::filesystem::is_regular_file(svg_fb, ec))
                {
                    return svg_fb.string();
                }
            }
            return {};
        }

        void append_gfx_path_ops(const gfx::path& p, std::vector<float>& out)
        {
            const auto& ops = p.operations();
            const auto& pts = p.points();
            std::size_t idx = 0;
            for (const auto op : ops)
            {
                switch (op)
                {
                    case gfx::path_op::move:
                        if (idx < pts.size())
                        {
                            out.push_back(0.0F);
                            out.push_back(static_cast<float>(pts[idx].x));
                            out.push_back(static_cast<float>(pts[idx].y));
                            ++idx;
                        }
                        break;
                    case gfx::path_op::line:
                        if (idx < pts.size())
                        {
                            out.push_back(1.0F);
                            out.push_back(static_cast<float>(pts[idx].x));
                            out.push_back(static_cast<float>(pts[idx].y));
                            ++idx;
                        }
                        break;
                    case gfx::path_op::quad:
                        if (idx + 1 < pts.size())
                        {
                            out.push_back(2.0F);
                            out.push_back(static_cast<float>(pts[idx].x));
                            out.push_back(static_cast<float>(pts[idx].y));
                            out.push_back(static_cast<float>(pts[idx + 1].x));
                            out.push_back(static_cast<float>(pts[idx + 1].y));
                            idx += 2;
                        }
                        break;
                    case gfx::path_op::cubic:
                        if (idx + 2 < pts.size())
                        {
                            out.push_back(3.0F);
                            out.push_back(static_cast<float>(pts[idx].x));
                            out.push_back(static_cast<float>(pts[idx].y));
                            out.push_back(static_cast<float>(pts[idx + 1].x));
                            out.push_back(static_cast<float>(pts[idx + 1].y));
                            out.push_back(static_cast<float>(pts[idx + 2].x));
                            out.push_back(static_cast<float>(pts[idx + 2].y));
                            idx += 3;
                        }
                        break;
                    case gfx::path_op::close:
                        out.push_back(4.0F);
                        break;
                }
            }
        }

        void append_geometry_clip_ops(const core::geometry_spec& g, std::vector<float>& out)
        {
            switch (g.kind)
            {
                case core::geometry_kind::none:
                    break;
                case core::geometry_kind::rectangle:
                    out.push_back(6.0F);
                    out.push_back(static_cast<float>(g.rect.x));
                    out.push_back(static_cast<float>(g.rect.y));
                    out.push_back(static_cast<float>(g.rect.width));
                    out.push_back(static_cast<float>(g.rect.height));
                    break;
                case core::geometry_kind::round_rectangle:
                    out.push_back(7.0F);
                    out.push_back(static_cast<float>(g.rect.x));
                    out.push_back(static_cast<float>(g.rect.y));
                    out.push_back(static_cast<float>(g.rect.width));
                    out.push_back(static_cast<float>(g.rect.height));
                    out.push_back(static_cast<float>(g.corner_radius.top_left));
                    out.push_back(static_cast<float>(g.corner_radius.top_right));
                    out.push_back(static_cast<float>(g.corner_radius.bottom_right));
                    out.push_back(static_cast<float>(g.corner_radius.bottom_left));
                    break;
                case core::geometry_kind::ellipse:
                    out.push_back(5.0F);
                    out.push_back(static_cast<float>(g.center.x));
                    out.push_back(static_cast<float>(g.center.y));
                    out.push_back(static_cast<float>(g.radius_x));
                    out.push_back(static_cast<float>(g.radius_y));
                    break;
                case core::geometry_kind::polygon:
                    if (!g.points.empty())
                    {
                        for (std::size_t i = 0; i < g.points.size(); ++i)
                        {
                            out.push_back(i == 0 ? 0.0F : 1.0F);
                            out.push_back(static_cast<float>(g.points[i].x));
                            out.push_back(static_cast<float>(g.points[i].y));
                        }
                        out.push_back(4.0F);
                    }
                    break;
                case core::geometry_kind::path_data:
                    if (const auto parsed = gfx::path::try_parse_svg(g.path_data))
                    {
                        append_gfx_path_ops(*parsed, out);
                    }
                    break;
                case core::geometry_kind::group:
                    for (const auto& sub : g.children)
                    {
                        if (sub.ptr)
                        {
                            append_geometry_clip_ops(*sub.ptr, out);
                        }
                    }
                    break;
            }
        }

        class android_peer final : public ui::native_peer
        {
        public:
            explicit android_peer(core::control_kind kind) : kind_(kind) {}

            ~android_peer() override
            {
                android_peer::unmount();
            }

            void mount(ui::node& owner, core::node_handle handle) override
            {
                handle_ = handle;
                context_ = owner.context();
                ctx_token_ = register_ctx(context_);

                bool attached = false;
                JNIEnv* const env = current_jni_env(attached);
                if (env != nullptr)
                {
                    if (jclass const cls = get_bridge_class(env))
                    {
                        const android_detail::local_frame frame(env, 16);
                        if (frame.ok())
                        {
                            if (kind_ == core::control_kind::web_view || kind_ == core::control_kind::hybrid_web_view)
                            {
                                const bool is_dark = (context_ != nullptr && context_->dark_theme);
                                jmethodID const dark_mid =
                                    env->GetStaticMethodID(cls, "setCurrentDarkTheme", "(Z)V");
                                if (!android_detail::clear_if_exception(env) && dark_mid != nullptr)
                                {
                                    env->CallStaticVoidMethod(cls, dark_mid, is_dark ? JNI_TRUE : JNI_FALSE);
                                    (void)android_detail::clear_if_exception(env);
                                }
                            }
                            jmethodID const mid =
                                env->GetStaticMethodID(cls, "createView", "(IJJ)Landroid/view/View;");
                            if (!android_detail::clear_if_exception(env) && mid != nullptr)
                            {
                                jobject const view = env->CallStaticObjectMethod(
                                    cls, mid, static_cast<jint>(kind_), static_cast<jlong>(ctx_token_),
                                    static_cast<jlong>(handle.raw));
                                if (!android_detail::clear_if_exception(env) && view != nullptr)
                                {
                                    view_ = android_detail::global_ref(env, view);
                                }
                            }
                        }
                    }
                    detach_if_needed(attached);
                }
            }

            void unmount() noexcept override
            {
                if (view_.valid())
                {
                    bool attached = false;
                    JNIEnv* const env = current_jni_env(attached);
                    if (env != nullptr)
                    {
                        if (jclass const cls = get_bridge_class(env))
                        {
                            const android_detail::local_frame frame(env, 8);
                            if (frame.ok())
                            {
                                jmethodID const mid =
                                    env->GetStaticMethodID(cls, "destroyView", "(Landroid/view/View;)V");
                                if (!android_detail::clear_if_exception(env) && mid != nullptr)
                                {
                                    env->CallStaticVoidMethod(cls, mid, view_.get());
                                    (void)android_detail::clear_if_exception(env);
                                }
                            }
                        }
                        view_.reset(env);
                        detach_if_needed(attached);
                    }
                    else
                    {
                        view_.reset(nullptr);
                    }
                }
                context_ = nullptr;
                ctx_token_ = 0;
                handle_ = {};
            }

            void flush_properties(ui::node& owner, const core::prop_dirty_mask& dirty_mask) override
            {
                if (!view_.valid())
                {
                    return;
                }
                bool attached = false;
                JNIEnv* const env = current_jni_env(attached);
                if (env == nullptr)
                {
                    return;
                }
                if (jclass const cls = get_bridge_class(env))
                {
                    const android_detail::local_frame frame(env, 32);
                    if (frame.ok())
                    {
                        const auto& spans = owner.get<core::formatted_text_spans>(core::prop_id::formatted_text);
                        const bool has_formatted_spans =
                            (kind_ == core::control_kind::label && !spans.empty());

                        if (!has_formatted_spans &&
                            (dirty_mask.test(core::prop_id::text) ||
                             dirty_mask.test(core::prop_id::formatted_text) ||
                             (kind_ == core::control_kind::radio_button &&
                              dirty_mask.test(core::prop_id::content_text))))
                        {
                            std::string combined = owner.text();
                            if (kind_ == core::control_kind::radio_button)
                            {
                                const auto& ct = owner.get<std::string>(core::prop_id::content_text);
                                if (!ct.empty())
                                {
                                    combined = ct;
                                }
                            }
                            if (!spans.empty())
                            {
                                combined.clear();
                                for (const auto& sp : spans)
                                {
                                    combined += sp.text;
                                }
                            }
                            jmethodID const mid = env->GetStaticMethodID(
                                cls, "setText", "(Landroid/view/View;Ljava/lang/String;)V");
                            if (!android_detail::clear_if_exception(env) && mid != nullptr)
                            {
                                if (jstring const jtxt = make_jstring_checked(env, combined))
                                {
                                    env->CallStaticVoidMethod(cls, mid, view_.get(), jtxt);
                                    (void)android_detail::clear_if_exception(env);
                                }
                            }
                        }
                        if (dirty_mask.test(core::prop_id::is_visible))
                        {
                            jmethodID const mid =
                                env->GetStaticMethodID(cls, "setVisible", "(Landroid/view/View;Z)V");
                            if (!android_detail::clear_if_exception(env) && mid != nullptr)
                            {
                                env->CallStaticVoidMethod(
                                    cls, mid, view_.get(), owner.is_visible() ? JNI_TRUE : JNI_FALSE);
                                (void)android_detail::clear_if_exception(env);
                            }
                        }
                        if (dirty_mask.test(core::prop_id::is_enabled))
                        {
                            jmethodID const mid =
                                env->GetStaticMethodID(cls, "setEnabled", "(Landroid/view/View;Z)V");
                            if (!android_detail::clear_if_exception(env) && mid != nullptr)
                            {
                                env->CallStaticVoidMethod(
                                    cls, mid, view_.get(), owner.is_effectively_enabled() ? JNI_TRUE : JNI_FALSE);
                                (void)android_detail::clear_if_exception(env);
                            }
                        }
                        if (kind_ == core::control_kind::image_button &&
                            (initial_flush_ ||
                             dirty_mask.test(core::prop_id::width_request) ||
                             dirty_mask.test(core::prop_id::height_request)))
                        {
                            const bool exp_w = owner.get<double>(core::prop_id::width_request) >= 0.0 &&
                                               owner.get<double>(core::prop_id::height_request) < 0.0;
                            jmethodID const mid =
                                env->GetStaticMethodID(cls, "setExpandToWidth", "(Landroid/view/View;Z)V");
                            if (!android_detail::clear_if_exception(env) && mid != nullptr)
                            {
                                env->CallStaticVoidMethod(cls, mid, view_.get(), exp_w ? JNI_TRUE : JNI_FALSE);
                                (void)android_detail::clear_if_exception(env);
                            }
                        }
                        if (dirty_mask.test(core::prop_id::padding))
                        {
                            const auto pad = owner.padding();
                            jmethodID const mid =
                                env->GetStaticMethodID(cls, "setPadding", "(Landroid/view/View;DDDD)V");
                            if (!android_detail::clear_if_exception(env) && mid != nullptr)
                            {
                                env->CallStaticVoidMethod(
                                    cls, mid, view_.get(), static_cast<jdouble>(pad.left),
                                    static_cast<jdouble>(pad.top), static_cast<jdouble>(pad.right),
                                    static_cast<jdouble>(pad.bottom));
                                (void)android_detail::clear_if_exception(env);
                            }
                        }

                        if (initial_flush_ ||
                            dirty_mask.test(core::prop_id::background_color) ||
                            dirty_mask.test(core::prop_id::background) ||
                            dirty_mask.test(core::prop_id::border_color) ||
                            dirty_mask.test(core::prop_id::border_width) ||
                            dirty_mask.test(core::prop_id::stroke) ||
                            dirty_mask.test(core::prop_id::stroke_thickness) ||
                            dirty_mask.test(core::prop_id::corner_radius) ||
                            dirty_mask.test(core::prop_id::opacity) ||
                            dirty_mask.test(core::prop_id::rotation) ||
                            dirty_mask.test(core::prop_id::scale) ||
                            dirty_mask.test(core::prop_id::shadow) ||
                            dirty_mask.test(core::prop_id::has_shadow) ||
                            dirty_mask.test(core::prop_id::is_selected))
                        {
                            flush_visual_style(env, cls, owner);
                        }

                        if (kind_ == core::control_kind::border &&
                            (initial_flush_ ||
                             dirty_mask.test(core::prop_id::stroke_shape) ||
                             dirty_mask.test(core::prop_id::stroke) ||
                             dirty_mask.test(core::prop_id::stroke_thickness) ||
                             dirty_mask.test(core::prop_id::stroke_dash_array) ||
                             dirty_mask.test(core::prop_id::stroke_dash_offset) ||
                             dirty_mask.test(core::prop_id::stroke_line_join) ||
                             dirty_mask.test(core::prop_id::stroke_line_cap) ||
                             dirty_mask.test(core::prop_id::corner_radius)))
                        {
                            flush_border_stroke(env, cls, owner);
                        }

                        if ((kind_ == core::control_kind::table_section &&
                             (initial_flush_ || dirty_mask.test(core::prop_id::title))) ||
                            (kind_ == core::control_kind::text_cell &&
                             (initial_flush_ || dirty_mask.test(core::prop_id::detail))) ||
                            (kind_ == core::control_kind::entry_cell &&
                             (initial_flush_ || dirty_mask.test(core::prop_id::cell_label))))
                        {
                            const std::string& extra =
                                (kind_ == core::control_kind::table_section)
                                    ? owner.get<std::string>(core::prop_id::title)
                                    : ((kind_ == core::control_kind::text_cell)
                                           ? owner.get<std::string>(core::prop_id::detail)
                                           : owner.get<std::string>(core::prop_id::cell_label));
                            jmethodID const mid =
                                env->GetStaticMethodID(cls, "setCellExtra", "(Landroid/view/View;Ljava/lang/String;)V");
                            if (!android_detail::clear_if_exception(env) && mid != nullptr)
                            {
                                if (jstring const jex = make_jstring_checked(env, extra))
                                {
                                    env->CallStaticVoidMethod(cls, mid, view_.get(), jex);
                                    (void)android_detail::clear_if_exception(env);
                                }
                            }
                        }

                        if (initial_flush_ ||
                            dirty_mask.test(core::prop_id::text_color) ||
                            dirty_mask.test(core::prop_id::font_size) ||
                            dirty_mask.test(core::prop_id::font_attributes) ||
                            dirty_mask.test(core::prop_id::horizontal_text_alignment) ||
                            dirty_mask.test(core::prop_id::vertical_text_alignment) ||
                            dirty_mask.test(core::prop_id::max_lines) ||
                            dirty_mask.test(core::prop_id::text_decorations_prop))
                        {
                            flush_text_style(env, cls, owner);
                        }

                        if (kind_ == core::control_kind::label &&
                            (initial_flush_ ||
                             dirty_mask.test(core::prop_id::line_break_mode_prop) ||
                             dirty_mask.test(core::prop_id::max_lines)))
                        {
                            jmethodID const mid =
                                env->GetStaticMethodID(cls, "setLineBreakMode", "(Landroid/view/View;II)V");
                            if (!android_detail::clear_if_exception(env) && mid != nullptr)
                            {
                                env->CallStaticVoidMethod(
                                    cls, mid, view_.get(),
                                    static_cast<jint>(owner.get<core::line_break_mode>(core::prop_id::line_break_mode_prop)),
                                    static_cast<jint>(owner.get<std::int32_t>(core::prop_id::max_lines)));
                                (void)android_detail::clear_if_exception(env);
                            }
                        }

                        if (initial_flush_ ||
                            dirty_mask.test(core::prop_id::character_spacing) ||
                            dirty_mask.test(core::prop_id::font_size))
                        {
                            const double cs = owner.get<double>(core::prop_id::character_spacing);
                            if (std::abs(cs) > 1e-6 || dirty_mask.test(core::prop_id::character_spacing))
                            {
                                jmethodID const mid =
                                    env->GetStaticMethodID(cls, "setCharacterSpacing", "(Landroid/view/View;DD)V");
                                if (!android_detail::clear_if_exception(env) && mid != nullptr)
                                {
                                    env->CallStaticVoidMethod(
                                        cls, mid, view_.get(), static_cast<jdouble>(cs),
                                        static_cast<jdouble>(owner.get<double>(core::prop_id::font_size)));
                                    (void)android_detail::clear_if_exception(env);
                                }
                            }
                        }

                        if (has_formatted_spans &&
                            (initial_flush_ ||
                             dirty_mask.test(core::prop_id::formatted_text) ||
                             dirty_mask.test(core::prop_id::font_size) ||
                             dirty_mask.test(core::prop_id::font_attributes) ||
                             dirty_mask.test(core::prop_id::text_color) ||
                             dirty_mask.test(core::prop_id::text_decorations_prop)))
                        {
                            flush_formatted_text(env, cls, owner, spans);
                        }

                        if (kind_ == core::control_kind::button &&
                            (initial_flush_ || dirty_mask.test(core::prop_id::image_source_prop)))
                        {
                            const auto& sp = owner.get<core::image_source_spec>(core::prop_id::image_source_prop);
                            if (!sp.source.empty() || sp.is_font ||
                                dirty_mask.test(core::prop_id::image_source_prop))
                            {
                                const std::string resolved = sp.is_font ? std::string{} : resolve_asset_image_path(context_, sp);
                                const std::string fpath = sp.is_font ? resolve_font_path(context_, sp.font_family) : std::string{};
                                jmethodID const mid = env->GetStaticMethodID(
                                    cls, "setButtonImage",
                                    "(Landroid/view/View;Ljava/lang/String;ZLjava/lang/String;Ljava/lang/String;DID)V");
                                if (!android_detail::clear_if_exception(env) && mid != nullptr)
                                {
                                    jstring const jp = make_jstring_checked(env, resolved);
                                    jstring const jg = make_jstring_checked(env, sp.font_glyph);
                                    jstring const jfp = make_jstring_checked(env, fpath);
                                    if (jp != nullptr && jg != nullptr && jfp != nullptr)
                                    {
                                        env->CallStaticVoidMethod(
                                            cls, mid, view_.get(), jp, sp.is_font ? JNI_TRUE : JNI_FALSE, jg, jfp,
                                            static_cast<jdouble>(sp.font_size), to_java_argb(sp.font_color),
                                            static_cast<jdouble>(10.0));
                                        (void)android_detail::clear_if_exception(env);
                                    }
                                }
                            }
                        }

                        if (initial_flush_ || dirty_mask.test(core::prop_id::clip))
                        {
                            const auto& clip_ref = owner.get<core::geometry_ref>(core::prop_id::clip);
                            if (clip_ref.ptr && clip_ref.ptr->kind != core::geometry_kind::none)
                            {
                                std::vector<float> ops;
                                append_geometry_clip_ops(*clip_ref.ptr, ops);
                                jmethodID const mid =
                                    env->GetStaticMethodID(cls, "setClipGeometry", "(Landroid/view/View;ZZ[F)V");
                                if (!android_detail::clear_if_exception(env) && mid != nullptr)
                                {
                                    jfloatArray const jops = make_jfloat_array(env, ops);
                                    env->CallStaticVoidMethod(
                                        cls, mid, view_.get(), JNI_TRUE,
                                        (clip_ref.ptr->rule == core::fill_rule::even_odd) ? JNI_TRUE : JNI_FALSE,
                                        jops);
                                    (void)android_detail::clear_if_exception(env);
                                }
                            }
                            else if (!initial_flush_ && dirty_mask.test(core::prop_id::clip))
                            {
                                jmethodID const mid =
                                    env->GetStaticMethodID(cls, "setClipGeometry", "(Landroid/view/View;ZZ[F)V");
                                if (!android_detail::clear_if_exception(env) && mid != nullptr)
                                {
                                    env->CallStaticVoidMethod(cls, mid, view_.get(), JNI_FALSE, JNI_FALSE, nullptr);
                                    (void)android_detail::clear_if_exception(env);
                                }
                            }
                        }

                        if (dirty_mask.test(core::prop_id::placeholder) ||
                            dirty_mask.test(core::prop_id::placeholder_color) ||
                            dirty_mask.test(core::prop_id::is_password) ||
                            dirty_mask.test(core::prop_id::is_read_only))
                        {
                            jmethodID const mid = env->GetStaticMethodID(
                                cls, "setEntryStyle", "(Landroid/view/View;Ljava/lang/String;IZZZ)V");
                            if (!android_detail::clear_if_exception(env) && mid != nullptr)
                            {
                                const auto& ph = owner.get<std::string>(core::prop_id::placeholder);
                                const auto phc = owner.get<gfx::color>(core::prop_id::placeholder_color);
                                const bool has_phc = owner.is_prop_set(core::prop_id::placeholder_color);
                                if (jstring const jph = make_jstring_checked(env, ph))
                                {
                                    env->CallStaticVoidMethod(
                                        cls, mid, view_.get(), jph, to_java_argb(phc),
                                        has_phc ? JNI_TRUE : JNI_FALSE,
                                        owner.get<bool>(core::prop_id::is_password) ? JNI_TRUE : JNI_FALSE,
                                        owner.get<bool>(core::prop_id::is_read_only) ? JNI_TRUE : JNI_FALSE);
                                    (void)android_detail::clear_if_exception(env);
                                }
                            }
                        }

                        if (kind_ == core::control_kind::search_bar &&
                            (initial_flush_ || dirty_mask.test(core::prop_id::cancel_button_color)))
                        {
                            const auto cc = owner.get<gfx::color>(core::prop_id::cancel_button_color);
                            const bool has_cc =
                                owner.is_prop_set(core::prop_id::cancel_button_color) && cc.a > 0.0F;
                            jmethodID const mid = env->GetStaticMethodID(
                                cls, "setSearchCancelColor", "(Landroid/view/View;IZ)V");
                            if (!android_detail::clear_if_exception(env) && mid != nullptr)
                            {
                                env->CallStaticVoidMethod(cls, mid, view_.get(), to_java_argb(cc),
                                                          has_cc ? JNI_TRUE : JNI_FALSE);
                                (void)android_detail::clear_if_exception(env);
                            }
                        }

                        if (kind_ == core::control_kind::picker &&
                            (initial_flush_ ||
                             dirty_mask.test(core::prop_id::items) ||
                             dirty_mask.test(core::prop_id::items_source) ||
                             dirty_mask.test(core::prop_id::selected_index) ||
                             dirty_mask.test(core::prop_id::title) ||
                             dirty_mask.test(core::prop_id::title_color)))
                        {
                            const auto& items = !owner.get<core::string_list>(core::prop_id::items).empty()
                                                    ? owner.get<core::string_list>(core::prop_id::items)
                                                    : owner.get<core::string_list>(core::prop_id::items_source);
                            const auto idx = owner.get<std::int32_t>(core::prop_id::selected_index);
                            const std::string display =
                                (idx >= 0 && static_cast<std::size_t>(idx) < items.size())
                                    ? items[static_cast<std::size_t>(idx)]
                                    : std::string{};
                            const auto& hint = owner.get<std::string>(core::prop_id::title);
                            const auto tc = owner.get<gfx::color>(core::prop_id::title_color);
                            const bool has_tc = owner.is_prop_set(core::prop_id::title_color) && tc.a > 0.0F;
                            jmethodID const mid = env->GetStaticMethodID(
                                cls, "setPickerDisplay", "(Landroid/view/View;Ljava/lang/String;Ljava/lang/String;IZ)V");
                            if (!android_detail::clear_if_exception(env) && mid != nullptr)
                            {
                                jstring const jdisp = make_jstring_checked(env, display);
                                jstring const jhint = make_jstring_checked(env, hint);
                                if (jdisp != nullptr && jhint != nullptr)
                                {
                                    env->CallStaticVoidMethod(cls, mid, view_.get(), jdisp, jhint, to_java_argb(tc),
                                                              has_tc ? JNI_TRUE : JNI_FALSE);
                                    (void)android_detail::clear_if_exception(env);
                                }
                            }
                        }

                        if ((kind_ == core::control_kind::date_picker || kind_ == core::control_kind::time_picker) &&
                            (initial_flush_ ||
                             dirty_mask.test(core::prop_id::date_text) ||
                             dirty_mask.test(core::prop_id::minimum_date) ||
                             dirty_mask.test(core::prop_id::maximum_date) ||
                             dirty_mask.test(core::prop_id::time_text) ||
                             dirty_mask.test(core::prop_id::format)))
                        {
                            const auto& fmt_sv = owner.get<std::string>(core::prop_id::format);
                            const std::string formatted =
                                (kind_ == core::control_kind::date_picker)
                                    ? format_maui_date(owner.get<std::string>(core::prop_id::date_text),
                                                       owner.get<std::string>(core::prop_id::minimum_date),
                                                       owner.get<std::string>(core::prop_id::maximum_date), fmt_sv)
                                    : format_maui_time(owner.get<std::string>(core::prop_id::time_text), fmt_sv);
                            jmethodID const mid = env->GetStaticMethodID(
                                cls, "setPickerDisplay", "(Landroid/view/View;Ljava/lang/String;Ljava/lang/String;IZ)V");
                            if (!android_detail::clear_if_exception(env) && mid != nullptr)
                            {
                                jstring const jdisp = make_jstring_checked(env, formatted);
                                jstring const jhint = make_jstring_checked(env, "");
                                if (jdisp != nullptr && jhint != nullptr)
                                {
                                    env->CallStaticVoidMethod(cls, mid, view_.get(), jdisp, jhint, 0, JNI_FALSE);
                                    (void)android_detail::clear_if_exception(env);
                                }
                            }
                        }

                        if (kind_ == core::control_kind::stepper &&
                            (initial_flush_ ||
                             dirty_mask.test(core::prop_id::minimum) ||
                             dirty_mask.test(core::prop_id::maximum) ||
                             dirty_mask.test(core::prop_id::value) ||
                             dirty_mask.test(core::prop_id::is_enabled)))
                        {
                            jmethodID const mid =
                                env->GetStaticMethodID(cls, "setStepperState", "(Landroid/view/View;DDDZ)V");
                            if (!android_detail::clear_if_exception(env) && mid != nullptr)
                            {
                                env->CallStaticVoidMethod(
                                    cls, mid, view_.get(),
                                    static_cast<jdouble>(owner.get<double>(core::prop_id::minimum)),
                                    static_cast<jdouble>(owner.get<double>(core::prop_id::maximum)),
                                    static_cast<jdouble>(owner.get<double>(core::prop_id::value)),
                                    owner.is_effectively_enabled() ? JNI_TRUE : JNI_FALSE);
                                (void)android_detail::clear_if_exception(env);
                            }
                        }

                        if (kind_ == core::control_kind::slider &&
                            (dirty_mask.test(core::prop_id::minimum) ||
                             dirty_mask.test(core::prop_id::maximum) ||
                             dirty_mask.test(core::prop_id::value) ||
                             dirty_mask.test(core::prop_id::minimum_track_color) ||
                             dirty_mask.test(core::prop_id::maximum_track_color) ||
                             dirty_mask.test(core::prop_id::thumb_color)))
                        {
                            jmethodID const mid =
                                env->GetStaticMethodID(cls, "setSliderState", "(Landroid/view/View;DDDIII)V");
                            if (!android_detail::clear_if_exception(env) && mid != nullptr)
                            {
                                env->CallStaticVoidMethod(
                                    cls, mid, view_.get(),
                                    static_cast<jdouble>(owner.get<double>(core::prop_id::minimum)),
                                    static_cast<jdouble>(owner.get<double>(core::prop_id::maximum)),
                                    static_cast<jdouble>(owner.get<double>(core::prop_id::value)),
                                    to_java_argb(owner.get<gfx::color>(core::prop_id::minimum_track_color)),
                                    to_java_argb(owner.get<gfx::color>(core::prop_id::maximum_track_color)),
                                    to_java_argb(owner.get<gfx::color>(core::prop_id::thumb_color)));
                                (void)android_detail::clear_if_exception(env);
                            }
                        }

                        if (kind_ == core::control_kind::switch_control &&
                            (initial_flush_ ||
                             dirty_mask.test(core::prop_id::is_toggled) ||
                             dirty_mask.test(core::prop_id::on_color) ||
                             dirty_mask.test(core::prop_id::thumb_color)))
                        {
                            jmethodID const mid =
                                env->GetStaticMethodID(cls, "setSwitchState", "(Landroid/view/View;ZII)V");
                            if (!android_detail::clear_if_exception(env) && mid != nullptr)
                            {
                                env->CallStaticVoidMethod(
                                    cls, mid, view_.get(),
                                    owner.get<bool>(core::prop_id::is_toggled) ? JNI_TRUE : JNI_FALSE,
                                    to_java_argb(owner.get<gfx::color>(core::prop_id::on_color)),
                                    to_java_argb(owner.get<gfx::color>(core::prop_id::thumb_color)));
                                (void)android_detail::clear_if_exception(env);
                            }
                        }

                        if ((kind_ == core::control_kind::switch_cell ||
                             kind_ == core::control_kind::check_box ||
                             kind_ == core::control_kind::radio_button) &&
                            (dirty_mask.test(core::prop_id::is_on) ||
                             dirty_mask.test(core::prop_id::is_checked) ||
                             dirty_mask.test(core::prop_id::on_color) ||
                             dirty_mask.test(core::prop_id::color)))
                        {
                            jmethodID const mid =
                                env->GetStaticMethodID(cls, "setCheckedState", "(Landroid/view/View;ZI)V");
                            if (!android_detail::clear_if_exception(env) && mid != nullptr)
                            {
                                const bool chk = (kind_ == core::control_kind::switch_cell)
                                                     ? owner.get<bool>(core::prop_id::is_on)
                                                     : owner.get<bool>(core::prop_id::is_checked);
                                const gfx::color tint = (kind_ == core::control_kind::switch_cell)
                                                            ? owner.get<gfx::color>(core::prop_id::on_color)
                                                            : owner.get<gfx::color>(core::prop_id::color);
                                env->CallStaticVoidMethod(
                                    cls, mid, view_.get(), chk ? JNI_TRUE : JNI_FALSE, to_java_argb(tint));
                                (void)android_detail::clear_if_exception(env);
                            }
                        }

                        if (kind_ == core::control_kind::progress_bar &&
                            (dirty_mask.test(core::prop_id::progress) ||
                             dirty_mask.test(core::prop_id::progress_color)))
                        {
                            jmethodID const mid =
                                env->GetStaticMethodID(cls, "setProgressState", "(Landroid/view/View;DI)V");
                            if (!android_detail::clear_if_exception(env) && mid != nullptr)
                            {
                                env->CallStaticVoidMethod(
                                    cls, mid, view_.get(),
                                    static_cast<jdouble>(owner.get<double>(core::prop_id::progress)),
                                    to_java_argb(owner.get<gfx::color>(core::prop_id::progress_color)));
                                (void)android_detail::clear_if_exception(env);
                            }
                        }

                        if (kind_ == core::control_kind::activity_indicator &&
                            (dirty_mask.test(core::prop_id::is_running) || dirty_mask.test(core::prop_id::color)))
                        {
                            jmethodID const mid =
                                env->GetStaticMethodID(cls, "setSpinnerState", "(Landroid/view/View;ZI)V");
                            if (!android_detail::clear_if_exception(env) && mid != nullptr)
                            {
                                env->CallStaticVoidMethod(
                                    cls, mid, view_.get(),
                                    owner.get<bool>(core::prop_id::is_running) ? JNI_TRUE : JNI_FALSE,
                                    to_java_argb(owner.get<gfx::color>(core::prop_id::color)));
                                (void)android_detail::clear_if_exception(env);
                            }
                        }

                        if ((kind_ == core::control_kind::image || kind_ == core::control_kind::image_button) &&
                            (dirty_mask.test(core::prop_id::source) ||
                             dirty_mask.test(core::prop_id::image_source_prop) ||
                             dirty_mask.test(core::prop_id::aspect)))
                        {
                            const auto& sp = (kind_ == core::control_kind::image_button)
                                                 ? owner.get<core::image_source_spec>(core::prop_id::source)
                                                 : (owner.is_prop_set(core::prop_id::source)
                                                        ? owner.get<core::image_source_spec>(core::prop_id::source)
                                                        : owner.get<core::image_source_spec>(
                                                              core::prop_id::image_source_prop));
                            const jint asp_int = static_cast<jint>(owner.get<core::image_aspect>(core::prop_id::aspect));
                            if (sp.is_font)
                            {
                                const std::string fpath = resolve_font_path(context_, sp.font_family);
                                jmethodID const mid = env->GetStaticMethodID(
                                    cls, "setFontImage", "(Landroid/view/View;Ljava/lang/String;Ljava/lang/String;DII)V");
                                if (!android_detail::clear_if_exception(env) && mid != nullptr)
                                {
                                    jstring const jg = make_jstring_checked(env, sp.font_glyph);
                                    jstring const jfp = make_jstring_checked(env, fpath);
                                    if (jg != nullptr && jfp != nullptr)
                                    {
                                        env->CallStaticVoidMethod(
                                            cls, mid, view_.get(), jg, jfp, static_cast<jdouble>(sp.font_size),
                                            to_java_argb(sp.font_color), asp_int);
                                        (void)android_detail::clear_if_exception(env);
                                    }
                                }
                            }
                            else if (sp.source.starts_with("http://") || sp.source.starts_with("https://"))
                            {
                                if (os::browser::validate_http_url(sp.source))
                                {
                                    jmethodID const mid = env->GetStaticMethodID(
                                        cls, "setImageUrl", "(Landroid/view/View;Ljava/lang/String;I)V");
                                    if (!android_detail::clear_if_exception(env) && mid != nullptr)
                                    {
                                        if (jstring const ju = make_jstring_checked(env, sp.source))
                                        {
                                            env->CallStaticVoidMethod(cls, mid, view_.get(), ju, asp_int);
                                            (void)android_detail::clear_if_exception(env);
                                        }
                                    }
                                }
                            }
                            else
                            {
                                const std::string resolved = resolve_asset_image_path(context_, sp);
                                const std::filesystem::path rpath(resolved);
                                if (!resolved.empty() && rpath.extension() == ".svg")
                                {
                                    if (const auto doc = gfx::svg_document::try_load_file(rpath))
                                    {
                                        std::vector<float> packed;
                                        for (const auto& item : doc->items)
                                        {
                                            if (!item.has_fill)
                                            {
                                                continue;
                                            }
                                            std::vector<float> ops;
                                            append_gfx_path_ops(item.geom, ops);
                                            const std::uint32_t argb = item.fill_color.to_argb();
                                            packed.push_back(std::bit_cast<float>(argb));
                                            packed.push_back(item.even_odd ? 1.0F : 0.0F);
                                            packed.push_back(static_cast<float>(ops.size()));
                                            packed.insert(packed.end(), ops.begin(), ops.end());
                                        }
                                        jmethodID const mid = env->GetStaticMethodID(
                                            cls, "setImageSvg", "(Landroid/view/View;DDDD[FI)V");
                                        if (!android_detail::clear_if_exception(env) && mid != nullptr)
                                        {
                                            if (jfloatArray const jarr = make_jfloat_array(env, packed))
                                            {
                                                env->CallStaticVoidMethod(
                                                    cls, mid, view_.get(), static_cast<jdouble>(doc->viewbox_x),
                                                    static_cast<jdouble>(doc->viewbox_y),
                                                    static_cast<jdouble>(doc->viewbox_width),
                                                    static_cast<jdouble>(doc->viewbox_height), jarr, asp_int);
                                                (void)android_detail::clear_if_exception(env);
                                            }
                                        }
                                    }
                                }
                                else
                                {
                                    jmethodID const mid = env->GetStaticMethodID(
                                        cls, "setImageFile", "(Landroid/view/View;Ljava/lang/String;I)V");
                                    if (!android_detail::clear_if_exception(env) && mid != nullptr)
                                    {
                                        if (jstring const jp = make_jstring_checked(env, resolved))
                                        {
                                            env->CallStaticVoidMethod(cls, mid, view_.get(), jp, asp_int);
                                            (void)android_detail::clear_if_exception(env);
                                        }
                                    }
                                }
                            }
                        }

                        if (is_shape_or_indicator() &&
                            (dirty_mask.test(core::prop_id::color) || dirty_mask.test(core::prop_id::fill) ||
                             dirty_mask.test(core::prop_id::background_color) ||
                             dirty_mask.test(core::prop_id::background) ||
                             dirty_mask.test(core::prop_id::stroke) ||
                             dirty_mask.test(core::prop_id::stroke_thickness) ||
                             dirty_mask.test(core::prop_id::stroke_dash_array) ||
                             dirty_mask.test(core::prop_id::fill_rule_prop) ||
                             dirty_mask.test(core::prop_id::stroke_dash_offset) ||
                             dirty_mask.test(core::prop_id::stroke_line_join) ||
                             dirty_mask.test(core::prop_id::stroke_line_cap) ||
                             dirty_mask.test(core::prop_id::corner_radius) ||
                             dirty_mask.test(core::prop_id::radius_x) || dirty_mask.test(core::prop_id::radius_y) ||
                             dirty_mask.test(core::prop_id::x1) || dirty_mask.test(core::prop_id::y1) ||
                             dirty_mask.test(core::prop_id::x2) || dirty_mask.test(core::prop_id::y2) ||
                             dirty_mask.test(core::prop_id::points) || dirty_mask.test(core::prop_id::path_data) ||
                             dirty_mask.test(core::prop_id::count_prop) ||
                             dirty_mask.test(core::prop_id::maximum_visible) ||
                             dirty_mask.test(core::prop_id::hide_single) ||
                             dirty_mask.test(core::prop_id::position) ||
                             dirty_mask.test(core::prop_id::indicator_size) ||
                             dirty_mask.test(core::prop_id::indicator_color) ||
                             dirty_mask.test(core::prop_id::selected_indicator_color) ||
                             dirty_mask.test(core::prop_id::indicators_shape)))
                        {
                            flush_shape_props(env, cls, owner);
                        }

                        if (kind_ == core::control_kind::path_shape &&
                            (initial_flush_ || dirty_mask.test(core::prop_id::path_render_rotation)))
                        {
                            jmethodID const mid =
                                env->GetStaticMethodID(cls, "setPathRenderRotation", "(Landroid/view/View;D)V");
                            if (!android_detail::clear_if_exception(env) && mid != nullptr)
                            {
                                env->CallStaticVoidMethod(
                                    cls, mid, view_.get(),
                                    static_cast<jdouble>(owner.get<double>(core::prop_id::path_render_rotation)));
                                (void)android_detail::clear_if_exception(env);
                            }
                        }

                        if (kind_ == core::control_kind::collection_view &&
                            (initial_flush_ || dirty_mask.test(core::prop_id::items_layout)))
                        {
                            const auto ls = owner.get<core::items_layout_spec>(core::prop_id::items_layout);
                            const bool show_h = (ls.kind == core::items_layout_kind::horizontal_grid);
                            double extra_right_dp = 0.0;
                            if (show_h)
                            {
                                for (const auto& c : owner.children())
                                {
                                    if (c && c->is_visible())
                                    {
                                        extra_right_dp = std::max(extra_right_dp, c->margin().right);
                                    }
                                }
                            }
                            jmethodID const mid =
                                env->GetStaticMethodID(cls, "setCollectionScrollBar", "(Landroid/view/View;ZD)V");
                            if (!android_detail::clear_if_exception(env) && mid != nullptr)
                            {
                                env->CallStaticVoidMethod(cls, mid, view_.get(), show_h ? JNI_TRUE : JNI_FALSE,
                                                          static_cast<jdouble>(extra_right_dp));
                                (void)android_detail::clear_if_exception(env);
                            }
                        }

                        if (kind_ == core::control_kind::path_shape &&
                            (initial_flush_ || dirty_mask.test(core::prop_id::shape_aspect)))
                        {
                            jmethodID const mid =
                                env->GetStaticMethodID(cls, "setShapeAspect", "(Landroid/view/View;I)V");
                            if (!android_detail::clear_if_exception(env) && mid != nullptr)
                            {
                                env->CallStaticVoidMethod(
                                    cls, mid, view_.get(),
                                    static_cast<jint>(owner.get<core::stretch_mode>(core::prop_id::shape_aspect)));
                                (void)android_detail::clear_if_exception(env);
                            }
                        }

                        if ((kind_ == core::control_kind::web_view ||
                             kind_ == core::control_kind::hybrid_web_view) &&
                            (initial_flush_ || dirty_mask.test(core::prop_id::source) ||
                             dirty_mask.test(core::prop_id::path_data) ||
                             dirty_mask.test(core::prop_id::hybrid_root)))
                        {
                            if (kind_ == core::control_kind::hybrid_web_view)
                            {
                                const std::string& hr = owner.get<std::string>(core::prop_id::hybrid_root);
                                std::string root_dir;
                                if (try_resolve_hybrid_root_dir(owner.context(), hr, root_dir))
                                {
                                    jmethodID const mid = env->GetStaticMethodID(
                                        cls, "loadHybridRoot", "(Landroid/view/View;Ljava/lang/String;)V");
                                    if (!android_detail::clear_if_exception(env) && mid != nullptr)
                                    {
                                        if (jstring const jdir = make_jstring_checked(env, root_dir))
                                        {
                                            env->CallStaticVoidMethod(cls, mid, view_.get(), jdir);
                                            (void)android_detail::clear_if_exception(env);
                                        }
                                    }
                                    initial_flush_ = false;
                                    detach_if_needed(attached);
                                    return;
                                }
                            }
                            std::string raw_url;
                            if (owner.is_prop_set(core::prop_id::source))
                            {
                                raw_url = owner.get<core::image_source_spec>(core::prop_id::source).source;
                            }
                            if (raw_url.empty() && owner.is_prop_set(core::prop_id::path_data))
                            {
                                raw_url = owner.get<std::string>(core::prop_id::path_data);
                            }
                            if (os::browser::validate_http_url(raw_url))
                            {
                                jmethodID const mid = env->GetStaticMethodID(
                                    cls, "loadWebUrl", "(Landroid/view/View;Ljava/lang/String;)V");
                                if (!android_detail::clear_if_exception(env) && mid != nullptr)
                                {
                                    if (jstring const ju = make_jstring_checked(env, raw_url))
                                    {
                                        env->CallStaticVoidMethod(cls, mid, view_.get(), ju);
                                        (void)android_detail::clear_if_exception(env);
                                    }
                                }
                            }
                            else if (kind_ == core::control_kind::web_view)
                            {
                                std::string html;
                                if (try_read_local_webview_html(owner.context(), raw_url, html))
                                {
                                    jmethodID const mid = env->GetStaticMethodID(
                                        cls, "loadWebHtml",
                                        "(Landroid/view/View;Ljava/lang/String;Ljava/lang/String;)V");
                                    if (!android_detail::clear_if_exception(env) && mid != nullptr)
                                    {
                                        jstring const jhtml = make_jstring_checked(env, html);
                                        jstring const jbase =
                                            make_jstring_checked(env, "https://appassets.androidplatform.net/");
                                        if (jhtml != nullptr && jbase != nullptr)
                                        {
                                            env->CallStaticVoidMethod(cls, mid, view_.get(), jhtml, jbase);
                                            (void)android_detail::clear_if_exception(env);
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
                initial_flush_ = false;
                detach_if_needed(attached);
            }

            [[nodiscard]] gfx::size measure(double width_constraint, double height_constraint) override
            {
                if (!view_.valid())
                {
                    return {80.0, 40.0};
                }
                if (kind_ == core::control_kind::box_view)
                {
                    return {40.0, 40.0};
                }
                gfx::size result{80.0, 40.0};
                bool attached = false;
                JNIEnv* const env = current_jni_env(attached);
                if (env != nullptr)
                {
                    if (jclass const cls = get_bridge_class(env))
                    {
                        const android_detail::local_frame frame(env, 8);
                        if (frame.ok())
                        {
                            jmethodID const mid =
                                env->GetStaticMethodID(cls, "measureView", "(Landroid/view/View;DD)J");
                            if (!android_detail::clear_if_exception(env) && mid != nullptr)
                            {
                                const jdouble w_cap =
                                    std::isfinite(width_constraint) ? std::max(0.0, width_constraint) : 0.0;
                                const jdouble h_cap =
                                    std::isfinite(height_constraint) ? std::max(0.0, height_constraint) : 0.0;
                                const jlong packed =
                                    env->CallStaticLongMethod(cls, mid, view_.get(), w_cap, h_cap);
                                if (!android_detail::clear_if_exception(env))
                                {
                                    const auto wbits =
                                        static_cast<std::uint32_t>(static_cast<std::uint64_t>(packed) >> 32U);
                                    const auto hbits =
                                        static_cast<std::uint32_t>(static_cast<std::uint64_t>(packed) & 0xFFFFFFFFULL);
                                    const float fw = std::bit_cast<float>(wbits);
                                    const float fh = std::bit_cast<float>(hbits);
                                    if (std::isfinite(fw) && std::isfinite(fh))
                                    {
                                        result = {static_cast<double>(fw), static_cast<double>(fh)};
                                        last_measured_w_ = result.width;
                                    }
                                }
                            }
                        }
                    }
                    detach_if_needed(attached);
                }
                return result;
            }

            void arrange(gfx::rect bounds) override
            {
                if (!view_.valid())
                {
                    return;
                }
                bool attached = false;
                JNIEnv* const env = current_jni_env(attached);
                if (env != nullptr)
                {
                    if (jclass const cls = get_bridge_class(env))
                    {
                        const android_detail::local_frame frame(env, 8);
                        if (frame.ok())
                        {
                            jmethodID const mid =
                                env->GetStaticMethodID(cls, "setBoundsD", "(Landroid/view/View;DDDD)V");
                            if (!android_detail::clear_if_exception(env) && mid != nullptr)
                            {
                                const double arrange_w =
                                    ((wrap_header_footer_ || center_empty_view_) && last_measured_w_ > 0.0 &&
                                     last_measured_w_ < bounds.width)
                                        ? last_measured_w_
                                        : bounds.width;
                                const double arrange_x =
                                    (center_empty_view_ && last_measured_w_ > 0.0 && last_measured_w_ < bounds.width)
                                        ? (bounds.x +
                                           std::floor((bounds.width - last_measured_w_) * 0.5 * display_density_ +
                                                      1e-6) /
                                               display_density_)
                                        : bounds.x;
                                env->CallStaticVoidMethod(
                                    cls, mid, view_.get(), static_cast<jdouble>(arrange_x),
                                    static_cast<jdouble>(bounds.y), static_cast<jdouble>(arrange_w),
                                    static_cast<jdouble>(bounds.height));
                                (void)android_detail::clear_if_exception(env);
                            }
                        }
                    }
                    detach_if_needed(attached);
                }
            }

            void insert_child_peer(std::size_t index, native_peer& child) override
            {
                auto& achild = static_cast<android_peer&>(child);
                if (!view_.valid() || !achild.view_.valid())
                {
                    return;
                }
                bool attached = false;
                JNIEnv* const env = current_jni_env(attached);
                if (env != nullptr)
                {
                    if (jclass const cls = get_bridge_class(env))
                    {
                        const android_detail::local_frame frame(env, 8);
                        if (frame.ok())
                        {
                            jmethodID const mid = env->GetStaticMethodID(
                                cls, "insertChild", "(Landroid/view/View;Landroid/view/View;I)V");
                            if (!android_detail::clear_if_exception(env) && mid != nullptr)
                            {
                                env->CallStaticVoidMethod(
                                    cls, mid, view_.get(), achild.view_.get(), static_cast<jint>(index));
                                (void)android_detail::clear_if_exception(env);
                            }
                        }
                    }
                    detach_if_needed(attached);
                }
            }

            void remove_child_peer(native_peer& child) override
            {
                auto& achild = static_cast<android_peer&>(child);
                if (!view_.valid() || !achild.view_.valid())
                {
                    return;
                }
                bool attached = false;
                JNIEnv* const env = current_jni_env(attached);
                if (env != nullptr)
                {
                    if (jclass const cls = get_bridge_class(env))
                    {
                        const android_detail::local_frame frame(env, 8);
                        if (frame.ok())
                        {
                            jmethodID const mid = env->GetStaticMethodID(
                                cls, "removeChild", "(Landroid/view/View;Landroid/view/View;)V");
                            if (!android_detail::clear_if_exception(env) && mid != nullptr)
                            {
                                env->CallStaticVoidMethod(cls, mid, view_.get(), achild.view_.get());
                                (void)android_detail::clear_if_exception(env);
                            }
                        }
                    }
                    detach_if_needed(attached);
                }
            }

            void set_window_content_peer(native_peer* content) override
            {
                if (content != nullptr)
                {
                    insert_child_peer(0, *content);
                }
            }

            [[nodiscard]] void* native_widget_handle() const noexcept override
            {
                return view_.get();
            }

            [[nodiscard]] double section_header_height() const noexcept override
            {
                return (kind_ == core::control_kind::table_section) ? 44.36 : 40.0;
            }

            [[nodiscard]] double table_section_spacing() const noexcept override
            {
                return 0.0;
            }

            [[nodiscard]] gfx::thickness view_cell_padding() const noexcept override
            {
                return (kind_ == core::control_kind::view_cell) ? gfx::thickness{0.0, 1.09, 0.0, 1.45}
                                                                 : gfx::thickness{};
            }

        private:
            [[nodiscard]] bool is_shape_or_indicator() const noexcept
            {
                return kind_ == core::control_kind::box_view || kind_ == core::control_kind::ellipse ||
                       kind_ == core::control_kind::rectangle || kind_ == core::control_kind::line ||
                       kind_ == core::control_kind::polygon || kind_ == core::control_kind::polyline ||
                       kind_ == core::control_kind::path_shape || kind_ == core::control_kind::indicator_view;
            }

            void flush_visual_style(JNIEnv* env, jclass cls, const ui::node& owner) const noexcept
            {
                const android_detail::local_frame vframe(env, 8);
                if (!vframe.ok())
                {
                    return;
                }
                jmethodID const mid =
                    env->GetStaticMethodID(cls, "setVisualStyle", "(Landroid/view/View;IZIDDDDDDDDD[I[FFFFFIF)V");
                if (android_detail::clear_if_exception(env) || mid == nullptr)
                {
                    return;
                }
                const gfx::color bgc = owner.get<gfx::color>(core::prop_id::background_color);
                const auto& bg_paint = owner.get<gfx::paint>(core::prop_id::background);
                bool has_bg = bgc.a > 0.0F;
                jint bg_argb = to_java_argb(bgc);
                std::vector<jint> grad_cols;
                std::vector<float> grad_offsets;
                jint grad_type = 0;
                jfloat grad_sx = 0.0F;
                jfloat grad_sy = 0.0F;
                jfloat grad_ex = 0.0F;
                jfloat grad_ey = 1.0F;
                jfloat grad_radius = 0.5F;

                if (const auto* sp = std::get_if<gfx::solid_paint>(&bg_paint))
                {
                    if (sp->value.a > 0.0F)
                    {
                        has_bg = true;
                        bg_argb = to_java_argb(sp->value);
                    }
                }
                else if (const auto* lg = std::get_if<gfx::linear_gradient_paint>(&bg_paint))
                {
                    grad_type = 1;
                    grad_sx = static_cast<jfloat>(lg->start.x);
                    grad_sy = static_cast<jfloat>(lg->start.y);
                    grad_ex = static_cast<jfloat>(lg->end.x);
                    grad_ey = static_cast<jfloat>(lg->end.y);
                    struct stop_entry
                    {
                        float off;
                        jint argb;
                    };
                    std::vector<stop_entry> sorted;
                    sorted.reserve(lg->stops.size());
                    for (const auto& s : lg->stops)
                    {
                        const float off = std::isfinite(s.offset) ? std::clamp(s.offset, 0.0F, 1.0F) : 0.0F;
                        sorted.push_back({off, to_java_argb(s.value)});
                    }
                    std::stable_sort(sorted.begin(), sorted.end(),
                                     [](const stop_entry& a, const stop_entry& b) { return a.off < b.off; });
                    for (const auto& s : sorted)
                    {
                        grad_cols.push_back(s.argb);
                        grad_offsets.push_back(s.off);
                    }
                }
                else if (const auto* rg = std::get_if<gfx::radial_gradient_paint>(&bg_paint))
                {
                    grad_type = 2;
                    grad_sx = static_cast<jfloat>(rg->center.x);
                    grad_sy = static_cast<jfloat>(rg->center.y);
                    grad_radius = std::isfinite(rg->radius) && rg->radius > 0.0 ? static_cast<jfloat>(rg->radius) : 0.5F;
                    struct stop_entry
                    {
                        float off;
                        jint argb;
                    };
                    std::vector<stop_entry> sorted;
                    sorted.reserve(rg->stops.size());
                    for (const auto& s : rg->stops)
                    {
                        const float off = std::isfinite(s.offset) ? std::clamp(s.offset, 0.0F, 1.0F) : 0.0F;
                        sorted.push_back({off, to_java_argb(s.value)});
                    }
                    std::stable_sort(sorted.begin(), sorted.end(),
                                     [](const stop_entry& a, const stop_entry& b) { return a.off < b.off; });
                    for (const auto& s : sorted)
                    {
                        grad_cols.push_back(s.argb);
                        grad_offsets.push_back(s.off);
                    }
                }

                jintArray grad_arr = nullptr;
                jfloatArray grad_off_arr = nullptr;
                if (grad_cols.size() >= 2)
                {
                    grad_arr = env->NewIntArray(static_cast<jsize>(grad_cols.size()));
                    if (!android_detail::clear_if_exception(env) && grad_arr != nullptr)
                    {
                        env->SetIntArrayRegion(grad_arr, 0, static_cast<jsize>(grad_cols.size()),
                                               grad_cols.data());
                        (void)android_detail::clear_if_exception(env);
                    }
                    grad_off_arr = make_jfloat_array(env, grad_offsets);
                }

                if (!has_bg && grad_cols.empty() && owner.get<bool>(core::prop_id::is_selected))
                {
                    has_bg = true;
                    bg_argb = static_cast<jint>(0xFFF17A0A);
                }

                gfx::color bcol = owner.get<gfx::color>(core::prop_id::border_color);
                double bw = owner.get<double>(core::prop_id::border_width);
                if (kind_ == core::control_kind::frame)
                {
                    if (!has_bg && grad_cols.empty())
                    {
                        has_bg = true;
                        bg_argb = static_cast<jint>(0xFFFFFFFF);
                    }
                    if (bcol.a > 0.0F && bw <= 0.0)
                    {
                        bw = 1.0;
                    }
                }
                if (kind_ == core::control_kind::button && bcol.a > 0.0F && bw <= 0.0 &&
                    !owner.is_prop_set(core::prop_id::border_width))
                {
                    bw = 1.0;
                }
                if (kind_ == core::control_kind::border)
                {
                    if (const auto sc = gfx::try_solid_color(owner.get<gfx::paint>(core::prop_id::stroke)))
                    {
                        bcol = *sc;
                        bw = owner.get<double>(core::prop_id::stroke_thickness);
                    }
                }
                gfx::corner_radius cr = owner.get<gfx::corner_radius>(core::prop_id::corner_radius);
                if (kind_ == core::control_kind::image_button && !owner.is_prop_set(core::prop_id::corner_radius))
                {
                    cr = gfx::corner_radius{4.0};
                }
                else if (kind_ == core::control_kind::button && !owner.is_prop_set(core::prop_id::corner_radius))
                {
                    cr = gfx::corner_radius{-1.0};
                }
                else if (kind_ == core::control_kind::frame && !owner.is_prop_set(core::prop_id::corner_radius))
                {
                    cr = gfx::corner_radius{-2.0};
                }
                const auto& sh = owner.get<core::shadow_spec>(core::prop_id::shadow);
                const double elev = sh.enabled ? std::max(2.0, sh.radius)
                                               : ((kind_ == core::control_kind::frame &&
                                                   owner.get<bool>(core::prop_id::has_shadow))
                                                      ? 2.0
                                                      : 0.0);

                env->CallStaticVoidMethod(
                    cls, mid, view_.get(), bg_argb, has_bg ? JNI_TRUE : JNI_FALSE, to_java_argb(bcol),
                    static_cast<jdouble>(bw), static_cast<jdouble>(cr.top_left),
                    static_cast<jdouble>(cr.top_right), static_cast<jdouble>(cr.bottom_right),
                    static_cast<jdouble>(cr.bottom_left), static_cast<jdouble>(owner.opacity()),
                    static_cast<jdouble>(owner.get<double>(core::prop_id::rotation)),
                    static_cast<jdouble>(owner.get<double>(core::prop_id::scale)), static_cast<jdouble>(elev),
                    grad_arr, grad_off_arr, grad_sx, grad_sy, grad_ex, grad_ey, grad_type, grad_radius);
                (void)android_detail::clear_if_exception(env);
            }

            void flush_border_stroke(JNIEnv* env, jclass cls, const ui::node& owner) const
            {
                jmethodID const mid = env->GetStaticMethodID(
                    cls, "setBorderStroke", "(Landroid/view/View;I[FDDDD[I[FDDDII)V");
                if (android_detail::clear_if_exception(env) || mid == nullptr)
                {
                    return;
                }
                const auto& shape = owner.get<core::geometry_ref>(core::prop_id::stroke_shape);
                jint shape_kind = 0;
                std::vector<float> ops;
                gfx::corner_radius cr = owner.get<gfx::corner_radius>(core::prop_id::corner_radius);
                if (shape.ptr)
                {
                    switch (shape.ptr->kind)
                    {
                        case core::geometry_kind::rectangle:
                            shape_kind = 1;
                            break;
                        case core::geometry_kind::round_rectangle:
                            shape_kind = 2;
                            cr = shape.ptr->corner_radius;
                            break;
                        case core::geometry_kind::ellipse:
                            shape_kind = 3;
                            break;
                        case core::geometry_kind::polygon:
                            shape_kind = 4;
                            for (std::size_t i = 0; i < shape.ptr->points.size(); ++i)
                            {
                                ops.push_back(i == 0 ? 0.0F : 1.0F);
                                ops.push_back(static_cast<float>(shape.ptr->points[i].x));
                                ops.push_back(static_cast<float>(shape.ptr->points[i].y));
                            }
                            if (!shape.ptr->points.empty())
                            {
                                ops.push_back(4.0F);
                            }
                            break;
                        case core::geometry_kind::path_data:
                            shape_kind = 5;
                            if (const auto parsed = gfx::path::try_parse_svg(shape.ptr->path_data))
                            {
                                append_gfx_path_ops(*parsed, ops);
                            }
                            break;
                        default:
                            break;
                    }
                }

                std::vector<jint> stroke_cols;
                const auto& sp = owner.get<gfx::paint>(core::prop_id::stroke);
                if (const auto sc = gfx::try_solid_color(sp))
                {
                    if (sc->a > 0.0F)
                    {
                        stroke_cols.push_back(to_java_argb(*sc));
                    }
                }
                else if (const auto* lg = std::get_if<gfx::linear_gradient_paint>(&sp))
                {
                    for (const auto& s : lg->stops)
                    {
                        stroke_cols.push_back(to_java_argb(s.value));
                    }
                }
                else if (const auto* rg = std::get_if<gfx::radial_gradient_paint>(&sp))
                {
                    for (const auto& s : rg->stops)
                    {
                        stroke_cols.push_back(to_java_argb(s.value));
                    }
                }
                jintArray stroke_arr = nullptr;
                if (!stroke_cols.empty())
                {
                    stroke_arr = env->NewIntArray(static_cast<jsize>(stroke_cols.size()));
                    if (!android_detail::clear_if_exception(env) && stroke_arr != nullptr)
                    {
                        env->SetIntArrayRegion(stroke_arr, 0, static_cast<jsize>(stroke_cols.size()),
                                               stroke_cols.data());
                        (void)android_detail::clear_if_exception(env);
                    }
                }

                std::vector<float> dashes;
                for (const double d : owner.get<core::double_list>(core::prop_id::stroke_dash_array))
                {
                    dashes.push_back(static_cast<float>(d));
                }
                jfloatArray const jops = make_jfloat_array(env, ops);
                jfloatArray const jdash = make_jfloat_array(env, dashes);

                env->CallStaticVoidMethod(
                    cls, mid, view_.get(), shape_kind, jops, static_cast<jdouble>(cr.top_left),
                    static_cast<jdouble>(cr.top_right), static_cast<jdouble>(cr.bottom_right),
                    static_cast<jdouble>(cr.bottom_left), stroke_arr, jdash,
                    static_cast<jdouble>(owner.get<double>(core::prop_id::stroke_thickness)),
                    static_cast<jdouble>(shape.ptr ? shape.ptr->stroke_thickness : 0.0),
                    static_cast<jdouble>(owner.get<double>(core::prop_id::stroke_dash_offset)),
                    static_cast<jint>(owner.get<core::pen_line_join>(core::prop_id::stroke_line_join)),
                    static_cast<jint>(owner.get<core::pen_line_cap>(core::prop_id::stroke_line_cap)));
                (void)android_detail::clear_if_exception(env);
            }

            void flush_formatted_text(JNIEnv* env, jclass cls, const ui::node& owner,
                                      const core::formatted_text_spans& spans) const noexcept
            {
                const jsize n = static_cast<jsize>(spans.size());
                const android_detail::local_frame fframe(env, 16 + n * 2);
                if (!fframe.ok())
                {
                    return;
                }
                jmethodID const mid = env->GetStaticMethodID(
                    cls, "setFormattedText",
                    "(Landroid/view/View;[Ljava/lang/String;[I[Z[I[Z[D[I[I[DD)V");
                jclass const str_cls = env->FindClass("java/lang/String");
                if (android_detail::clear_if_exception(env) || mid == nullptr || str_cls == nullptr)
                {
                    return;
                }
                jobjectArray const jtexts = env->NewObjectArray(n, str_cls, nullptr);
                jintArray const jfg = env->NewIntArray(n);
                jbooleanArray const jhas_fg = env->NewBooleanArray(n);
                jintArray const jbg = env->NewIntArray(n);
                jbooleanArray const jhas_bg = env->NewBooleanArray(n);
                jdoubleArray const jfsz = env->NewDoubleArray(n);
                jintArray const jfa = env->NewIntArray(n);
                jintArray const jdec = env->NewIntArray(n);
                jdoubleArray const jcs = env->NewDoubleArray(n);
                if (android_detail::clear_if_exception(env) || jtexts == nullptr || jfg == nullptr ||
                    jhas_fg == nullptr || jbg == nullptr || jhas_bg == nullptr || jfsz == nullptr ||
                    jfa == nullptr || jdec == nullptr || jcs == nullptr)
                {
                    return;
                }
                const auto base_fa = owner.get<core::font_attributes>(core::prop_id::font_attributes);
                const auto base_dec = owner.get<core::text_decorations>(core::prop_id::text_decorations_prop);
                const double base_cs = owner.get<double>(core::prop_id::character_spacing);
                const gfx::color owner_tc = owner.get<gfx::color>(core::prop_id::text_color);
                const bool owner_has_tc = owner.is_prop_set(core::prop_id::text_color) && owner_tc.a > 0.0F;

                std::vector<jint> fg_buf(spans.size());
                std::vector<jboolean> has_fg_buf(spans.size());
                std::vector<jint> bg_buf(spans.size());
                std::vector<jboolean> has_bg_buf(spans.size());
                std::vector<jdouble> fsz_buf(spans.size());
                std::vector<jint> fa_buf(spans.size());
                std::vector<jint> dec_buf(spans.size());
                std::vector<jdouble> cs_buf(spans.size());

                for (std::size_t i = 0; i < spans.size(); ++i)
                {
                    const auto& sp = spans[i];
                    if (jstring const jt = make_jstring_checked(env, sp.text))
                    {
                        env->SetObjectArrayElement(jtexts, static_cast<jsize>(i), jt);
                        env->DeleteLocalRef(jt);
                    }
                    if (sp.text_color.a > 0.0F)
                    {
                        has_fg_buf[i] = JNI_TRUE;
                        fg_buf[i] = to_java_argb(sp.text_color);
                    }
                    else if (owner_has_tc)
                    {
                        has_fg_buf[i] = JNI_TRUE;
                        fg_buf[i] = to_java_argb(owner_tc);
                    }
                    else
                    {
                        has_fg_buf[i] = JNI_FALSE;
                        fg_buf[i] = 0;
                    }
                    has_bg_buf[i] = (sp.background_color.a > 0.0F) ? JNI_TRUE : JNI_FALSE;
                    bg_buf[i] = to_java_argb(sp.background_color);
                    fsz_buf[i] = static_cast<jdouble>(sp.font_size);
                    const auto fa = (sp.font_attrs != core::font_attributes::none) ? sp.font_attrs : base_fa;
                    fa_buf[i] = static_cast<jint>(fa);
                    const auto dec = static_cast<std::uint8_t>(sp.decorations) | static_cast<std::uint8_t>(base_dec);
                    dec_buf[i] = static_cast<jint>(dec);
                    cs_buf[i] = static_cast<jdouble>((std::abs(sp.character_spacing) > 1e-6) ? sp.character_spacing
                                                                                             : base_cs);
                }

                env->SetIntArrayRegion(jfg, 0, n, fg_buf.data());
                env->SetBooleanArrayRegion(jhas_fg, 0, n, has_fg_buf.data());
                env->SetIntArrayRegion(jbg, 0, n, bg_buf.data());
                env->SetBooleanArrayRegion(jhas_bg, 0, n, has_bg_buf.data());
                env->SetDoubleArrayRegion(jfsz, 0, n, fsz_buf.data());
                env->SetIntArrayRegion(jfa, 0, n, fa_buf.data());
                env->SetIntArrayRegion(jdec, 0, n, dec_buf.data());
                env->SetDoubleArrayRegion(jcs, 0, n, cs_buf.data());

                if (!android_detail::clear_if_exception(env))
                {
                    env->CallStaticVoidMethod(
                        cls, mid, view_.get(), jtexts, jfg, jhas_fg, jbg, jhas_bg, jfsz, jfa, jdec, jcs,
                        static_cast<jdouble>(owner.get<double>(core::prop_id::font_size)));
                    (void)android_detail::clear_if_exception(env);
                }
            }

            void flush_text_style(JNIEnv* env, jclass cls, const ui::node& owner) const noexcept
            {
                jmethodID const mid = env->GetStaticMethodID(cls, "setTextStyle", "(Landroid/view/View;IZDIIIII)V");
                if (android_detail::clear_if_exception(env) || mid == nullptr)
                {
                    return;
                }
                const gfx::color tc = owner.get<gfx::color>(core::prop_id::text_color);
                const bool has_tc = owner.is_prop_set(core::prop_id::text_color) && tc.a > 0.0F;
                const auto role = owner.get<core::collection_child_role>(core::prop_id::child_role);
                const ui::node* const p = owner.parent();
                bool parent_is_grid = false;
                if (p != nullptr && p->kind() == core::control_kind::collection_view)
                {
                    const auto ls = p->get<core::items_layout_spec>(core::prop_id::items_layout);
                    parent_is_grid = ls.kind == core::items_layout_kind::vertical_grid ||
                                     ls.kind == core::items_layout_kind::horizontal_grid;
                }
                const bool is_default_string_cv_hf =
                    kind_ == core::control_kind::label && p != nullptr &&
                    p->kind() == core::control_kind::collection_view &&
                    ((role == core::collection_child_role::header &&
                      !p->get<std::string>(core::prop_id::header_text).empty()) ||
                     (role == core::collection_child_role::footer &&
                      !p->get<std::string>(core::prop_id::footer_text).empty())) &&
                    !owner.is_prop_set(core::prop_id::horizontal_text_alignment) &&
                    !owner.is_prop_set(core::prop_id::horizontal_options) &&
                    !owner.is_prop_set(core::prop_id::width_request) &&
                    !owner.is_prop_set(core::prop_id::background_color) &&
                    !owner.is_prop_set(core::prop_id::text_color) &&
                    !owner.is_prop_set(core::prop_id::font_attributes);
                wrap_header_footer_ = is_default_string_cv_hf && !parent_is_grid;
                // MAUI Android SimpleViewHolder.FromText(fill: true) wraps the string EmptyView in a
                // Center-aligned Label inside SizedItemContentView (floor-centered, default Start text
                // alignment), whereas TextView Gravity.CENTER rounds odd-width slack upward by 1px.
                const bool is_default_string_cv_empty =
                    kind_ == core::control_kind::label && p != nullptr &&
                    p->kind() == core::control_kind::collection_view &&
                    role == core::collection_child_role::empty_view &&
                    !p->get<std::string>(core::prop_id::empty_view_text).empty() &&
                    !owner.is_prop_set(core::prop_id::background_color) &&
                    !owner.is_prop_set(core::prop_id::text_color) &&
                    !owner.is_prop_set(core::prop_id::width_request);
                center_empty_view_ = is_default_string_cv_empty;
                if (center_empty_view_)
                {
                    if (jmethodID const mid_d = env->GetStaticMethodID(cls, "getDisplayDensity", "()F");
                        !android_detail::clear_if_exception(env) && mid_d != nullptr)
                    {
                        const jfloat d = env->CallStaticFloatMethod(cls, mid_d);
                        if (!android_detail::clear_if_exception(env) && d > 0.0F)
                        {
                            display_density_ = static_cast<double>(d);
                        }
                    }
                }
                const core::text_alignment ha =
                    center_empty_view_
                        ? core::text_alignment::start
                        : ((kind_ == core::control_kind::label && (parent_is_grid || wrap_header_footer_) &&
                            (role == core::collection_child_role::header ||
                             role == core::collection_child_role::footer) &&
                            !owner.is_prop_set(core::prop_id::horizontal_text_alignment))
                               ? core::text_alignment::center
                               : owner.get<core::text_alignment>(core::prop_id::horizontal_text_alignment));
                const core::text_alignment va =
                    owner.is_prop_set(core::prop_id::vertical_text_alignment)
                        ? owner.get<core::text_alignment>(core::prop_id::vertical_text_alignment)
                        : ((kind_ == core::control_kind::label || kind_ == core::control_kind::text_cell)
                               ? core::text_alignment::start
                               : core::text_alignment::center);
                env->CallStaticVoidMethod(
                    cls, mid, view_.get(), to_java_argb(tc), has_tc ? JNI_TRUE : JNI_FALSE,
                    static_cast<jdouble>(owner.get<double>(core::prop_id::font_size)),
                    static_cast<jint>(owner.get<core::font_attributes>(core::prop_id::font_attributes)),
                    static_cast<jint>(ha),
                    static_cast<jint>(va),
                    static_cast<jint>(owner.get<std::int32_t>(core::prop_id::max_lines)),
                    static_cast<jint>(owner.get<core::text_decorations>(core::prop_id::text_decorations_prop)));
                (void)android_detail::clear_if_exception(env);
            }

            void flush_shape_props(JNIEnv* env, jclass cls, const ui::node& owner) const
            {
                jmethodID const mid =
                    env->GetStaticMethodID(cls, "setShapeProps", "(Landroid/view/View;IIIDDD[F[FIIDIIZ)V");
                if (android_detail::clear_if_exception(env) || mid == nullptr)
                {
                    return;
                }
                gfx::color fill_c = owner.is_prop_set(core::prop_id::color)
                                        ? owner.get<gfx::color>(core::prop_id::color)
                                        : gfx::try_solid_color(owner.get<gfx::paint>(core::prop_id::fill))
                                              .value_or(gfx::colors::transparent);
                if (kind_ == core::control_kind::box_view && fill_c.a <= 0.0F)
                {
                    if (owner.is_prop_set(core::prop_id::background_color))
                    {
                        fill_c = owner.get<gfx::color>(core::prop_id::background_color);
                    }
                    else if (const auto bg_sc = gfx::try_solid_color(owner.get<gfx::paint>(core::prop_id::background)))
                    {
                        fill_c = *bg_sc;
                    }
                }
                const gfx::color stroke_c = gfx::try_solid_color(owner.get<gfx::paint>(core::prop_id::stroke))
                                                .value_or(gfx::colors::transparent);

                std::vector<float> ops;
                if (kind_ == core::control_kind::line)
                {
                    ops = {0.0F,
                           static_cast<float>(owner.get<double>(core::prop_id::x1)),
                           static_cast<float>(owner.get<double>(core::prop_id::y1)),
                           1.0F,
                           static_cast<float>(owner.get<double>(core::prop_id::x2)),
                           static_cast<float>(owner.get<double>(core::prop_id::y2))};
                }
                else if (kind_ == core::control_kind::polygon || kind_ == core::control_kind::polyline)
                {
                    const auto& pts = owner.get<core::point_list>(core::prop_id::points);
                    for (std::size_t i = 0; i < pts.size(); ++i)
                    {
                        ops.push_back(i == 0 ? 0.0F : 1.0F);
                        ops.push_back(static_cast<float>(pts[i].x));
                        ops.push_back(static_cast<float>(pts[i].y));
                    }
                    if (kind_ == core::control_kind::polygon && !pts.empty())
                    {
                        ops.push_back(4.0F);
                    }
                }
                else if (kind_ == core::control_kind::path_shape)
                {
                    const gfx::path p = gfx::path::parse_svg(owner.get<std::string>(core::prop_id::path_data));
                    append_gfx_path_ops(p, ops);
                }

                std::vector<float> dashes;
                for (const double d : owner.get<core::double_list>(core::prop_id::stroke_dash_array))
                {
                    dashes.push_back(static_cast<float>(d));
                }

                double rx = owner.get<double>(core::prop_id::radius_x);
                double ry = owner.get<double>(core::prop_id::radius_y);
                if (kind_ == core::control_kind::rectangle)
                {
                    const double cr = std::max(rx, ry);
                    rx = cr;
                    ry = cr;
                }
                if (kind_ == core::control_kind::box_view && owner.is_prop_set(core::prop_id::corner_radius))
                {
                    const auto cr = owner.get<gfx::corner_radius>(core::prop_id::corner_radius);
                    rx = cr.top_left;
                    ry = cr.top_left;
                }

                const bool sq =
                    owner.get<core::indicator_shape>(core::prop_id::indicators_shape) ==
                    core::indicator_shape::square;
                const auto raw_cnt = owner.get<std::int32_t>(core::prop_id::count_prop);
                const auto max_vis = std::max(1, owner.get<std::int32_t>(core::prop_id::maximum_visible));
                const bool hide_s = owner.get<bool>(core::prop_id::hide_single);
                const std::int32_t vis_cnt = (raw_cnt <= 0 || (hide_s && raw_cnt <= 1)) ? 0 : std::min(raw_cnt, max_vis);
                const jint ind_argb = owner.is_prop_set(core::prop_id::indicator_color)
                                          ? to_java_argb(owner.get<gfx::color>(core::prop_id::indicator_color))
                                          : static_cast<jint>(0xFFD3D3D3);
                const jint sel_ind_argb =
                    owner.is_prop_set(core::prop_id::selected_indicator_color)
                        ? to_java_argb(owner.get<gfx::color>(core::prop_id::selected_indicator_color))
                        : static_cast<jint>(0xFF000000);
                jfloatArray const jops = make_jfloat_array(env, ops);
                jfloatArray const jdash = make_jfloat_array(env, dashes);

                env->CallStaticVoidMethod(
                    cls, mid, view_.get(), static_cast<jint>(kind_), to_java_argb(fill_c), to_java_argb(stroke_c),
                    static_cast<jdouble>(owner.get<double>(core::prop_id::stroke_thickness)),
                    static_cast<jdouble>(rx), static_cast<jdouble>(ry), jops, jdash,
                    static_cast<jint>(vis_cnt),
                    static_cast<jint>(owner.get<std::int32_t>(core::prop_id::position)),
                    static_cast<jdouble>(owner.get<double>(core::prop_id::indicator_size)),
                    ind_argb, sel_ind_argb,
                    sq ? JNI_TRUE : JNI_FALSE);
                (void)android_detail::clear_if_exception(env);

                jmethodID const extras_mid =
                    env->GetStaticMethodID(cls, "setShapeStyleExtras", "(Landroid/view/View;ZDII)V");
                if (!android_detail::clear_if_exception(env) && extras_mid != nullptr)
                {
                    const bool even_odd =
                        owner.get<core::fill_rule>(core::prop_id::fill_rule_prop) == core::fill_rule::even_odd;
                    env->CallStaticVoidMethod(
                        cls, extras_mid, view_.get(),
                        even_odd ? JNI_TRUE : JNI_FALSE,
                        static_cast<jdouble>(owner.get<double>(core::prop_id::stroke_dash_offset)),
                        static_cast<jint>(owner.get<core::pen_line_join>(core::prop_id::stroke_line_join)),
                        static_cast<jint>(owner.get<core::pen_line_cap>(core::prop_id::stroke_line_cap)));
                    (void)android_detail::clear_if_exception(env);
                }
            }

            core::control_kind kind_;
            core::node_handle handle_{};
            ui::ui_context* context_{nullptr};
            std::uint64_t ctx_token_{0};
            android_detail::global_ref view_;
            bool initial_flush_{true};
            mutable bool wrap_header_footer_{false};
            mutable bool center_empty_view_{false};
            mutable double display_density_{2.75};
            mutable double last_measured_w_{0.0};
        };

        class android_peer_factory final : public ui::native_peer_factory
        {
        public:
            [[nodiscard]] std::unique_ptr<ui::native_peer> create_peer(core::control_kind kind) override
            {
                return std::make_unique<android_peer>(kind);
            }
        };

        class android_dispatcher final : public core::dispatcher
        {
        public:
            [[nodiscard]] bool is_on_ui_thread() const noexcept override
            {
                bool attached = false;
                JNIEnv* const env = current_jni_env(attached);
                if (env == nullptr)
                {
                    return false;
                }
                bool on_main = false;
                if (jclass const cls = get_bridge_class(env))
                {
                    const android_detail::local_frame frame(env, 4);
                    if (frame.ok())
                    {
                        jmethodID const mid = env->GetStaticMethodID(cls, "isMainThread", "()Z");
                        if (!android_detail::clear_if_exception(env) && mid != nullptr)
                        {
                            on_main = env->CallStaticBooleanMethod(cls, mid) != JNI_FALSE;
                            (void)android_detail::clear_if_exception(env);
                        }
                    }
                }
                detach_if_needed(attached);
                return on_main;
            }

            void post(core::move_only_function<void()> fn) override
            {
                if (!fn)
                {
                    return;
                }
                bool attached = false;
                JNIEnv* const env = current_jni_env(attached);
                if (env == nullptr)
                {
                    return;
                }
                if (jclass const cls = get_bridge_class(env))
                {
                    const android_detail::local_frame frame(env, 4);
                    if (frame.ok())
                    {
                        jmethodID const mid = env->GetStaticMethodID(cls, "postRunnable", "(J)V");
                        if (!android_detail::clear_if_exception(env) && mid != nullptr)
                        {
                            auto* const heap_fn = new core::move_only_function<void()>(std::move(fn));
                            env->CallStaticVoidMethod(cls, mid, reinterpret_cast<jlong>(heap_fn));
                            if (android_detail::clear_if_exception(env))
                            {
                                delete heap_fn;
                            }
                        }
                    }
                }
                detach_if_needed(attached);
            }
        };

        void sync_collection_scroll_ranges(JNIEnv* env, jclass cls, jmethodID mid_range, const ui::node& n,
                                           double scale) noexcept
        {
            if (mid_range == nullptr || !n.is_visible())
            {
                return;
            }
            if (n.kind() == core::control_kind::collection_view && n.peer() != nullptr &&
                n.peer()->native_widget_handle() != nullptr)
            {
                const auto ls = n.get<core::items_layout_spec>(core::prop_id::items_layout);
                if (ls.kind != core::items_layout_kind::vertical_list)
                {
                    env->CallStaticVoidMethod(cls, mid_range, static_cast<jobject>(n.peer()->native_widget_handle()),
                                              static_cast<jint>(0));
                    (void)android_detail::clear_if_exception(env);
                }
                else
                {
                    const auto dp_to_px_ceil = [scale](double v) noexcept -> int {
                        return static_cast<int>(std::ceil(v * scale - 1e-3));
                    };
                    const double cv_y = n.frame().y;
                    const int cv_h_px = std::max(0, dp_to_px_ceil(cv_y + n.frame().height) - dp_to_px_ceil(cv_y));
                    int total_count = 0;
                    int vis_count = 0;
                    int max_bot_px = 0;
                    int first_vis_top_px = 0;
                    int last_vis_bot_px = 0;
                    for (const auto& c : n.children())
                    {
                        if (!c || !c->is_visible() ||
                            c->get<core::collection_child_role>(core::prop_id::child_role) ==
                                core::collection_child_role::empty_view)
                        {
                            continue;
                        }
                        const double slot_top_dp = c->frame().y - c->margin().top - cv_y;
                        const double slot_bot_dp = c->frame().y + c->frame().height + c->margin().bottom - cv_y;
                        const int top_px = dp_to_px_ceil(slot_top_dp);
                        const int bot_px = dp_to_px_ceil(slot_bot_dp);
                        ++total_count;
                        max_bot_px = std::max(max_bot_px, bot_px);
                        if (top_px < cv_h_px && bot_px > 0)
                        {
                            if (vis_count == 0)
                            {
                                first_vis_top_px = top_px;
                            }
                            last_vis_bot_px = bot_px;
                            ++vis_count;
                        }
                    }
                    jint range_px = 0;
                    if (cv_h_px > 0 && max_bot_px > cv_h_px && vis_count > 0 && total_count > 0)
                    {
                        const int laid_out_area = std::max(0, last_vis_bot_px - first_vis_top_px);
                        const int rv_range = static_cast<int>(static_cast<float>(laid_out_area) /
                                                              static_cast<float>(vis_count) *
                                                              static_cast<float>(total_count));
                        range_px = static_cast<jint>(std::max(cv_h_px, rv_range));
                    }
                    env->CallStaticVoidMethod(cls, mid_range, static_cast<jobject>(n.peer()->native_widget_handle()),
                                              range_px);
                    (void)android_detail::clear_if_exception(env);
                }
            }
            for (const auto& c : n.children())
            {
                if (c && c->is_visible())
                {
                    sync_collection_scroll_ranges(env, cls, mid_range, *c, scale);
                }
            }
        }
    } // namespace

    std::unique_ptr<platform_runtime> create_platform_runtime()
    {
        auto rt = std::make_unique<platform_runtime>();
        auto quit_flag = std::make_shared<std::atomic<bool>>(false);

        rt->backend_name = "android";
        rt->default_collection_item_font_size = 14.3;
        rt->default_collection_header_font_size = 14.3;
        rt->default_empty_view_font_size = 14.0;
        double density = 2.75;
        {
            bool attached = false;
            if (JNIEnv* const env = current_jni_env(attached); env != nullptr)
            {
                jclass const cls = get_bridge_class(env);
                if (cls != nullptr)
                {
                    const android_detail::local_frame dframe(env, 4);
                    if (dframe.ok())
                    {
                        jmethodID const dmid = env->GetStaticMethodID(cls, "getDisplayDensity", "()F");
                        if (!android_detail::clear_if_exception(env) && dmid != nullptr)
                        {
                            const jfloat d = env->CallStaticFloatMethod(cls, dmid);
                            if (!android_detail::clear_if_exception(env) && d > 0.0F)
                            {
                                density = static_cast<double>(d);
                            }
                        }
                    }
                }
            }
        }
        rt->collection_item_pixel_scale = density;
        rt->measure_pixel_scale = density;
        rt->collection_grid_untemplated_flexible_row_width = true;
        rt->named_font_large = std::floor(22.0 * density + 0.5) / density;
        rt->dispatcher = std::make_unique<android_dispatcher>();
        rt->frame_clock = std::make_unique<core::manual_frame_clock>();
        rt->peer_factory = std::make_unique<android_peer_factory>();
        rt->request_quit = [quit_flag]() { quit_flag->store(true, std::memory_order_release); };
        rt->run_loop = [quit_flag](const std::function<void()>& on_ready) -> int {
            if (on_ready)
            {
                on_ready();
            }
            while (!quit_flag->load(std::memory_order_acquire))
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            return 0;
        };
        rt->capture_png = [](ui::node& root, gfx::size viewport, double top_inset, double scale, bool dark_theme,
                             std::string_view png_path, double ui_scale, double bottom_inset) -> bool {
            (void)ui_scale;
            auto* const peer = root.peer();
            if (peer == nullptr || peer->native_widget_handle() == nullptr)
            {
                return false;
            }
            bool attached = false;
            JNIEnv* const env = current_jni_env(attached);
            if (env == nullptr)
            {
                return false;
            }
            jclass const cls = get_bridge_class(env);
            if (cls != nullptr && root.context() != nullptr)
            {
                const android_detail::local_frame dframe(env, 4);
                if (dframe.ok())
                {
                    jmethodID const dmid = env->GetStaticMethodID(cls, "getDisplayDensity", "()F");
                    if (!android_detail::clear_if_exception(env) && dmid != nullptr)
                    {
                        const jfloat d = env->CallStaticFloatMethod(cls, dmid);
                        if (!android_detail::clear_if_exception(env) && d > 0.0F)
                        {
                            root.context()->collection_item_pixel_scale = static_cast<double>(d);
                            root.context()->measure_pixel_scale = static_cast<double>(d);
                            root.context()->collection_grid_untemplated_flexible_row_width = true;
                            root.context()->named_font_large =
                                std::floor(22.0 * static_cast<double>(d) + 0.5) / static_cast<double>(d);
                        }
                    }
                }
            }
            const bool content_ignores_safe_area =
                root.kind() == core::control_kind::content_page && root.children().size() == 1 &&
                (root.children()[0]->kind() == core::control_kind::border ||
                 root.children()[0]->kind() == core::control_kind::table_view);
            const bool scroll_view_ignores_bottom_safe_area =
                root.kind() == core::control_kind::content_page && root.children().size() == 1 &&
                root.children()[0]->kind() == core::control_kind::scroll_view;
            const double safe_top =
                (!content_ignores_safe_area && std::isfinite(top_inset)) ? std::max(0.0, top_inset) : 0.0;
            const double safe_bottom =
                (!content_ignores_safe_area && !scroll_view_ignores_bottom_safe_area && std::isfinite(bottom_inset))
                    ? std::max(0.0, bottom_inset)
                    : 0.0;
            layout::layout_subtree(root, gfx::rect{0.0, 0.0, std::max(1.0, viewport.width),
                                                   std::max(1.0, viewport.height - safe_top - safe_bottom)});
            root.flush_native();

            bool ok = false;
            if (cls != nullptr)
            {
                const android_detail::local_frame frame(env, 8);
                if (frame.ok())
                {
                    const double eff_scale = (std::isfinite(scale) && scale > 0.0) ? scale : 1.0;
                    const jint top_px = static_cast<jint>(std::max(0.0, std::round(safe_top * eff_scale)));
                    const jint bot_px = static_cast<jint>(std::max(
                        0.0, std::round((std::isfinite(bottom_inset) ? std::max(0.0, bottom_inset) : 0.0) * eff_scale)));
                    if (scroll_view_ignores_bottom_safe_area && root.children()[0] != nullptr &&
                        root.children()[0]->peer() != nullptr &&
                        root.children()[0]->peer()->native_widget_handle() != nullptr)
                    {
                        jmethodID const mid_insets =
                            env->GetStaticMethodID(cls, "setScrollEdgeInsets", "(Landroid/view/View;II)V");
                        if (!android_detail::clear_if_exception(env) && mid_insets != nullptr)
                        {
                            env->CallStaticVoidMethod(
                                cls, mid_insets, static_cast<jobject>(root.children()[0]->peer()->native_widget_handle()),
                                top_px, bot_px);
                            (void)android_detail::clear_if_exception(env);
                        }
                    }
                    jmethodID const mid_range =
                        env->GetStaticMethodID(cls, "setCollectionScrollRangePx", "(Landroid/view/View;I)V");
                    if (!android_detail::clear_if_exception(env) && mid_range != nullptr)
                    {
                        sync_collection_scroll_ranges(env, cls, mid_range, root, eff_scale);
                    }
                    jmethodID const mid = env->GetStaticMethodID(
                        cls, "captureViewPng", "(Landroid/view/View;IIIZLjava/lang/String;)Z");
                    if (!android_detail::clear_if_exception(env) && mid != nullptr)
                    {
                        const jint w_px = static_cast<jint>(std::max(1.0, std::round(viewport.width * eff_scale)));
                        const jint h_px = static_cast<jint>(std::max(1.0, std::round(viewport.height * eff_scale)));
                        if (jstring const jpath = make_jstring_checked(env, png_path))
                        {
                            ok = env->CallStaticBooleanMethod(cls, mid, static_cast<jobject>(peer->native_widget_handle()),
                                                              w_px, h_px, top_px, dark_theme ? JNI_TRUE : JNI_FALSE,
                                                              jpath) != JNI_FALSE;
                            if (android_detail::clear_if_exception(env))
                            {
                                ok = false;
                            }
                        }
                    }
                }
            }
            detach_if_needed(attached);
            return ok;
        };
        return rt;
    }
} // namespace natui::hosting

extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void* reserved)
{
    (void)reserved;
    natui::hosting::g_jvm.store(vm, std::memory_order_release);
    JNIEnv* env = nullptr;
    if (vm != nullptr && vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_OK && env != nullptr)
    {
        (void)natui::hosting::get_bridge_class(env);
    }
    return JNI_VERSION_1_6;
}

extern "C" JNIEXPORT void JNICALL JNI_OnUnload(JavaVM* vm, void* reserved)
{
    (void)reserved;
    JNIEnv* env = nullptr;
    if (vm != nullptr && vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_OK && env != nullptr)
    {
        const std::scoped_lock lock(natui::hosting::g_bridge_mutex);
        if (natui::hosting::g_bridge_class != nullptr)
        {
            env->DeleteGlobalRef(natui::hosting::g_bridge_class);
            natui::hosting::g_bridge_class = nullptr;
        }
    }
    natui::hosting::g_jvm.store(nullptr, std::memory_order_release);
}

extern "C" JNIEXPORT void JNICALL Java_dev_natui_NatuiBridge_nativeOnClick(JNIEnv* env, jclass cls, jlong ctx_token,
                                                                            jlong handle_raw)
{
    (void)env;
    (void)cls;
    if (auto* const ctx = natui::hosting::lookup_ctx(static_cast<std::uint64_t>(ctx_token)))
    {
        const natui::core::node_handle h{static_cast<std::uint64_t>(handle_raw)};
        if (natui::ui::node* const n = ctx->resolve(h))
        {
            n->send_clicked();
        }
    }
}

extern "C" JNIEXPORT void JNICALL Java_dev_natui_NatuiBridge_nativeOnTextChanged(JNIEnv* env, jclass cls,
                                                                                  jlong ctx_token, jlong handle_raw,
                                                                                  jstring new_text)
{
    (void)cls;
    if (env == nullptr || new_text == nullptr)
    {
        return;
    }
    const char* const utf8 = env->GetStringUTFChars(new_text, nullptr);
    std::string owned = (utf8 != nullptr) ? std::string(utf8) : std::string{};
    if (utf8 != nullptr)
    {
        env->ReleaseStringUTFChars(new_text, utf8);
    }
    if (auto* const ctx = natui::hosting::lookup_ctx(static_cast<std::uint64_t>(ctx_token)))
    {
        const natui::core::node_handle h{static_cast<std::uint64_t>(handle_raw)};
        if (natui::ui::node* const n = ctx->resolve(h))
        {
            n->send_text_changed_from_native(std::move(owned));
        }
    }
}

extern "C" JNIEXPORT void JNICALL Java_dev_natui_NatuiBridge_nativeInvokePosted(JNIEnv* env, jclass cls, jlong fn_ptr)
{
    (void)env;
    (void)cls;
    auto* const fn = reinterpret_cast<natui::core::move_only_function<void()>*>(fn_ptr);
    if (fn != nullptr)
    {
        if (*fn)
        {
            (*fn)();
        }
        delete fn;
    }
}
