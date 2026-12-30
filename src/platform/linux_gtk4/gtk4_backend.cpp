#include "natui/hosting/backend.hpp"

#include <gdk-pixbuf/gdk-pixbuf.h>
#include <gtk/gtk.h>
#include <pango/pangocairo.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <iomanip>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "natui/core/prop_value.hpp"
#include "natui/core/schema.hpp"
#include "natui/core/utf8.hpp"
#include "natui/gfx/color.hpp"
#include "natui/gfx/geometry.hpp"
#include "natui/gfx/paint.hpp"
#include "natui/gfx/path.hpp"
#include "natui/layout/layout_engine.hpp"
#include "natui/os/boundaries.hpp"
#include "natui/ui/node.hpp"

namespace natui::hosting
{
    namespace
    {
        std::atomic<std::uint64_t> g_next_css_id{1U};

        struct gtk_callback_ctx
        {
            ui::ui_context* context{nullptr};
            core::node_handle handle{};
        };

        void destroy_callback_ctx(gpointer data, GClosure* closure)
        {
            (void)closure;
            delete static_cast<gtk_callback_ctx*>(data);
        }

        [[nodiscard]] const char* safe_utf8_cstr(const std::string& text) noexcept
        {
            return (core::is_valid_utf8(text) && !core::contains_nul(text)) ? text.c_str() : "";
        }

        [[nodiscard]] std::string format_css_rgba(gfx::color c)
        {
            const int r = std::clamp(static_cast<int>(std::lround(c.r * 255.0F)), 0, 255);
            const int g = std::clamp(static_cast<int>(std::lround(c.g * 255.0F)), 0, 255);
            const int b = std::clamp(static_cast<int>(std::lround(c.b * 255.0F)), 0, 255);
            const double a = std::clamp(static_cast<double>(c.a), 0.0, 1.0);
            std::ostringstream os;
            os << "rgba(" << r << ',' << g << ',' << b << ',' << std::fixed << std::setprecision(3) << a << ')';
            return os.str();
        }

        [[nodiscard]] std::string format_hex_rgb(gfx::color c)
        {
            const int r = std::clamp(static_cast<int>(std::lround(c.r * 255.0F)), 0, 255);
            const int g = std::clamp(static_cast<int>(std::lround(c.g * 255.0F)), 0, 255);
            const int b = std::clamp(static_cast<int>(std::lround(c.b * 255.0F)), 0, 255);
            char buf[8]{};
            std::snprintf(buf, sizeof(buf), "#%02X%02X%02X", r, g, b);
            return std::string(buf);
        }

        [[nodiscard]] std::string sanitize_css_font_family(std::string_view family)
        {
            std::string out;
            out.reserve(family.size());
            for (const char ch : family)
            {
                if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == ' ' ||
                    ch == '-' || ch == '_')
                {
                    out.push_back(ch);
                }
            }
            return out;
        }

        [[nodiscard]] std::string escape_pango_text(const std::string& text)
        {
            const char* const safe = safe_utf8_cstr(text);
            gchar* const escaped = g_markup_escape_text(safe, -1);
            if (escaped == nullptr)
            {
                return {};
            }
            std::string out(escaped);
            g_free(escaped);
            return out;
        }

        [[nodiscard]] std::string build_pango_markup(const ui::node& owner, bool& out_is_markup)
        {
            const auto decs = owner.is_prop_set(core::prop_id::text_decorations_prop)
                                  ? owner.get<core::text_decorations>(core::prop_id::text_decorations_prop)
                                  : core::text_decorations::none;
            const auto& spans = owner.get<core::formatted_text_spans>(core::prop_id::formatted_text);

            if (!spans.empty())
            {
                out_is_markup = true;
                std::ostringstream os;
                for (const auto& sp : spans)
                {
                    os << "<span";
                    if (sp.text_color.a > 0.0F)
                    {
                        os << " foreground=\"" << format_hex_rgb(sp.text_color) << "\"";
                    }
                    if (sp.background_color.a > 0.0F)
                    {
                        os << " background=\"" << format_hex_rgb(sp.background_color) << "\"";
                    }
                    if (sp.font_size > 0.0 && std::isfinite(sp.font_size))
                    {
                        const long pango_size = static_cast<long>(std::llround(sp.font_size * PANGO_SCALE));
                        os << " size=\"" << pango_size << "\"";
                    }
                    const auto attrs_bits = static_cast<std::uint8_t>(sp.font_attrs);
                    if ((attrs_bits & static_cast<std::uint8_t>(core::font_attributes::bold)) != 0U)
                    {
                        os << " weight=\"bold\"";
                    }
                    if ((attrs_bits & static_cast<std::uint8_t>(core::font_attributes::italic)) != 0U)
                    {
                        os << " style=\"italic\"";
                    }
                    const std::string fam = sanitize_css_font_family(sp.font_family);
                    if (!fam.empty())
                    {
                        os << " font_family=\"" << fam << "\"";
                    }
                    const auto eff_decs = static_cast<std::uint8_t>(sp.decorations) | static_cast<std::uint8_t>(decs);
                    if ((eff_decs & static_cast<std::uint8_t>(core::text_decorations::underline)) != 0U)
                    {
                        os << " underline=\"single\"";
                    }
                    if ((eff_decs & static_cast<std::uint8_t>(core::text_decorations::strikethrough)) != 0U)
                    {
                        os << " strikethrough=\"true\"";
                    }
                    os << '>' << escape_pango_text(sp.text) << "</span>";
                }
                return os.str();
            }

            const std::uint8_t dec_bits = static_cast<std::uint8_t>(decs);
            const double char_spacing = owner.is_prop_set(core::prop_id::character_spacing)
                                            ? owner.get<double>(core::prop_id::character_spacing)
                                            : 0.0;
            if (dec_bits != 0U || (std::isfinite(char_spacing) && std::abs(char_spacing) > 0.01))
            {
                out_is_markup = true;
                std::ostringstream os;
                os << "<span";
                if ((dec_bits & static_cast<std::uint8_t>(core::text_decorations::underline)) != 0U)
                {
                    os << " underline=\"single\"";
                }
                if ((dec_bits & static_cast<std::uint8_t>(core::text_decorations::strikethrough)) != 0U)
                {
                    os << " strikethrough=\"true\"";
                }
                if (std::isfinite(char_spacing) && std::abs(char_spacing) > 0.01)
                {
                    const long ls = static_cast<long>(std::llround(char_spacing * 0.5 * PANGO_SCALE));
                    os << " letter_spacing=\"" << ls << "\"";
                }
                os << '>' << escape_pango_text(owner.text()) << "</span>";
                return os.str();
            }

            out_is_markup = false;
            return owner.text();
        }

        [[nodiscard]] std::optional<std::filesystem::path> resolve_asset_image_path(const ui::ui_context* ctx,
                                                                                  std::string_view raw_source)
        {
            if (ctx == nullptr || ctx->asset_root.empty() || raw_source.empty() ||
                !core::is_valid_utf8(raw_source) || core::contains_nul(raw_source))
            {
                return std::nullopt;
            }
            if (os::browser::validate_http_url(raw_source))
            {
                return std::nullopt;
            }

            const std::filesystem::path root(ctx->asset_root);
            const std::filesystem::path images_root = root / "Images";
            static constexpr std::array<std::string_view, 5> k_exts{"", ".png", ".jpg", ".jpeg", ".gif"};

            for (const auto ext : k_exts)
            {
                std::string cand(raw_source);
                cand.append(ext);
                if (auto resolved = os::file_system::resolve_bundle_path(images_root, cand);
                    resolved && std::filesystem::is_regular_file(*resolved))
                {
                    return resolved;
                }
                if (auto resolved = os::file_system::resolve_bundle_path(root, cand);
                    resolved && std::filesystem::is_regular_file(*resolved))
                {
                    return resolved;
                }
            }
            return std::nullopt;
        }

        [[nodiscard]] cairo_surface_t* load_cairo_surface_from_file(const std::filesystem::path& file_path)
        {
            const std::string path_str = file_path.string();
            GError* err = nullptr;
            GdkPixbuf* const pb = gdk_pixbuf_new_from_file(path_str.c_str(), &err);
            if (err != nullptr)
            {
                g_error_free(err);
            }
            if (pb == nullptr)
            {
                return nullptr;
            }
            const int w = gdk_pixbuf_get_width(pb);
            const int h = gdk_pixbuf_get_height(pb);
            const int n_ch = gdk_pixbuf_get_n_channels(pb);
            const int src_stride = gdk_pixbuf_get_rowstride(pb);
            const guchar* const pixels = gdk_pixbuf_read_pixels(pb);

            if (w <= 0 || h <= 0 || (n_ch != 3 && n_ch != 4) || pixels == nullptr)
            {
                g_object_unref(pb);
                return nullptr;
            }

            cairo_surface_t* const surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
            if (cairo_surface_status(surf) != CAIRO_STATUS_SUCCESS)
            {
                cairo_surface_destroy(surf);
                g_object_unref(pb);
                return nullptr;
            }

            cairo_surface_flush(surf);
            unsigned char* const dst = cairo_image_surface_get_data(surf);
            const int dst_stride = cairo_image_surface_get_stride(surf);

            for (int y = 0; y < h; ++y)
            {
                const guchar* const srow = pixels + y * src_stride;
                auto* const drow = reinterpret_cast<std::uint32_t*>(dst + y * dst_stride);
                for (int x = 0; x < w; ++x)
                {
                    const guchar* const sp = srow + x * n_ch;
                    const std::uint32_t r = sp[0];
                    const std::uint32_t g = sp[1];
                    const std::uint32_t b = sp[2];
                    const std::uint32_t a = (n_ch == 4) ? sp[3] : 255U;
                    // Premultiply RGB into host-endian ARGB32 as expected by Cairo.
                    const std::uint32_t pr = (r * a + 127U) / 255U;
                    const std::uint32_t pg = (g * a + 127U) / 255U;
                    const std::uint32_t pb_v = (b * a + 127U) / 255U;
                    drow[x] = (a << 24U) | (pr << 16U) | (pg << 8U) | pb_v;
                }
            }
            cairo_surface_mark_dirty(surf);
            g_object_unref(pb);
            return surf;
        }

        void append_rounded_rect_path(cairo_t* cr, double x, double y, double w, double h,
                                      gfx::corner_radius cr_rad)
        {
            if (w <= 0.0 || h <= 0.0)
            {
                return;
            }
            const double max_r = std::min(w, h) * 0.5;
            const double tl = std::clamp(cr_rad.top_left, 0.0, max_r);
            const double tr = std::clamp(cr_rad.top_right, 0.0, max_r);
            const double br = std::clamp(cr_rad.bottom_right, 0.0, max_r);
            const double bl = std::clamp(cr_rad.bottom_left, 0.0, max_r);
            constexpr double k_deg = 3.14159265358979323846 / 180.0;

            cairo_new_sub_path(cr);
            cairo_arc(cr, x + w - tr, y + tr, tr, -90.0 * k_deg, 0.0);
            cairo_arc(cr, x + w - br, y + h - br, br, 0.0, 90.0 * k_deg);
            cairo_arc(cr, x + bl, y + h - bl, bl, 90.0 * k_deg, 180.0 * k_deg);
            cairo_arc(cr, x + tl, y + tl, tl, 180.0 * k_deg, 270.0 * k_deg);
            cairo_close_path(cr);
        }

        [[nodiscard]] bool apply_cairo_paint(cairo_t* cr, const gfx::paint& paint, double w, double h)
        {
            if (const auto solid = gfx::try_solid_color(paint))
            {
                if (solid->a <= 0.0F)
                {
                    return false;
                }
                cairo_set_source_rgba(cr, solid->r, solid->g, solid->b, solid->a);
                return true;
            }
            if (const auto* lin = std::get_if<gfx::linear_gradient_paint>(&paint))
            {
                if (lin->stops.empty())
                {
                    return false;
                }
                cairo_pattern_t* const pat = cairo_pattern_create_linear(lin->start.x * w, lin->start.y * h,
                                                                         lin->end.x * w, lin->end.y * h);
                for (const auto& st : lin->stops)
                {
                    cairo_pattern_add_color_stop_rgba(pat, std::clamp(static_cast<double>(st.offset), 0.0, 1.0),
                                                      st.value.r, st.value.g, st.value.b, st.value.a);
                }
                cairo_set_source(cr, pat);
                cairo_pattern_destroy(pat);
                return true;
            }
            if (const auto* rad = std::get_if<gfx::radial_gradient_paint>(&paint))
            {
                if (rad->stops.empty())
                {
                    return false;
                }
                const double r_px = std::max(1.0, rad->radius * std::max(w, h));
                cairo_pattern_t* const pat =
                    cairo_pattern_create_radial(rad->center.x * w, rad->center.y * h, 0.0, rad->center.x * w,
                                                rad->center.y * h, r_px);
                for (const auto& st : rad->stops)
                {
                    cairo_pattern_add_color_stop_rgba(pat, std::clamp(static_cast<double>(st.offset), 0.0, 1.0),
                                                      st.value.r, st.value.g, st.value.b, st.value.a);
                }
                cairo_set_source(cr, pat);
                cairo_pattern_destroy(pat);
                return true;
            }
            return false;
        }

        struct gtk_shape_draw_state
        {
            core::control_kind kind{core::control_kind::box_view};
            gfx::color bg_color{0.0F, 0.0F, 0.0F, 0.0F};
            gfx::paint background;
            gfx::paint fill;
            gfx::paint stroke;
            double stroke_thickness{1.0};
            double stroke_dash_offset{0.0};
            core::double_list stroke_dash_array;
            gfx::corner_radius corner_radius{0.0};
            double radius_x{0.0};
            double radius_y{0.0};
            double x1{0.0};
            double y1{0.0};
            double x2{0.0};
            double y2{0.0};
            core::point_list points;
            std::string path_data;
            core::fill_rule fill_rule{core::fill_rule::even_odd};
            core::pen_line_cap line_cap{core::pen_line_cap::flat};
            core::pen_line_join line_join{core::pen_line_join::miter};
            core::stretch_mode shape_aspect{core::stretch_mode::none};
            std::int32_t count{0};
            std::int32_t position{0};
            double indicator_size{6.0};
            std::int32_t maximum_visible{1000000};
            bool hide_single{true};
            gfx::color indicator_color{0.7F, 0.7F, 0.7F, 1.0F};
            gfx::color selected_indicator_color{0.31F, 0.27F, 0.90F, 1.0F};
            core::indicator_shape indicators_shape{core::indicator_shape::circle};
        };

        void capture_shape_state_from_node(const ui::node& n, gtk_shape_draw_state& s)
        {
            s.kind = n.kind();
            s.bg_color = n.is_prop_set(core::prop_id::color)
                             ? n.get<gfx::color>(core::prop_id::color)
                             : n.get<gfx::color>(core::prop_id::background_color);
            s.background = n.get<gfx::paint>(core::prop_id::background);
            s.fill = n.get<gfx::paint>(core::prop_id::fill);
            s.stroke = n.get<gfx::paint>(core::prop_id::stroke);
            s.stroke_thickness = n.get<double>(core::prop_id::stroke_thickness);
            s.stroke_dash_offset = n.get<double>(core::prop_id::stroke_dash_offset);
            s.stroke_dash_array = n.get<core::double_list>(core::prop_id::stroke_dash_array);
            s.corner_radius = n.get<gfx::corner_radius>(core::prop_id::corner_radius);
            s.radius_x = n.get<double>(core::prop_id::radius_x);
            s.radius_y = n.get<double>(core::prop_id::radius_y);
            s.x1 = n.get<double>(core::prop_id::x1);
            s.y1 = n.get<double>(core::prop_id::y1);
            s.x2 = n.get<double>(core::prop_id::x2);
            s.y2 = n.get<double>(core::prop_id::y2);
            s.points = n.get<core::point_list>(core::prop_id::points);
            s.path_data = n.get<std::string>(core::prop_id::path_data);
            s.fill_rule = n.get<core::fill_rule>(core::prop_id::fill_rule_prop);
            s.line_cap = n.get<core::pen_line_cap>(core::prop_id::stroke_line_cap);
            s.line_join = n.get<core::pen_line_join>(core::prop_id::stroke_line_join);
            s.shape_aspect = n.get<core::stretch_mode>(core::prop_id::shape_aspect);
            s.count = n.get<std::int32_t>(core::prop_id::count_prop);
            s.position = n.get<std::int32_t>(core::prop_id::position);
            s.indicator_size = n.get<double>(core::prop_id::indicator_size);
            s.maximum_visible = n.get<std::int32_t>(core::prop_id::maximum_visible);
            s.hide_single = n.get<bool>(core::prop_id::hide_single);
            if (n.is_prop_set(core::prop_id::indicator_color))
            {
                s.indicator_color = n.get<gfx::color>(core::prop_id::indicator_color);
            }
            if (n.is_prop_set(core::prop_id::selected_indicator_color))
            {
                s.selected_indicator_color = n.get<gfx::color>(core::prop_id::selected_indicator_color);
            }
            s.indicators_shape = n.get<core::indicator_shape>(core::prop_id::indicators_shape);
        }

        void render_shape_state(cairo_t* cr, const gtk_shape_draw_state& s, double w, double h)
        {
            if (w <= 0.0 || h <= 0.0)
            {
                return;
            }
            cairo_save(cr);

            if (s.kind == core::control_kind::indicator_view)
            {
                const int total = std::max(0, std::min(s.count, s.maximum_visible));
                if (total > 0 && !(s.hide_single && total == 1))
                {
                    const double dot = std::clamp(s.indicator_size, 2.0, 48.0);
                    const double gap = std::max(4.0, dot * 0.75);
                    const double total_w = static_cast<double>(total) * dot + static_cast<double>(total - 1) * gap;
                    const double start_x = (w - total_w) * 0.5;
                    const double cy = h * 0.5;
                    for (int i = 0; i < total; ++i)
                    {
                        const double x = start_x + static_cast<double>(i) * (dot + gap);
                        const double y = cy - dot * 0.5;
                        const gfx::color col = (i == s.position) ? s.selected_indicator_color : s.indicator_color;
                        cairo_set_source_rgba(cr, col.r, col.g, col.b, col.a);
                        if (s.indicators_shape == core::indicator_shape::square)
                        {
                            cairo_rectangle(cr, x, y, dot, dot);
                        }
                        else
                        {
                            cairo_new_sub_path(cr);
                            cairo_arc(cr, x + dot * 0.5, cy, dot * 0.5, 0.0, 2.0 * 3.14159265358979323846);
                        }
                        cairo_fill(cr);
                    }
                }
                cairo_restore(cr);
                return;
            }

            if (s.kind == core::control_kind::box_view)
            {
                append_rounded_rect_path(cr, 0.0, 0.0, w, h, s.corner_radius);
                if (!apply_cairo_paint(cr, s.background, w, h))
                {
                    if (s.bg_color.a > 0.0F)
                    {
                        cairo_set_source_rgba(cr, s.bg_color.r, s.bg_color.g, s.bg_color.b, s.bg_color.a);
                        cairo_fill(cr);
                    }
                    else
                    {
                        cairo_new_path(cr);
                    }
                }
                else
                {
                    cairo_fill(cr);
                }
                cairo_restore(cr);
                return;
            }

            cairo_set_fill_rule(cr, s.fill_rule == core::fill_rule::non_zero ? CAIRO_FILL_RULE_WINDING
                                                                             : CAIRO_FILL_RULE_EVEN_ODD);

            const double stroke_w = (std::isfinite(s.stroke_thickness) && s.stroke_thickness > 0.0)
                                        ? s.stroke_thickness
                                        : 0.0;
            const double half = stroke_w * 0.5;

            auto build_shape_path = [&]() {
                if (s.kind == core::control_kind::ellipse)
                {
                    const double rx = std::max(0.5, (w - stroke_w) * 0.5);
                    const double ry = std::max(0.5, (h - stroke_w) * 0.5);
                    cairo_save(cr);
                    cairo_translate(cr, w * 0.5, h * 0.5);
                    cairo_scale(cr, rx, ry);
                    cairo_new_sub_path(cr);
                    cairo_arc(cr, 0.0, 0.0, 1.0, 0.0, 2.0 * 3.14159265358979323846);
                    cairo_restore(cr);
                }
                else if (s.kind == core::control_kind::rectangle)
                {
                    const double rw = std::max(0.0, w - stroke_w);
                    const double rh = std::max(0.0, h - stroke_w);
                    const gfx::corner_radius cr_rad =
                        (s.radius_x > 0.0 || s.radius_y > 0.0)
                            ? gfx::corner_radius{std::max(s.radius_x, s.radius_y)}
                            : s.corner_radius;
                    append_rounded_rect_path(cr, half, half, rw, rh, cr_rad);
                }
                else if (s.kind == core::control_kind::line)
                {
                    cairo_move_to(cr, s.x1, s.y1);
                    cairo_line_to(cr, s.x2, s.y2);
                }
                else if ((s.kind == core::control_kind::polygon || s.kind == core::control_kind::polyline) &&
                         !s.points.empty())
                {
                    cairo_move_to(cr, s.points[0].x, s.points[0].y);
                    for (std::size_t i = 1; i < s.points.size(); ++i)
                    {
                        cairo_line_to(cr, s.points[i].x, s.points[i].y);
                    }
                    if (s.kind == core::control_kind::polygon)
                    {
                        cairo_close_path(cr);
                    }
                }
                else if (s.kind == core::control_kind::path_shape && !s.path_data.empty())
                {
                    const gfx::path parsed = gfx::path::parse_svg(s.path_data);
                    const auto& ops = parsed.operations();
                    const auto& pts = parsed.points();
                    double cur_x = 0.0;
                    double cur_y = 0.0;
                    std::size_t pi = 0U;
                    cairo_save(cr);
                    if (s.shape_aspect != core::stretch_mode::none)
                    {
                        const gfx::rect b = parsed.bounds();
                        if (b.width > 0.001 && b.height > 0.001)
                        {
                            double sx = (w - stroke_w) / b.width;
                            double sy = (h - stroke_w) / b.height;
                            if (s.shape_aspect == core::stretch_mode::uniform)
                            {
                                const double uni = std::min(sx, sy);
                                sx = uni;
                                sy = uni;
                            }
                            else if (s.shape_aspect == core::stretch_mode::uniform_to_fill)
                            {
                                const double uni = std::max(sx, sy);
                                sx = uni;
                                sy = uni;
                            }
                            cairo_translate(cr, half - b.x * sx, half - b.y * sy);
                            cairo_scale(cr, sx, sy);
                        }
                    }
                    for (const auto op : ops)
                    {
                        switch (op)
                        {
                            case gfx::path_op::move:
                                if (pi < pts.size())
                                {
                                    cur_x = pts[pi].x;
                                    cur_y = pts[pi].y;
                                    cairo_move_to(cr, cur_x, cur_y);
                                    ++pi;
                                }
                                break;
                            case gfx::path_op::line:
                                if (pi < pts.size())
                                {
                                    cur_x = pts[pi].x;
                                    cur_y = pts[pi].y;
                                    cairo_line_to(cr, cur_x, cur_y);
                                    ++pi;
                                }
                                break;
                            case gfx::path_op::quad:
                                if (pi + 1U < pts.size())
                                {
                                    const gfx::point q = pts[pi];
                                    const gfx::point end_pt = pts[pi + 1U];
                                    // Exact degree elevation from quadratic to cubic Bezier.
                                    const double c1x = cur_x + (2.0 / 3.0) * (q.x - cur_x);
                                    const double c1y = cur_y + (2.0 / 3.0) * (q.y - cur_y);
                                    const double c2x = end_pt.x + (2.0 / 3.0) * (q.x - end_pt.x);
                                    const double c2y = end_pt.y + (2.0 / 3.0) * (q.y - end_pt.y);
                                    cairo_curve_to(cr, c1x, c1y, c2x, c2y, end_pt.x, end_pt.y);
                                    cur_x = end_pt.x;
                                    cur_y = end_pt.y;
                                    pi += 2U;
                                }
                                break;
                            case gfx::path_op::cubic:
                                if (pi + 2U < pts.size())
                                {
                                    cairo_curve_to(cr, pts[pi].x, pts[pi].y, pts[pi + 1U].x, pts[pi + 1U].y,
                                                   pts[pi + 2U].x, pts[pi + 2U].y);
                                    cur_x = pts[pi + 2U].x;
                                    cur_y = pts[pi + 2U].y;
                                    pi += 3U;
                                }
                                break;
                            case gfx::path_op::close:
                                cairo_close_path(cr);
                                break;
                        }
                    }
                    cairo_restore(cr);
                }
            };

            build_shape_path();
            if (s.kind != core::control_kind::line && s.kind != core::control_kind::polyline)
            {
                const bool has_fill = apply_cairo_paint(cr, s.fill, w, h);
                if (has_fill)
                {
                    cairo_fill_preserve(cr);
                }
            }

            if (stroke_w > 0.0 && apply_cairo_paint(cr, s.stroke, w, h))
            {
                cairo_set_line_width(cr, stroke_w);
                cairo_set_line_cap(cr, s.line_cap == core::pen_line_cap::round    ? CAIRO_LINE_CAP_ROUND
                                       : s.line_cap == core::pen_line_cap::square ? CAIRO_LINE_CAP_SQUARE
                                                                                  : CAIRO_LINE_CAP_BUTT);
                cairo_set_line_join(cr, s.line_join == core::pen_line_join::round   ? CAIRO_LINE_JOIN_ROUND
                                        : s.line_join == core::pen_line_join::bevel ? CAIRO_LINE_JOIN_BEVEL
                                                                                    : CAIRO_LINE_JOIN_MITER);
                if (!s.stroke_dash_array.empty())
                {
                    std::vector<double> dashes;
                    dashes.reserve(s.stroke_dash_array.size());
                    for (const double d : s.stroke_dash_array)
                    {
                        dashes.push_back(std::max(0.5, d * stroke_w));
                    }
                    cairo_set_dash(cr, dashes.data(), static_cast<int>(dashes.size()),
                                   s.stroke_dash_offset * stroke_w);
                }
                cairo_stroke(cr);
            }
            else
            {
                cairo_new_path(cr);
            }

            cairo_restore(cr);
        }

        void draw_gtk_shape(GtkDrawingArea* area, cairo_t* cr, int width, int height, gpointer user_data)
        {
            (void)area;
            const auto* const state = static_cast<const gtk_shape_draw_state*>(user_data);
            if (state != nullptr)
            {
                render_shape_state(cr, *state, static_cast<double>(width), static_cast<double>(height));
            }
        }

        void destroy_shape_state(gpointer data)
        {
            delete static_cast<gtk_shape_draw_state*>(data);
        }

        void on_gtk_button_clicked(GtkButton* btn, gpointer user_data)
        {
            (void)btn;
            const auto* const cb = static_cast<const gtk_callback_ctx*>(user_data);
            if (cb != nullptr && cb->context != nullptr && !cb->handle.is_null())
            {
                if (ui::node* const n = cb->context->resolve(cb->handle); n != nullptr)
                {
                    n->send_clicked();
                }
            }
        }

        void on_gtk_editable_changed(GtkEditable* ed, gpointer user_data)
        {
            const auto* const cb = static_cast<const gtk_callback_ctx*>(user_data);
            if (cb != nullptr && cb->context != nullptr && !cb->handle.is_null() && ed != nullptr)
            {
                const char* const txt = gtk_editable_get_text(ed);
                std::string owned = (txt != nullptr) ? std::string(txt) : std::string{};
                if (ui::node* const n = cb->context->resolve(cb->handle); n != nullptr)
                {
                    n->send_text_changed_from_native(std::move(owned));
                }
            }
        }

        void on_gtk_text_buffer_changed(GtkTextBuffer* buf, gpointer user_data)
        {
            const auto* const cb = static_cast<const gtk_callback_ctx*>(user_data);
            if (cb != nullptr && cb->context != nullptr && !cb->handle.is_null() && buf != nullptr)
            {
                GtkTextIter start{};
                GtkTextIter end{};
                gtk_text_buffer_get_bounds(buf, &start, &end);
                gchar* const txt = gtk_text_buffer_get_text(buf, &start, &end, FALSE);
                std::string owned = (txt != nullptr) ? std::string(txt) : std::string{};
                g_free(txt);
                if (ui::node* const n = cb->context->resolve(cb->handle); n != nullptr)
                {
                    n->send_text_changed_from_native(std::move(owned));
                }
            }
        }

        void ensure_gtk_initialized()
        {
            static const bool initialized = []() -> bool {
                return gtk_init_check() != FALSE;
            }();
            (void)initialized;
        }

        class gtk4_peer final : public ui::native_peer
        {
        public:
            explicit gtk4_peer(core::control_kind kind) : kind_(kind)
            {
                const std::uint64_t id = g_next_css_id.fetch_add(1U, std::memory_order_relaxed);
                css_class_ = "natui-w-" + std::to_string(id);
            }

            ~gtk4_peer() override
            {
                gtk4_peer::unmount();
            }

            void mount(ui::node& owner, core::node_handle handle) override
            {
                ensure_gtk_initialized();
                handle_ = handle;
                context_ = owner.context();

                switch (kind_)
                {
                    case core::control_kind::label:
                    case core::control_kind::text_cell:
                    case core::control_kind::date_picker:
                    case core::control_kind::time_picker:
                    case core::control_kind::web_view:
                    case core::control_kind::hybrid_web_view:
                        widget_ = gtk_label_new("");
                        gtk_label_set_xalign(GTK_LABEL(widget_), 0.0F);
                        break;
                    case core::control_kind::button:
                    {
                        widget_ = gtk_button_new_with_label("");
                        auto* const cb = new gtk_callback_ctx{context_, handle};
                        signal_object_ = G_OBJECT(widget_);
                        signal_id_ = g_signal_connect_data(
                            widget_, "clicked", G_CALLBACK(on_gtk_button_clicked), cb, destroy_callback_ctx,
                            G_CONNECT_DEFAULT);
                        break;
                    }
                    case core::control_kind::image_button:
                    {
                        widget_ = gtk_button_new();
                        inner_picture_ = gtk_picture_new();
                        gtk_button_set_child(GTK_BUTTON(widget_), inner_picture_);
                        auto* const cb = new gtk_callback_ctx{context_, handle};
                        signal_object_ = G_OBJECT(widget_);
                        signal_id_ = g_signal_connect_data(
                            widget_, "clicked", G_CALLBACK(on_gtk_button_clicked), cb, destroy_callback_ctx,
                            G_CONNECT_DEFAULT);
                        break;
                    }
                    case core::control_kind::entry:
                    case core::control_kind::entry_cell:
                    {
                        widget_ = gtk_entry_new();
                        auto* const cb = new gtk_callback_ctx{context_, handle};
                        signal_object_ = G_OBJECT(widget_);
                        signal_id_ = g_signal_connect_data(
                            widget_, "changed", G_CALLBACK(on_gtk_editable_changed), cb, destroy_callback_ctx,
                            G_CONNECT_DEFAULT);
                        break;
                    }
                    case core::control_kind::search_bar:
                    {
                        widget_ = gtk_search_entry_new();
                        auto* const cb = new gtk_callback_ctx{context_, handle};
                        signal_object_ = G_OBJECT(widget_);
                        signal_id_ = g_signal_connect_data(
                            widget_, "changed", G_CALLBACK(on_gtk_editable_changed), cb, destroy_callback_ctx,
                            G_CONNECT_DEFAULT);
                        break;
                    }
                    case core::control_kind::editor:
                    {
                        widget_ = gtk_text_view_new();
                        GtkTextBuffer* const buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(widget_));
                        if (buf != nullptr)
                        {
                            auto* const cb = new gtk_callback_ctx{context_, handle};
                            signal_object_ = G_OBJECT(buf);
                            signal_id_ = g_signal_connect_data(
                                buf, "changed", G_CALLBACK(on_gtk_text_buffer_changed), cb, destroy_callback_ctx,
                                G_CONNECT_DEFAULT);
                        }
                        break;
                    }
                    case core::control_kind::box_view:
                    case core::control_kind::ellipse:
                    case core::control_kind::rectangle:
                    case core::control_kind::line:
                    case core::control_kind::polygon:
                    case core::control_kind::polyline:
                    case core::control_kind::path_shape:
                    case core::control_kind::indicator_view:
                    {
                        widget_ = gtk_drawing_area_new();
                        auto* const state = new gtk_shape_draw_state();
                        state->kind = kind_;
                        shape_state_ = state;
                        gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(widget_), draw_gtk_shape, state,
                                                       destroy_shape_state);
                        break;
                    }
                    case core::control_kind::slider:
                        widget_ = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0.0, 1.0, 0.01);
                        break;
                    case core::control_kind::stepper:
                        widget_ = gtk_spin_button_new_with_range(0.0, 100.0, 1.0);
                        break;
                    case core::control_kind::switch_control:
                    case core::control_kind::switch_cell:
                        widget_ = gtk_switch_new();
                        break;
                    case core::control_kind::check_box:
                        widget_ = gtk_check_button_new();
                        break;
                    case core::control_kind::radio_button:
                        widget_ = gtk_check_button_new_with_label("");
                        break;
                    case core::control_kind::progress_bar:
                        widget_ = gtk_progress_bar_new();
                        break;
                    case core::control_kind::activity_indicator:
                        widget_ = gtk_spinner_new();
                        break;
                    case core::control_kind::picker:
                        widget_ = gtk_drop_down_new(nullptr, nullptr);
                        break;
                    case core::control_kind::image:
                        widget_ = gtk_picture_new();
                        break;
                    case core::control_kind::scroll_view:
                    case core::control_kind::table_view:
                    case core::control_kind::collection_view:
                    case core::control_kind::carousel_view:
                    {
                        GtkWidget* const sw = gtk_scrolled_window_new();
                        GtkWidget* const fixed = gtk_fixed_new();
                        gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sw), fixed);
                        widget_ = sw;
                        break;
                    }
                    default:
                        widget_ = gtk_fixed_new();
                        break;
                }

                if (widget_ != nullptr)
                {
                    g_object_ref_sink(widget_);
                    gtk_widget_add_css_class(widget_, css_class_.c_str());
                }
            }

            void unmount() noexcept override
            {
                if (css_provider_ != nullptr)
                {
                    if (css_provider_added_ && css_display_ != nullptr)
                    {
                        gtk_style_context_remove_provider_for_display(
                            css_display_, GTK_STYLE_PROVIDER(css_provider_));
                    }
                    g_object_unref(css_provider_);
                    css_provider_ = nullptr;
                    css_display_ = nullptr;
                    css_provider_added_ = false;
                }

                if (widget_ != nullptr)
                {
                    if (signal_id_ != 0UL && signal_object_ != nullptr &&
                        g_signal_handler_is_connected(signal_object_, signal_id_) != FALSE)
                    {
                        g_signal_handler_disconnect(signal_object_, signal_id_);
                    }
                    signal_id_ = 0UL;
                    signal_object_ = nullptr;

                    if (GTK_IS_DRAWING_AREA(widget_))
                    {
                        gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(widget_), nullptr, nullptr, nullptr);
                    }
                    shape_state_ = nullptr;
                    inner_picture_ = nullptr;

                    GtkWidget* const parent = gtk_widget_get_parent(widget_);
                    if (parent != nullptr && GTK_IS_FIXED(parent))
                    {
                        gtk_fixed_remove(GTK_FIXED(parent), widget_);
                    }
                    g_object_unref(widget_);
                    widget_ = nullptr;
                }
                context_ = nullptr;
                handle_ = {};
            }

            void flush_properties(ui::node& owner, const core::prop_dirty_mask& dirty_mask) override
            {
                if (widget_ == nullptr)
                {
                    return;
                }

                if (dirty_mask.test(core::prop_id::is_visible))
                {
                    gtk_widget_set_visible(widget_, owner.is_visible() ? TRUE : FALSE);
                }
                if (dirty_mask.test(core::prop_id::is_enabled))
                {
                    gtk_widget_set_sensitive(widget_, owner.is_effectively_enabled() ? TRUE : FALSE);
                }
                if (dirty_mask.test(core::prop_id::opacity))
                {
                    gtk_widget_set_opacity(widget_, std::clamp(owner.opacity(), 0.0, 1.0));
                }

                if (kind_ == core::control_kind::web_view || kind_ == core::control_kind::hybrid_web_view)
                {
                    if (dirty_mask.test(core::prop_id::source) || dirty_mask.test(core::prop_id::text))
                    {
                        const auto& sp = owner.get<core::image_source_spec>(core::prop_id::source);
                        const std::string& candidate = !sp.source.empty() ? sp.source : owner.text();
                        const char* const display =
                            os::browser::validate_http_url(candidate) ? safe_utf8_cstr(candidate) : "";
                        gtk_label_set_text(GTK_LABEL(widget_), display);
                    }
                }
                else if (kind_ == core::control_kind::date_picker)
                {
                    if (dirty_mask.test(core::prop_id::date_text) || dirty_mask.test(core::prop_id::text))
                    {
                        const auto& dt = owner.get<std::string>(core::prop_id::date_text);
                        const std::string& shown = !dt.empty() ? dt : owner.text();
                        gtk_label_set_text(GTK_LABEL(widget_), safe_utf8_cstr(shown));
                    }
                }
                else if (kind_ == core::control_kind::time_picker)
                {
                    if (dirty_mask.test(core::prop_id::time_text) || dirty_mask.test(core::prop_id::text))
                    {
                        const auto& tm = owner.get<std::string>(core::prop_id::time_text);
                        const std::string& shown = !tm.empty() ? tm : owner.text();
                        gtk_label_set_text(GTK_LABEL(widget_), safe_utf8_cstr(shown));
                    }
                }
                else if (GTK_IS_LABEL(widget_))
                {
                    if (dirty_mask.test(core::prop_id::text) || dirty_mask.test(core::prop_id::formatted_text) ||
                        dirty_mask.test(core::prop_id::text_decorations_prop) ||
                        dirty_mask.test(core::prop_id::character_spacing))
                    {
                        bool is_markup = false;
                        const std::string rendered = build_pango_markup(owner, is_markup);
                        if (is_markup)
                        {
                            gtk_label_set_markup(GTK_LABEL(widget_), rendered.c_str());
                        }
                        else
                        {
                            gtk_label_set_text(GTK_LABEL(widget_), safe_utf8_cstr(rendered));
                        }
                    }
                    if (dirty_mask.test(core::prop_id::horizontal_text_alignment))
                    {
                        const auto align = owner.get<core::text_alignment>(core::prop_id::horizontal_text_alignment);
                        const float xalign = align == core::text_alignment::center ? 0.5F
                                             : align == core::text_alignment::end  ? 1.0F
                                                                                   : 0.0F;
                        gtk_label_set_xalign(GTK_LABEL(widget_), xalign);
                        gtk_label_set_justify(GTK_LABEL(widget_),
                                              align == core::text_alignment::center    ? GTK_JUSTIFY_CENTER
                                              : align == core::text_alignment::end     ? GTK_JUSTIFY_RIGHT
                                              : align == core::text_alignment::justify ? GTK_JUSTIFY_FILL
                                                                                       : GTK_JUSTIFY_LEFT);
                    }
                    if (dirty_mask.test(core::prop_id::vertical_text_alignment))
                    {
                        const auto align = owner.get<core::text_alignment>(core::prop_id::vertical_text_alignment);
                        const float yalign = align == core::text_alignment::start ? 0.0F
                                             : align == core::text_alignment::end ? 1.0F
                                                                                  : 0.5F;
                        gtk_label_set_yalign(GTK_LABEL(widget_), yalign);
                    }
                    if (dirty_mask.test(core::prop_id::line_break_mode_prop))
                    {
                        const auto lbm = owner.get<core::line_break_mode>(core::prop_id::line_break_mode_prop);
                        gtk_label_set_wrap(GTK_LABEL(widget_),
                                           (lbm == core::line_break_mode::word_wrap ||
                                            lbm == core::line_break_mode::character_wrap)
                                               ? TRUE
                                               : FALSE);
                        gtk_label_set_wrap_mode(GTK_LABEL(widget_),
                                                lbm == core::line_break_mode::character_wrap ? PANGO_WRAP_CHAR
                                                                                             : PANGO_WRAP_WORD);
                        gtk_label_set_ellipsize(GTK_LABEL(widget_),
                                                lbm == core::line_break_mode::head_truncation     ? PANGO_ELLIPSIZE_START
                                                : lbm == core::line_break_mode::tail_truncation   ? PANGO_ELLIPSIZE_END
                                                : lbm == core::line_break_mode::middle_truncation ? PANGO_ELLIPSIZE_MIDDLE
                                                                                                  : PANGO_ELLIPSIZE_NONE);
                    }
                    if (dirty_mask.test(core::prop_id::max_lines))
                    {
                        gtk_label_set_lines(GTK_LABEL(widget_), owner.get<std::int32_t>(core::prop_id::max_lines));
                    }
                }
                else if (kind_ == core::control_kind::radio_button && GTK_IS_CHECK_BUTTON(widget_))
                {
                    if (dirty_mask.test(core::prop_id::content_text) || dirty_mask.test(core::prop_id::text))
                    {
                        const auto& ct = owner.get<std::string>(core::prop_id::content_text);
                        const std::string& shown = !ct.empty() ? ct : owner.text();
                        gtk_check_button_set_label(GTK_CHECK_BUTTON(widget_), safe_utf8_cstr(shown));
                    }
                }
                else if (GTK_IS_BUTTON(widget_) && kind_ != core::control_kind::image_button)
                {
                    if (dirty_mask.test(core::prop_id::text))
                    {
                        gtk_button_set_label(GTK_BUTTON(widget_), safe_utf8_cstr(owner.text()));
                    }
                }
                else if (GTK_IS_EDITABLE(widget_))
                {
                    if (dirty_mask.test(core::prop_id::text))
                    {
                        const char* const safe_cstr = safe_utf8_cstr(owner.text());
                        const char* const cur = gtk_editable_get_text(GTK_EDITABLE(widget_));
                        if (cur == nullptr || std::string_view{cur} != safe_cstr)
                        {
                            if (signal_id_ != 0UL && signal_object_ != nullptr)
                            {
                                g_signal_handler_block(signal_object_, signal_id_);
                            }
                            gtk_editable_set_text(GTK_EDITABLE(widget_), safe_cstr);
                            if (signal_id_ != 0UL && signal_object_ != nullptr)
                            {
                                g_signal_handler_unblock(signal_object_, signal_id_);
                            }
                        }
                    }
                    if (dirty_mask.test(core::prop_id::is_read_only))
                    {
                        gtk_editable_set_editable(GTK_EDITABLE(widget_),
                                                  owner.get<bool>(core::prop_id::is_read_only) ? FALSE : TRUE);
                    }
                }
                else if (GTK_IS_TEXT_VIEW(widget_))
                {
                    if (dirty_mask.test(core::prop_id::text))
                    {
                        GtkTextBuffer* const buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(widget_));
                        if (buf != nullptr)
                        {
                            if (signal_id_ != 0UL && signal_object_ != nullptr)
                            {
                                g_signal_handler_block(signal_object_, signal_id_);
                            }
                            gtk_text_buffer_set_text(buf, safe_utf8_cstr(owner.text()), -1);
                            if (signal_id_ != 0UL && signal_object_ != nullptr)
                            {
                                g_signal_handler_unblock(signal_object_, signal_id_);
                            }
                        }
                    }
                    if (dirty_mask.test(core::prop_id::is_read_only))
                    {
                        gtk_text_view_set_editable(GTK_TEXT_VIEW(widget_),
                                                   owner.get<bool>(core::prop_id::is_read_only) ? FALSE : TRUE);
                    }
                }

                if (dirty_mask.test(core::prop_id::placeholder))
                {
                    const auto& ph = owner.get<std::string>(core::prop_id::placeholder);
                    if (GTK_IS_ENTRY(widget_))
                    {
                        gtk_entry_set_placeholder_text(GTK_ENTRY(widget_), safe_utf8_cstr(ph));
                    }
                    else if (GTK_IS_SEARCH_ENTRY(widget_))
                    {
                        gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(widget_), safe_utf8_cstr(ph));
                    }
                }
                if (dirty_mask.test(core::prop_id::is_password) && GTK_IS_ENTRY(widget_))
                {
                    gtk_entry_set_visibility(GTK_ENTRY(widget_),
                                             owner.get<bool>(core::prop_id::is_password) ? FALSE : TRUE);
                }

                if (GTK_IS_SPIN_BUTTON(widget_))
                {
                    if (dirty_mask.test(core::prop_id::minimum) || dirty_mask.test(core::prop_id::maximum))
                    {
                        const double mn = owner.get<double>(core::prop_id::minimum);
                        const double mx = std::max(mn + 0.01, owner.get<double>(core::prop_id::maximum));
                        gtk_spin_button_set_range(GTK_SPIN_BUTTON(widget_), mn, mx);
                    }
                    if (dirty_mask.test(core::prop_id::increment))
                    {
                        const double inc = std::max(0.01, owner.get<double>(core::prop_id::increment));
                        gtk_spin_button_set_increments(GTK_SPIN_BUTTON(widget_), inc, inc * 5.0);
                    }
                    if (dirty_mask.test(core::prop_id::value))
                    {
                        gtk_spin_button_set_value(GTK_SPIN_BUTTON(widget_), owner.get<double>(core::prop_id::value));
                    }
                }
                else if (GTK_IS_RANGE(widget_))
                {
                    if (dirty_mask.test(core::prop_id::minimum) || dirty_mask.test(core::prop_id::maximum))
                    {
                        const double mn = owner.get<double>(core::prop_id::minimum);
                        const double mx = std::max(mn + 0.001, owner.get<double>(core::prop_id::maximum));
                        gtk_range_set_range(GTK_RANGE(widget_), mn, mx);
                    }
                    if (dirty_mask.test(core::prop_id::value))
                    {
                        gtk_range_set_value(GTK_RANGE(widget_), owner.get<double>(core::prop_id::value));
                    }
                }

                if ((dirty_mask.test(core::prop_id::is_toggled) || dirty_mask.test(core::prop_id::is_on)) &&
                    GTK_IS_SWITCH(widget_))
                {
                    const bool active = owner.is_prop_set(core::prop_id::is_on)
                                            ? owner.get<bool>(core::prop_id::is_on)
                                            : owner.get<bool>(core::prop_id::is_toggled);
                    gtk_switch_set_active(GTK_SWITCH(widget_), active ? TRUE : FALSE);
                }
                if (dirty_mask.test(core::prop_id::is_checked) && GTK_IS_CHECK_BUTTON(widget_))
                {
                    gtk_check_button_set_active(GTK_CHECK_BUTTON(widget_),
                                                owner.get<bool>(core::prop_id::is_checked) ? TRUE : FALSE);
                }
                if (dirty_mask.test(core::prop_id::progress) && GTK_IS_PROGRESS_BAR(widget_))
                {
                    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(widget_),
                                                  std::clamp(owner.get<double>(core::prop_id::progress), 0.0, 1.0));
                }
                if (dirty_mask.test(core::prop_id::is_running) && GTK_IS_SPINNER(widget_))
                {
                    gtk_spinner_set_spinning(GTK_SPINNER(widget_),
                                             owner.get<bool>(core::prop_id::is_running) ? TRUE : FALSE);
                }

                if (GTK_IS_DROP_DOWN(widget_))
                {
                    if (dirty_mask.test(core::prop_id::items) || dirty_mask.test(core::prop_id::items_source))
                    {
                        const auto& list = !owner.get<core::string_list>(core::prop_id::items).empty()
                                               ? owner.get<core::string_list>(core::prop_id::items)
                                               : owner.get<core::string_list>(core::prop_id::items_source);
                        std::vector<const char*> c_items;
                        c_items.reserve(list.size() + 1U);
                        for (const auto& it : list)
                        {
                            c_items.push_back(safe_utf8_cstr(it));
                        }
                        c_items.push_back(nullptr);
                        GtkStringList* const model = gtk_string_list_new(c_items.data());
                        gtk_drop_down_set_model(GTK_DROP_DOWN(widget_), G_LIST_MODEL(model));
                        g_object_unref(model);
                    }
                    if (dirty_mask.test(core::prop_id::selected_index))
                    {
                        const auto idx = owner.get<std::int32_t>(core::prop_id::selected_index);
                        gtk_drop_down_set_selected(
                            GTK_DROP_DOWN(widget_),
                            idx >= 0 ? static_cast<guint>(idx) : GTK_INVALID_LIST_POSITION);
                    }
                }

                GtkWidget* const pic_widget = GTK_IS_PICTURE(widget_) ? widget_ : inner_picture_;
                if (pic_widget != nullptr && GTK_IS_PICTURE(pic_widget))
                {
                    if (dirty_mask.test(core::prop_id::source) || dirty_mask.test(core::prop_id::image_source_prop))
                    {
                        const auto& src_a = owner.get<core::image_source_spec>(core::prop_id::source);
                        const auto& src_b = owner.get<core::image_source_spec>(core::prop_id::image_source_prop);
                        const std::string& raw = !src_a.source.empty() ? src_a.source : src_b.source;
                        if (const auto resolved = resolve_asset_image_path(context_, raw))
                        {
                            const std::string resolved_str = resolved->string();
                            gtk_picture_set_filename(GTK_PICTURE(pic_widget), resolved_str.c_str());
                        }
                    }
                    if (dirty_mask.test(core::prop_id::aspect))
                    {
                        const auto asp = owner.get<core::image_aspect>(core::prop_id::aspect);
                        const GtkContentFit fit = asp == core::image_aspect::aspect_fill ? GTK_CONTENT_FIT_COVER
                                                  : asp == core::image_aspect::fill      ? GTK_CONTENT_FIT_FILL
                                                  : asp == core::image_aspect::center    ? GTK_CONTENT_FIT_SCALE_DOWN
                                                                                         : GTK_CONTENT_FIT_CONTAIN;
                        gtk_picture_set_content_fit(GTK_PICTURE(pic_widget), fit);
                    }
                }

                if (shape_state_ != nullptr && GTK_IS_DRAWING_AREA(widget_))
                {
                    capture_shape_state_from_node(owner, *shape_state_);
                    gtk_widget_queue_draw(widget_);
                }
                else if (dirty_mask.test(core::prop_id::background_color) ||
                         dirty_mask.test(core::prop_id::background) ||
                         dirty_mask.test(core::prop_id::text_color) ||
                         dirty_mask.test(core::prop_id::font_size) ||
                         dirty_mask.test(core::prop_id::font_attributes) ||
                         dirty_mask.test(core::prop_id::font_family) ||
                         dirty_mask.test(core::prop_id::border_color) ||
                         dirty_mask.test(core::prop_id::stroke) ||
                         dirty_mask.test(core::prop_id::border_width) ||
                         dirty_mask.test(core::prop_id::stroke_thickness) ||
                         dirty_mask.test(core::prop_id::corner_radius) ||
                         dirty_mask.test(core::prop_id::shadow) ||
                         dirty_mask.test(core::prop_id::has_shadow))
                {
                    apply_css_style(owner);
                }
            }

            [[nodiscard]] gfx::size measure(double width_constraint, double height_constraint) override
            {
                if (widget_ == nullptr)
                {
                    return {};
                }
                int min_w = 0;
                int nat_w = 0;
                int min_h = 0;
                int nat_h = 0;
                const int h_for = std::isfinite(height_constraint) ? static_cast<int>(height_constraint) : -1;
                gtk_widget_measure(widget_, GTK_ORIENTATION_HORIZONTAL, h_for, &min_w, &nat_w, nullptr, nullptr);
                const int w_for = std::isfinite(width_constraint) ? static_cast<int>(width_constraint) : nat_w;
                gtk_widget_measure(widget_, GTK_ORIENTATION_VERTICAL, w_for, &min_h, &nat_h, nullptr, nullptr);

                double w = static_cast<double>(std::max(min_w, nat_w));
                double h = static_cast<double>(std::max(min_h, nat_h));
                if (kind_ == core::control_kind::button || kind_ == core::control_kind::image_button)
                {
                    w = std::max(w, 44.0);
                    h = std::max(h, 36.0);
                }
                else if (kind_ == core::control_kind::entry || kind_ == core::control_kind::search_bar)
                {
                    w = std::max(w, 120.0);
                    h = std::max(h, 34.0);
                }
                return {w, h};
            }

            void arrange(gfx::rect bounds) override
            {
                if (widget_ == nullptr)
                {
                    return;
                }
                gtk_widget_set_size_request(widget_, std::max(0, static_cast<int>(std::round(bounds.width))),
                                            std::max(0, static_cast<int>(std::round(bounds.height))));
                GtkWidget* const parent = gtk_widget_get_parent(widget_);
                if (parent != nullptr && GTK_IS_FIXED(parent))
                {
                    gtk_fixed_move(GTK_FIXED(parent), widget_, bounds.x, bounds.y);
                }
            }

            [[nodiscard]] GtkWidget* resolve_fixed_host() const noexcept
            {
                if (widget_ == nullptr)
                {
                    return nullptr;
                }
                GtkWidget* host = widget_;
                if (GTK_IS_SCROLLED_WINDOW(host))
                {
                    host = gtk_scrolled_window_get_child(GTK_SCROLLED_WINDOW(host));
                    if (host != nullptr && GTK_IS_VIEWPORT(host))
                    {
                        host = gtk_viewport_get_child(GTK_VIEWPORT(host));
                    }
                }
                return (host != nullptr && GTK_IS_FIXED(host)) ? host : nullptr;
            }

            void insert_child_peer(std::size_t index, native_peer& child) override
            {
                (void)index;
                auto& gchild = static_cast<gtk4_peer&>(child);
                GtkWidget* const host = resolve_fixed_host();
                if (host != nullptr && gchild.widget_ != nullptr)
                {
                    if (gtk_widget_get_parent(gchild.widget_) == nullptr)
                    {
                        gtk_fixed_put(GTK_FIXED(host), gchild.widget_, 0.0, 0.0);
                    }
                }
            }

            void remove_child_peer(native_peer& child) override
            {
                auto& gchild = static_cast<gtk4_peer&>(child);
                GtkWidget* const host = resolve_fixed_host();
                if (host != nullptr && gchild.widget_ != nullptr &&
                    gtk_widget_get_parent(gchild.widget_) == host)
                {
                    gtk_fixed_remove(GTK_FIXED(host), gchild.widget_);
                }
            }

            void set_window_content_peer(native_peer* content) override
            {
                if (widget_ == nullptr || !GTK_IS_FIXED(widget_))
                {
                    return;
                }
                while (GtkWidget* const child = gtk_widget_get_first_child(widget_))
                {
                    gtk_fixed_remove(GTK_FIXED(widget_), child);
                }
                if (content != nullptr)
                {
                    auto* const gchild = static_cast<gtk4_peer*>(content);
                    if (gchild->widget_ != nullptr)
                    {
                        gtk_fixed_put(GTK_FIXED(widget_), gchild->widget_, 0.0, 0.0);
                    }
                }
            }

            [[nodiscard]] void* native_widget_handle() const noexcept override
            {
                return widget_;
            }

        private:
            void apply_css_style(const ui::node& owner)
            {
                std::ostringstream css;
                bool has_rules = false;
                css << '.' << css_class_ << " {";

                if (owner.is_prop_set(core::prop_id::background))
                {
                    const auto& bg = owner.get<gfx::paint>(core::prop_id::background);
                    if (const auto solid = gfx::try_solid_color(bg))
                    {
                        if (solid->a > 0.0F)
                        {
                            css << " background-color: " << format_css_rgba(*solid) << ';';
                            has_rules = true;
                        }
                    }
                    else if (const auto* lin = std::get_if<gfx::linear_gradient_paint>(&bg))
                    {
                        if (lin->stops.size() >= 2U)
                        {
                            const double dx = lin->end.x - lin->start.x;
                            const double dy = lin->end.y - lin->start.y;
                            const double deg = std::atan2(dx, -dy) * (180.0 / 3.14159265358979323846);
                            css << " background-image: linear-gradient(" << std::fixed << std::setprecision(1) << deg
                                << "deg";
                            for (const auto& st : lin->stops)
                            {
                                css << ", " << format_css_rgba(st.value) << ' ' << (st.offset * 100.0F) << '%';
                            }
                            css << ");";
                            has_rules = true;
                        }
                    }
                    else if (const auto* rad = std::get_if<gfx::radial_gradient_paint>(&bg))
                    {
                        if (rad->stops.size() >= 2U)
                        {
                            css << " background-image: radial-gradient(circle";
                            for (const auto& st : rad->stops)
                            {
                                css << ", " << format_css_rgba(st.value) << ' ' << (st.offset * 100.0F) << '%';
                            }
                            css << ");";
                            has_rules = true;
                        }
                    }
                }
                else if (owner.is_prop_set(core::prop_id::background_color))
                {
                    const auto bgc = owner.get<gfx::color>(core::prop_id::background_color);
                    if (bgc.a > 0.0F)
                    {
                        css << " background-color: " << format_css_rgba(bgc) << ';';
                        has_rules = true;
                    }
                }

                if (owner.is_prop_set(core::prop_id::text_color))
                {
                    const auto tc = owner.get<gfx::color>(core::prop_id::text_color);
                    if (tc.a > 0.0F)
                    {
                        css << " color: " << format_css_rgba(tc) << ';';
                        has_rules = true;
                    }
                }

                if (owner.is_prop_set(core::prop_id::font_size))
                {
                    const double fs = owner.get<double>(core::prop_id::font_size);
                    if (std::isfinite(fs) && fs > 0.0)
                    {
                        css << " font-size: " << std::fixed << std::setprecision(1) << fs << "px;";
                        has_rules = true;
                    }
                }
                if (owner.is_prop_set(core::prop_id::font_attributes))
                {
                    const auto bits = static_cast<std::uint8_t>(
                        owner.get<core::font_attributes>(core::prop_id::font_attributes));
                    if ((bits & static_cast<std::uint8_t>(core::font_attributes::bold)) != 0U)
                    {
                        css << " font-weight: bold;";
                        has_rules = true;
                    }
                    if ((bits & static_cast<std::uint8_t>(core::font_attributes::italic)) != 0U)
                    {
                        css << " font-style: italic;";
                        has_rules = true;
                    }
                }
                if (owner.is_prop_set(core::prop_id::font_family))
                {
                    const std::string fam = sanitize_css_font_family(owner.get<std::string>(core::prop_id::font_family));
                    if (!fam.empty())
                    {
                        css << " font-family: \"" << fam << "\";";
                        has_rules = true;
                    }
                }

                const bool has_stroke_paint = owner.is_prop_set(core::prop_id::stroke) &&
                                              gfx::try_solid_color(owner.get<gfx::paint>(core::prop_id::stroke)).has_value();
                if (owner.is_prop_set(core::prop_id::border_color) || has_stroke_paint)
                {
                    const gfx::color bc = has_stroke_paint
                                              ? *gfx::try_solid_color(owner.get<gfx::paint>(core::prop_id::stroke))
                                              : owner.get<gfx::color>(core::prop_id::border_color);
                    const double bw = owner.is_prop_set(core::prop_id::stroke_thickness)
                                          ? owner.get<double>(core::prop_id::stroke_thickness)
                                      : owner.is_prop_set(core::prop_id::border_width)
                                          ? owner.get<double>(core::prop_id::border_width)
                                          : 1.0;
                    if (bc.a > 0.0F && std::isfinite(bw) && bw > 0.0)
                    {
                        css << " border-style: solid; border-color: " << format_css_rgba(bc)
                            << "; border-width: " << std::fixed << std::setprecision(1) << bw << "px;";
                        has_rules = true;
                    }
                }

                if (owner.is_prop_set(core::prop_id::corner_radius))
                {
                    const auto cr = owner.get<gfx::corner_radius>(core::prop_id::corner_radius);
                    css << " border-radius: " << cr.top_left << "px " << cr.top_right << "px " << cr.bottom_right
                        << "px " << cr.bottom_left << "px;";
                    has_rules = true;
                }

                if (owner.is_prop_set(core::prop_id::shadow))
                {
                    const auto& sh = owner.get<core::shadow_spec>(core::prop_id::shadow);
                    if (sh.enabled)
                    {
                        gfx::color sc = gfx::try_solid_color(sh.brush).value_or(gfx::colors::black);
                        sc.a = static_cast<float>(std::clamp(sh.opacity, 0.0, 1.0));
                        css << " box-shadow: " << sh.offset.x << "px " << sh.offset.y << "px "
                            << std::max(0.0, sh.radius) << "px " << format_css_rgba(sc) << ';';
                        has_rules = true;
                    }
                }
                else if (kind_ == core::control_kind::frame && owner.get<bool>(core::prop_id::has_shadow))
                {
                    css << " box-shadow: 0px 2px 6px rgba(0,0,0,0.20);";
                    has_rules = true;
                }

                css << " }";
                if (!has_rules && css_provider_ == nullptr)
                {
                    return;
                }
                if (css_provider_ == nullptr)
                {
                    css_provider_ = gtk_css_provider_new();
                }
                if (!css_provider_added_)
                {
                    GdkDisplay* const disp = gdk_display_get_default();
                    if (disp != nullptr)
                    {
                        gtk_style_context_add_provider_for_display(
                            disp, GTK_STYLE_PROVIDER(css_provider_), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
                        css_display_ = disp;
                        css_provider_added_ = true;
                    }
                }
                const std::string css_str = has_rules ? css.str() : std::string{};
                gtk_css_provider_load_from_string(css_provider_, css_str.c_str());
            }

            core::control_kind kind_;
            core::node_handle handle_{};
            ui::ui_context* context_{nullptr};
            GtkWidget* widget_{nullptr};
            GtkWidget* inner_picture_{nullptr};
            GObject* signal_object_{nullptr};
            gulong signal_id_{0UL};
            GtkCssProvider* css_provider_{nullptr};
            GdkDisplay* css_display_{nullptr};
            bool css_provider_added_{false};
            gtk_shape_draw_state* shape_state_{nullptr};
            std::string css_class_;
        };

        class gtk4_peer_factory final : public ui::native_peer_factory
        {
        public:
            [[nodiscard]] std::unique_ptr<ui::native_peer> create_peer(core::control_kind kind) override
            {
                return std::make_unique<gtk4_peer>(kind);
            }
        };

        void draw_pango_text_in_rect(cairo_t* cr, const ui::node& n, const std::string& text, gfx::rect rect,
                                     gfx::color fallback_color, core::text_alignment h_align,
                                     core::text_alignment v_align, double ui_scale)
        {
            PangoLayout* const layout = pango_cairo_create_layout(cr);
            PangoFontDescription* const desc = pango_font_description_new();
            const double raw_fs = n.is_prop_set(core::prop_id::font_size) ? n.get<double>(core::prop_id::font_size) : 14.0;
            const double fs = (std::isfinite(raw_fs) && raw_fs > 0.0 ? raw_fs : 14.0) * ui_scale;
            const std::string fam =
                n.is_prop_set(core::prop_id::font_family)
                    ? sanitize_css_font_family(n.get<std::string>(core::prop_id::font_family))
                    : std::string{};
            pango_font_description_set_family(desc, fam.empty() ? "Sans" : fam.c_str());
            pango_font_description_set_absolute_size(desc, fs * PANGO_SCALE);
            if (n.is_prop_set(core::prop_id::font_attributes))
            {
                const auto bits =
                    static_cast<std::uint8_t>(n.get<core::font_attributes>(core::prop_id::font_attributes));
                if ((bits & static_cast<std::uint8_t>(core::font_attributes::bold)) != 0U)
                {
                    pango_font_description_set_weight(desc, PANGO_WEIGHT_BOLD);
                }
                if ((bits & static_cast<std::uint8_t>(core::font_attributes::italic)) != 0U)
                {
                    pango_font_description_set_style(desc, PANGO_STYLE_ITALIC);
                }
            }
            pango_layout_set_font_description(layout, desc);
            pango_font_description_free(desc);

            pango_layout_set_width(layout, static_cast<int>(std::max(1.0, rect.width) * PANGO_SCALE));
            pango_layout_set_alignment(layout, h_align == core::text_alignment::center ? PANGO_ALIGN_CENTER
                                               : h_align == core::text_alignment::end  ? PANGO_ALIGN_RIGHT
                                                                                       : PANGO_ALIGN_LEFT);
            if (h_align == core::text_alignment::justify)
            {
                pango_layout_set_justify(layout, TRUE);
            }
            const auto lbm = n.get<core::line_break_mode>(core::prop_id::line_break_mode_prop);
            pango_layout_set_wrap(layout, lbm == core::line_break_mode::character_wrap ? PANGO_WRAP_CHAR
                                                                                       : PANGO_WRAP_WORD_CHAR);
            pango_layout_set_ellipsize(layout,
                                       lbm == core::line_break_mode::head_truncation     ? PANGO_ELLIPSIZE_START
                                       : lbm == core::line_break_mode::tail_truncation   ? PANGO_ELLIPSIZE_END
                                       : lbm == core::line_break_mode::middle_truncation ? PANGO_ELLIPSIZE_MIDDLE
                                                                                         : PANGO_ELLIPSIZE_NONE);

            bool is_markup = false;
            const std::string rendered =
                (n.kind() == core::control_kind::label || n.kind() == core::control_kind::text_cell)
                    ? build_pango_markup(n, is_markup)
                    : text;
            if (is_markup)
            {
                pango_layout_set_markup(layout, rendered.c_str(), -1);
            }
            else
            {
                pango_layout_set_text(layout, safe_utf8_cstr(rendered), -1);
            }

            int pw = 0;
            int ph = 0;
            pango_layout_get_pixel_size(layout, &pw, &ph);
            double dy = rect.y;
            if (v_align == core::text_alignment::center)
            {
                dy = rect.y + std::max(0.0, (rect.height - static_cast<double>(ph)) * 0.5);
            }
            else if (v_align == core::text_alignment::end)
            {
                dy = rect.y + std::max(0.0, rect.height - static_cast<double>(ph));
            }

            const gfx::color tc =
                (n.is_prop_set(core::prop_id::text_color) && n.get<gfx::color>(core::prop_id::text_color).a > 0.0F)
                    ? n.get<gfx::color>(core::prop_id::text_color)
                    : fallback_color;
            cairo_set_source_rgba(cr, tc.r, tc.g, tc.b, tc.a);
            cairo_move_to(cr, rect.x, dy);
            pango_cairo_show_layout(cr, layout);
            g_object_unref(layout);
        }

        void render_node_cairo(cairo_t* cr, const ui::node& n, double offset_x, double offset_y, double ui_scale,
                               bool dark_theme)
        {
            if (!n.is_visible() || n.opacity() <= 0.0)
            {
                return;
            }
            const gfx::rect f = n.frame();
            const double x = offset_x + f.x;
            const double y = offset_y + f.y;
            const double w = f.width;
            const double h = f.height;
            if (w <= 0.0 || h <= 0.0)
            {
                return;
            }

            const gfx::color fg_default =
                dark_theme ? gfx::colors::white : gfx::color::from_rgba_u8(28, 27, 31, 255);

            cairo_save(cr);
            const double rot = n.get<double>(core::prop_id::rotation);
            const double sc = n.get<double>(core::prop_id::scale);
            if ((std::isfinite(rot) && std::abs(rot) > 0.001) || (std::isfinite(sc) && std::abs(sc - 1.0) > 0.001))
            {
                cairo_translate(cr, x + w * 0.5, y + h * 0.5);
                if (std::isfinite(rot) && std::abs(rot) > 0.001)
                {
                    cairo_rotate(cr, rot * (3.14159265358979323846 / 180.0));
                }
                if (std::isfinite(sc) && sc > 0.0)
                {
                    cairo_scale(cr, sc, sc);
                }
                cairo_translate(cr, -(x + w * 0.5), -(y + h * 0.5));
            }

            const bool is_shape = n.kind() == core::control_kind::box_view ||
                                  n.kind() == core::control_kind::ellipse ||
                                  n.kind() == core::control_kind::rectangle ||
                                  n.kind() == core::control_kind::line ||
                                  n.kind() == core::control_kind::polygon ||
                                  n.kind() == core::control_kind::polyline ||
                                  n.kind() == core::control_kind::path_shape ||
                                  n.kind() == core::control_kind::indicator_view;

            const gfx::corner_radius cr_rad = n.get<gfx::corner_radius>(core::prop_id::corner_radius);
            if (!is_shape)
            {
                // Paint container/widget background + optional border.
                cairo_save(cr);
                cairo_translate(cr, x, y);
                append_rounded_rect_path(cr, 0.0, 0.0, w, h, cr_rad);
                bool filled = apply_cairo_paint(cr, n.get<gfx::paint>(core::prop_id::background), w, h);
                if (!filled && n.is_prop_set(core::prop_id::background_color))
                {
                    const auto bgc = n.get<gfx::color>(core::prop_id::background_color);
                    if (bgc.a > 0.0F)
                    {
                        cairo_set_source_rgba(cr, bgc.r, bgc.g, bgc.b, bgc.a);
                        filled = true;
                    }
                }
                if (!filled && n.kind() == core::control_kind::button)
                {
                    cairo_set_source_rgba(cr, 0.31, 0.27, 0.90, 1.0);
                    filled = true;
                }
                if (filled)
                {
                    cairo_fill(cr);
                }
                else
                {
                    cairo_new_path(cr);
                }

                const bool stroke_set = n.is_prop_set(core::prop_id::stroke);
                const double bw = n.is_prop_set(core::prop_id::stroke_thickness)
                                      ? n.get<double>(core::prop_id::stroke_thickness)
                                      : n.get<double>(core::prop_id::border_width);
                if (bw > 0.0)
                {
                    bool has_b = false;
                    if (stroke_set)
                    {
                        has_b = apply_cairo_paint(cr, n.get<gfx::paint>(core::prop_id::stroke), w, h);
                    }
                    else if (n.is_prop_set(core::prop_id::border_color))
                    {
                        const auto bc = n.get<gfx::color>(core::prop_id::border_color);
                        if (bc.a > 0.0F)
                        {
                            cairo_set_source_rgba(cr, bc.r, bc.g, bc.b, bc.a);
                            has_b = true;
                        }
                    }
                    if (has_b)
                    {
                        append_rounded_rect_path(cr, bw * 0.5, bw * 0.5, std::max(0.0, w - bw),
                                                 std::max(0.0, h - bw), cr_rad);
                        cairo_set_line_width(cr, bw);
                        cairo_stroke(cr);
                    }
                }
                cairo_restore(cr);
            }

            if (n.kind() == core::control_kind::label || n.kind() == core::control_kind::text_cell)
            {
                draw_pango_text_in_rect(
                    cr, n, n.text(), {x, y, w, h}, fg_default,
                    n.get<core::text_alignment>(core::prop_id::horizontal_text_alignment),
                    n.get<core::text_alignment>(core::prop_id::vertical_text_alignment), ui_scale);
            }
            else if (n.kind() == core::control_kind::button)
            {
                const gfx::color btn_fg = n.is_prop_set(core::prop_id::background_color) ||
                                                  n.is_prop_set(core::prop_id::background)
                                              ? fg_default
                                              : gfx::colors::white;
                draw_pango_text_in_rect(cr, n, n.text(), {x + 8.0, y, std::max(1.0, w - 16.0), h}, btn_fg,
                                        core::text_alignment::center, core::text_alignment::center, ui_scale);
            }
            else if (n.kind() == core::control_kind::entry || n.kind() == core::control_kind::entry_cell ||
                     n.kind() == core::control_kind::search_bar || n.kind() == core::control_kind::editor)
            {
                append_rounded_rect_path(cr, x + 0.5, y + 0.5, std::max(0.0, w - 1.0), std::max(0.0, h - 1.0),
                                         gfx::corner_radius{4.0});
                cairo_set_source_rgba(cr, 0.65, 0.65, 0.68, 0.6);
                cairo_set_line_width(cr, 1.0);
                cairo_stroke(cr);
                const std::string& ph = n.get<std::string>(core::prop_id::placeholder);
                const bool show_ph = n.text().empty() && !ph.empty();
                const std::string shown = show_ph ? ph
                                          : n.get<bool>(core::prop_id::is_password)
                                              ? std::string(n.text().size(), '*')
                                              : n.text();
                draw_pango_text_in_rect(cr, n, shown, {x + 8.0, y + 4.0, std::max(1.0, w - 16.0), std::max(1.0, h - 8.0)},
                                        show_ph ? gfx::colors::gray : fg_default, core::text_alignment::start,
                                        n.kind() == core::control_kind::editor ? core::text_alignment::start
                                                                               : core::text_alignment::center,
                                        ui_scale);
            }
            else if (n.kind() == core::control_kind::check_box || n.kind() == core::control_kind::radio_button)
            {
                const bool checked = n.get<bool>(core::prop_id::is_checked);
                const double box = std::min(20.0, std::min(w, h) * 0.7);
                const double bx = x + 4.0;
                const double by = y + (h - box) * 0.5;
                if (n.kind() == core::control_kind::check_box)
                {
                    append_rounded_rect_path(cr, bx, by, box, box, gfx::corner_radius{3.0});
                }
                else
                {
                    cairo_new_sub_path(cr);
                    cairo_arc(cr, bx + box * 0.5, by + box * 0.5, box * 0.5, 0.0, 2.0 * 3.14159265358979323846);
                }
                if (checked)
                {
                    cairo_set_source_rgba(cr, 0.31, 0.27, 0.90, 1.0);
                    cairo_fill(cr);
                }
                else
                {
                    cairo_set_source_rgba(cr, 0.45, 0.45, 0.50, 1.0);
                    cairo_set_line_width(cr, 1.5);
                    cairo_stroke(cr);
                }
                if (n.kind() == core::control_kind::radio_button)
                {
                    const auto& ct = n.get<std::string>(core::prop_id::content_text);
                    const std::string& lbl = !ct.empty() ? ct : n.text();
                    draw_pango_text_in_rect(cr, n, lbl, {bx + box + 8.0, y, std::max(1.0, w - box - 12.0), h},
                                            fg_default, core::text_alignment::start, core::text_alignment::center,
                                            ui_scale);
                }
            }
            else if (n.kind() == core::control_kind::slider)
            {
                const double mn = n.get<double>(core::prop_id::minimum);
                const double mx = std::max(mn + 0.001, n.get<double>(core::prop_id::maximum));
                const double frac = std::clamp((n.get<double>(core::prop_id::value) - mn) / (mx - mn), 0.0, 1.0);
                const double cy = y + h * 0.5;
                append_rounded_rect_path(cr, x + 8.0, cy - 2.0, std::max(1.0, w - 16.0), 4.0, gfx::corner_radius{2.0});
                cairo_set_source_rgba(cr, 0.78, 0.78, 0.82, 1.0);
                cairo_fill(cr);
                const double active_w = std::max(0.0, (w - 16.0) * frac);
                append_rounded_rect_path(cr, x + 8.0, cy - 2.0, active_w, 4.0, gfx::corner_radius{2.0});
                cairo_set_source_rgba(cr, 0.31, 0.27, 0.90, 1.0);
                cairo_fill(cr);
                cairo_new_sub_path(cr);
                cairo_arc(cr, x + 8.0 + active_w, cy, 8.0, 0.0, 2.0 * 3.14159265358979323846);
                cairo_fill(cr);
            }
            else if (n.kind() == core::control_kind::switch_control || n.kind() == core::control_kind::switch_cell)
            {
                const bool active = n.is_prop_set(core::prop_id::is_on) ? n.get<bool>(core::prop_id::is_on)
                                                                        : n.get<bool>(core::prop_id::is_toggled);
                const double sw_w = std::min(w, 46.0);
                const double sw_h = std::min(h, 26.0);
                const double sx = x + (w - sw_w) * 0.5;
                const double sy = y + (h - sw_h) * 0.5;
                append_rounded_rect_path(cr, sx, sy, sw_w, sw_h, gfx::corner_radius{sw_h * 0.5});
                cairo_set_source_rgba(cr, active ? 0.31 : 0.72, active ? 0.27 : 0.72, active ? 0.90 : 0.75, 1.0);
                cairo_fill(cr);
                cairo_new_sub_path(cr);
                const double kx = active ? (sx + sw_w - sw_h * 0.5) : (sx + sw_h * 0.5);
                cairo_arc(cr, kx, sy + sw_h * 0.5, sw_h * 0.38, 0.0, 2.0 * 3.14159265358979323846);
                cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 1.0);
                cairo_fill(cr);
            }
            else if (n.kind() == core::control_kind::progress_bar)
            {
                const double frac = std::clamp(n.get<double>(core::prop_id::progress), 0.0, 1.0);
                const double cy = y + h * 0.5 - 2.0;
                append_rounded_rect_path(cr, x, cy, w, 4.0, gfx::corner_radius{2.0});
                cairo_set_source_rgba(cr, 0.85, 0.85, 0.88, 1.0);
                cairo_fill(cr);
                append_rounded_rect_path(cr, x, cy, w * frac, 4.0, gfx::corner_radius{2.0});
                cairo_set_source_rgba(cr, 0.31, 0.27, 0.90, 1.0);
                cairo_fill(cr);
            }
            else if (n.kind() == core::control_kind::stepper || n.kind() == core::control_kind::picker ||
                     n.kind() == core::control_kind::date_picker || n.kind() == core::control_kind::time_picker)
            {
                append_rounded_rect_path(cr, x + 0.5, y + 0.5, std::max(0.0, w - 1.0), std::max(0.0, h - 1.0),
                                         gfx::corner_radius{6.0});
                cairo_set_source_rgba(cr, 0.68, 0.68, 0.72, 0.7);
                cairo_set_line_width(cr, 1.0);
                cairo_stroke(cr);
                std::string label_txt;
                if (n.kind() == core::control_kind::stepper)
                {
                    label_txt = "-   " + std::to_string(static_cast<int>(std::lround(n.get<double>(core::prop_id::value)))) +
                                "   +";
                }
                else if (n.kind() == core::control_kind::picker)
                {
                    const auto& items = !n.get<core::string_list>(core::prop_id::items).empty()
                                            ? n.get<core::string_list>(core::prop_id::items)
                                            : n.get<core::string_list>(core::prop_id::items_source);
                    const auto idx = n.get<std::int32_t>(core::prop_id::selected_index);
                    if (idx >= 0 && static_cast<std::size_t>(idx) < items.size())
                    {
                        label_txt = items[static_cast<std::size_t>(idx)];
                    }
                    else
                    {
                        label_txt = n.get<std::string>(core::prop_id::title);
                    }
                }
                else if (n.kind() == core::control_kind::date_picker)
                {
                    label_txt = n.get<std::string>(core::prop_id::date_text);
                }
                else
                {
                    label_txt = n.get<std::string>(core::prop_id::time_text);
                }
                draw_pango_text_in_rect(cr, n, label_txt, {x + 8.0, y, std::max(1.0, w - 16.0), h}, fg_default,
                                        n.kind() == core::control_kind::stepper ? core::text_alignment::center
                                                                                : core::text_alignment::start,
                                        core::text_alignment::center, ui_scale);
            }
            else if (n.kind() == core::control_kind::image || n.kind() == core::control_kind::image_button)
            {
                const auto& src_a = n.get<core::image_source_spec>(core::prop_id::source);
                const auto& src_b = n.get<core::image_source_spec>(core::prop_id::image_source_prop);
                const std::string& raw = !src_a.source.empty() ? src_a.source : src_b.source;
                if (const auto resolved = resolve_asset_image_path(n.context(), raw))
                {
                    if (cairo_surface_t* const img = load_cairo_surface_from_file(*resolved))
                    {
                        const double iw = static_cast<double>(cairo_image_surface_get_width(img));
                        const double ih = static_cast<double>(cairo_image_surface_get_height(img));
                        if (iw > 0.0 && ih > 0.0)
                        {
                            const auto asp = n.get<core::image_aspect>(core::prop_id::aspect);
                            double sx = w / iw;
                            double sy = h / ih;
                            if (asp == core::image_aspect::aspect_fit)
                            {
                                const double uni = std::min(sx, sy);
                                sx = uni;
                                sy = uni;
                            }
                            else if (asp == core::image_aspect::aspect_fill)
                            {
                                const double uni = std::max(sx, sy);
                                sx = uni;
                                sy = uni;
                            }
                            else if (asp == core::image_aspect::center)
                            {
                                sx = 1.0;
                                sy = 1.0;
                            }
                            const double dw = iw * sx;
                            const double dh = ih * sy;
                            const double dx = x + (w - dw) * 0.5;
                            const double dy = y + (h - dh) * 0.5;
                            cairo_save(cr);
                            cairo_rectangle(cr, x, y, w, h);
                            cairo_clip(cr);
                            cairo_translate(cr, dx, dy);
                            cairo_scale(cr, sx, sy);
                            cairo_set_source_surface(cr, img, 0.0, 0.0);
                            cairo_paint(cr);
                            cairo_restore(cr);
                        }
                        cairo_surface_destroy(img);
                    }
                }
            }
            else if (is_shape)
            {
                gtk_shape_draw_state st;
                capture_shape_state_from_node(n, st);
                cairo_save(cr);
                cairo_translate(cr, x, y);
                render_shape_state(cr, st, w, h);
                cairo_restore(cr);
            }

            if (n.kind() != core::control_kind::radio_button)
            {
                for (const auto& ch : n.children())
                {
                    if (ch)
                    {
                        render_node_cairo(cr, *ch, x, y, ui_scale, dark_theme);
                    }
                }
            }
            cairo_restore(cr);
        }

        gboolean invoke_posted_fn(gpointer data)
        {
            auto* const fn = static_cast<core::move_only_function<void()>*>(data);
            if (fn != nullptr && *fn)
            {
                (*fn)();
            }
            delete fn;
            return G_SOURCE_REMOVE;
        }

        class gtk4_dispatcher final : public core::dispatcher
        {
        public:
            gtk4_dispatcher() : main_ctx_(g_main_context_default()) {}

            [[nodiscard]] bool is_on_ui_thread() const noexcept override
            {
                return g_main_context_is_owner(main_ctx_) != FALSE;
            }

            void post(core::move_only_function<void()> fn) override
            {
                if (!fn)
                {
                    return;
                }
                auto* const heap_fn = new core::move_only_function<void()>(std::move(fn));
                g_main_context_invoke_full(main_ctx_, G_PRIORITY_DEFAULT, invoke_posted_fn, heap_fn, nullptr);
            }

        private:
            GMainContext* main_ctx_;
        };

        gboolean on_gtk_clock_tick(gpointer data)
        {
            auto* const clock = static_cast<core::frame_clock*>(data);
            if (clock != nullptr && clock->is_running())
            {
                const gint64 now_us = g_get_monotonic_time();
                clock->frame.emit(std::chrono::nanoseconds{now_us * 1000LL});
                return G_SOURCE_CONTINUE;
            }
            return G_SOURCE_REMOVE;
        }

        class gtk4_frame_clock final : public core::frame_clock
        {
        public:
            ~gtk4_frame_clock() override
            {
                gtk4_frame_clock::stop();
            }

            void start() override
            {
                if (running_)
                {
                    return;
                }
                running_ = true;
                source_id_ = g_timeout_add(16, on_gtk_clock_tick, this);
            }

            void stop() override
            {
                running_ = false;
                if (source_id_ != 0U)
                {
                    g_source_remove(source_id_);
                    source_id_ = 0U;
                }
            }

            [[nodiscard]] bool is_running() const noexcept override
            {
                return running_;
            }

        private:
            bool running_{false};
            guint source_id_{0U};
        };
    } // namespace

    std::unique_ptr<platform_runtime> create_platform_runtime()
    {
        ensure_gtk_initialized();
        auto rt = std::make_unique<platform_runtime>();
        auto loop = std::shared_ptr<GMainLoop>(g_main_loop_new(nullptr, FALSE), &g_main_loop_unref);
        auto quit_flag = std::make_shared<std::atomic<bool>>(false);

        rt->backend_name = "linux_gtk4";
        rt->dispatcher = std::make_unique<gtk4_dispatcher>();
        rt->frame_clock = std::make_unique<gtk4_frame_clock>();
        rt->peer_factory = std::make_unique<gtk4_peer_factory>();
        rt->request_quit = [loop, quit_flag]() {
            quit_flag->store(true, std::memory_order_release);
            g_main_context_invoke(
                nullptr,
                +[](gpointer l) -> gboolean {
                    g_main_loop_quit(static_cast<GMainLoop*>(l));
                    return G_SOURCE_REMOVE;
                },
                loop.get());
        };
        rt->run_loop = [loop, quit_flag](const std::function<void()>& on_ready) -> int {
            if (on_ready)
            {
                on_ready();
            }
            if (!quit_flag->load(std::memory_order_acquire))
            {
                g_main_loop_run(loop.get());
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
            const double safe_scale = std::isfinite(scale) ? std::clamp(scale, 0.25, 4.0) : 1.0;
            const double safe_ui_scale = (std::isfinite(ui_scale) && ui_scale > 0.0) ? ui_scale : 1.0;
            const double safe_inset = std::isfinite(top_inset) ? std::max(0.0, top_inset) : 0.0;
            const double safe_bottom = std::isfinite(bottom_inset) ? std::max(0.0, bottom_inset) : 0.0;

            layout::layout_subtree(
                root, {0.0, safe_inset, viewport.width, std::max(0.0, viewport.height - safe_inset - safe_bottom)});

            const int px_w = std::max(1, static_cast<int>(std::lround(viewport.width * safe_scale)));
            const int px_h = std::max(1, static_cast<int>(std::lround(viewport.height * safe_scale)));
            cairo_surface_t* const surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, px_w, px_h);
            if (cairo_surface_status(surf) != CAIRO_STATUS_SUCCESS)
            {
                cairo_surface_destroy(surf);
                return false;
            }
            cairo_t* const cr = cairo_create(surf);
            cairo_scale(cr, safe_scale, safe_scale);

            if (dark_theme)
            {
                cairo_set_source_rgba(cr, 18.0 / 255.0, 18.0 / 255.0, 18.0 / 255.0, 1.0);
            }
            else
            {
                cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 1.0);
            }
            cairo_paint(cr);

            render_node_cairo(cr, root, 0.0, 0.0, safe_ui_scale, dark_theme);

            const std::string path_owned(png_path);
            const cairo_status_t status = cairo_surface_write_to_png(surf, path_owned.c_str());
            cairo_destroy(cr);
            cairo_surface_destroy(surf);
            return status == CAIRO_STATUS_SUCCESS;
        };
        return rt;
    }
} // namespace natui::hosting
