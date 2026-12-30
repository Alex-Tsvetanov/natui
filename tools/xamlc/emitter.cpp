#include "emitter.hpp"

#include <cctype>
#include <format>
#include <set>
#include <sstream>
#include <unordered_set>

namespace natui::xamlc
{
    namespace
    {
        [[nodiscard]] std::string fmt_float(double v)
        {
            std::string s = std::format("{}", v);
            if (!s.contains('.') && !s.contains('e') && !s.contains('E'))
            {
                s.append(".0");
            }
            return s;
        }

        [[nodiscard]] std::string fmt_f32(float v)
        {
            return fmt_float(static_cast<double>(v)) + "F";
        }

        [[nodiscard]] std::string emit_paint_expr(const gfx::paint& pt)
        {
            if (const auto sc = gfx::try_solid_color(pt))
            {
                return std::format(
                    "natui::gfx::paint{{natui::gfx::solid_paint{{natui::gfx::color{{{}, {}, {}, {}}}}}}}",
                    fmt_f32(sc->r), fmt_f32(sc->g), fmt_f32(sc->b), fmt_f32(sc->a));
            }
            if (const auto* lg = std::get_if<gfx::linear_gradient_paint>(&pt))
            {
                std::string stops = "{";
                for (std::size_t i = 0; i < lg->stops.size(); ++i)
                {
                    if (i > 0)
                    {
                        stops.append(", ");
                    }
                    const auto& s = lg->stops[i];
                    stops.append(std::format(
                        "natui::gfx::gradient_stop{{{}, natui::gfx::color{{{}, {}, {}, {}}}}}", fmt_f32(s.offset),
                        fmt_f32(s.value.r), fmt_f32(s.value.g), fmt_f32(s.value.b), fmt_f32(s.value.a)));
                }
                stops.append("}");
                return std::format(
                    "natui::gfx::paint{{natui::gfx::linear_gradient_paint{{natui::gfx::point{{{}, {}}}, "
                    "natui::gfx::point{{{}, {}}}, std::vector<natui::gfx::gradient_stop>{}}}}}",
                    fmt_float(lg->start.x), fmt_float(lg->start.y), fmt_float(lg->end.x), fmt_float(lg->end.y), stops);
            }
            if (const auto* rg = std::get_if<gfx::radial_gradient_paint>(&pt))
            {
                std::string stops = "{";
                for (std::size_t i = 0; i < rg->stops.size(); ++i)
                {
                    if (i > 0)
                    {
                        stops.append(", ");
                    }
                    const auto& s = rg->stops[i];
                    stops.append(std::format(
                        "natui::gfx::gradient_stop{{{}, natui::gfx::color{{{}, {}, {}, {}}}}}", fmt_f32(s.offset),
                        fmt_f32(s.value.r), fmt_f32(s.value.g), fmt_f32(s.value.b), fmt_f32(s.value.a)));
                }
                stops.append("}");
                return std::format(
                    "natui::gfx::paint{{natui::gfx::radial_gradient_paint{{natui::gfx::point{{{}, {}}}, {}, "
                    "std::vector<natui::gfx::gradient_stop>{}}}}}",
                    fmt_float(rg->center.x), fmt_float(rg->center.y), fmt_float(rg->radius), stops);
            }
            return "natui::gfx::paint{}";
        }

        [[nodiscard]] std::string emit_color_expr(gfx::color c)
        {
            return std::format("natui::gfx::color{{{}, {}, {}, {}}}", fmt_f32(c.r), fmt_f32(c.g), fmt_f32(c.b),
                               fmt_f32(c.a));
        }

        [[nodiscard]] std::string emit_text_decorations_expr(core::text_decorations td)
        {
            switch (td)
            {
                case core::text_decorations::none:
                    return "natui::core::text_decorations::none";
                case core::text_decorations::underline:
                    return "natui::core::text_decorations::underline";
                case core::text_decorations::strikethrough:
                    return "natui::core::text_decorations::strikethrough";
                case core::text_decorations::underline_strikethrough:
                    return "natui::core::text_decorations::underline_strikethrough";
            }
            return "natui::core::text_decorations::none";
        }

        [[nodiscard]] std::string emit_font_attrs_expr(core::font_attributes fa)
        {
            switch (fa)
            {
                case core::font_attributes::none:
                    return "natui::core::font_attributes::none";
                case core::font_attributes::bold:
                    return "natui::core::font_attributes::bold";
                case core::font_attributes::italic:
                    return "natui::core::font_attributes::italic";
                case core::font_attributes::bold_italic:
                    return "natui::core::font_attributes::bold_italic";
            }
            return "natui::core::font_attributes::none";
        }

        [[nodiscard]] std::string emit_geometry_ref_expr(const core::geometry_ref& gref)
        {
            if (!gref.ptr)
            {
                return "natui::core::geometry_ref{}";
            }
            const auto& g = *gref.ptr;
            std::string k_expr = "natui::core::geometry_kind::none";
            switch (g.kind)
            {
                case core::geometry_kind::none:
                    k_expr = "natui::core::geometry_kind::none";
                    break;
                case core::geometry_kind::rectangle:
                    k_expr = "natui::core::geometry_kind::rectangle";
                    break;
                case core::geometry_kind::round_rectangle:
                    k_expr = "natui::core::geometry_kind::round_rectangle";
                    break;
                case core::geometry_kind::ellipse:
                    k_expr = "natui::core::geometry_kind::ellipse";
                    break;
                case core::geometry_kind::polygon:
                    k_expr = "natui::core::geometry_kind::polygon";
                    break;
                case core::geometry_kind::path_data:
                    k_expr = "natui::core::geometry_kind::path_data";
                    break;
                case core::geometry_kind::group:
                    k_expr = "natui::core::geometry_kind::group";
                    break;
            }
            const std::string fr_expr = (g.rule == core::fill_rule::non_zero)
                                            ? "natui::core::fill_rule::non_zero"
                                            : "natui::core::fill_rule::even_odd";
            std::string pts = "natui::core::point_list{";
            for (std::size_t i = 0; i < g.points.size(); ++i)
            {
                if (i > 0)
                {
                    pts.append(", ");
                }
                pts.append(std::format("natui::gfx::point{{{}, {}}}", fmt_float(g.points[i].x),
                                       fmt_float(g.points[i].y)));
            }
            pts.push_back('}');

            std::string ch = "std::vector<natui::core::geometry_ref>{";
            for (std::size_t i = 0; i < g.children.size(); ++i)
            {
                if (i > 0)
                {
                    ch.append(", ");
                }
                ch.append(emit_geometry_ref_expr(g.children[i]));
            }
            ch.push_back('}');

            return std::format(
                "natui::core::geometry_ref{{std::make_shared<const natui::core::geometry_spec>(natui::core::geometry_spec{{"
                "{}, natui::gfx::rect{{{}, {}, {}, {}}}, natui::gfx::point{{{}, {}}}, {}, {}, "
                "natui::gfx::corner_radius{{{}, {}, {}, {}}}, {}, std::string({}), {}, {}, {}}})}}",
                k_expr, fmt_float(g.rect.x), fmt_float(g.rect.y), fmt_float(g.rect.width), fmt_float(g.rect.height),
                fmt_float(g.center.x), fmt_float(g.center.y), fmt_float(g.radius_x), fmt_float(g.radius_y),
                fmt_float(g.corner_radius.top_left), fmt_float(g.corner_radius.top_right),
                fmt_float(g.corner_radius.bottom_left), fmt_float(g.corner_radius.bottom_right), pts,
                escape_cpp_string(g.path_data), fr_expr, ch, fmt_float(g.stroke_thickness));
        }

        [[nodiscard]] std::string emit_prop_value_expr(const core::prop_value& v)
        {
            if (std::holds_alternative<std::monostate>(v))
            {
                return "natui::core::prop_value{}";
            }
            if (const auto* b = std::get_if<bool>(&v))
            {
                return std::string("natui::core::prop_value{") + (*b ? "true" : "false") + "}";
            }
            if (const auto* iv = std::get_if<std::int32_t>(&v))
            {
                return std::format("natui::core::prop_value{{static_cast<std::int32_t>({})}}", *iv);
            }
            if (const auto* dv = std::get_if<double>(&v))
            {
                return std::format("natui::core::prop_value{{{}}}", fmt_float(*dv));
            }
            if (const auto* c = std::get_if<gfx::color>(&v))
            {
                return std::format("natui::core::prop_value{{natui::gfx::color{{{}, {}, {}, {}}}}}",
                                   fmt_f32(c->r), fmt_f32(c->g), fmt_f32(c->b), fmt_f32(c->a));
            }
            if (const auto* t = std::get_if<gfx::thickness>(&v))
            {
                return std::format("natui::core::prop_value{{natui::gfx::thickness{{{}, {}, {}, {}}}}}",
                                   fmt_float(t->left), fmt_float(t->top), fmt_float(t->right), fmt_float(t->bottom));
            }
            if (const auto* cr = std::get_if<gfx::corner_radius>(&v))
            {
                return std::format("natui::core::prop_value{{natui::gfx::corner_radius{{{}, {}, {}, {}}}}}",
                                   fmt_float(cr->top_left), fmt_float(cr->top_right), fmt_float(cr->bottom_left),
                                   fmt_float(cr->bottom_right));
            }
            if (const auto* lo = std::get_if<core::layout_options>(&v))
            {
                std::string align = "natui::core::layout_alignment::fill";
                switch (lo->alignment)
                {
                    case core::layout_alignment::start:
                        align = "natui::core::layout_alignment::start";
                        break;
                    case core::layout_alignment::center:
                        align = "natui::core::layout_alignment::center";
                        break;
                    case core::layout_alignment::end:
                        align = "natui::core::layout_alignment::end";
                        break;
                    case core::layout_alignment::fill:
                        align = "natui::core::layout_alignment::fill";
                        break;
                }
                return std::format("natui::core::prop_value{{natui::core::layout_options{{{}, {}}}}}", align,
                                   lo->expands ? "true" : "false");
            }
            if (const auto* gd = std::get_if<core::grid_length_list>(&v))
            {
                std::string out = "natui::core::prop_value{natui::core::grid_length_list{";
                for (std::size_t i = 0; i < gd->size(); ++i)
                {
                    if (i > 0)
                    {
                        out.append(", ");
                    }
                    const auto& item = (*gd)[i];
                    if (item.unit == core::grid_unit_type::auto_size)
                    {
                        out.append("natui::core::grid_length::auto_len()");
                    }
                    else if (item.unit == core::grid_unit_type::absolute)
                    {
                        out.append(std::format("natui::core::grid_length::absolute({})", fmt_float(item.value)));
                    }
                    else
                    {
                        out.append(std::format("natui::core::grid_length::star({})", fmt_float(item.value)));
                    }
                }
                out.append("}}");
                return out;
            }
            if (const auto* ta = std::get_if<core::text_alignment>(&v))
            {
                switch (*ta)
                {
                    case core::text_alignment::start:
                        return "natui::core::prop_value{natui::core::text_alignment::start}";
                    case core::text_alignment::center:
                        return "natui::core::prop_value{natui::core::text_alignment::center}";
                    case core::text_alignment::end:
                        return "natui::core::prop_value{natui::core::text_alignment::end}";
                    case core::text_alignment::justify:
                        return "natui::core::prop_value{natui::core::text_alignment::justify}";
                }
            }
            if (const auto* lbm = std::get_if<core::line_break_mode>(&v))
            {
                switch (*lbm)
                {
                    case core::line_break_mode::no_wrap:
                        return "natui::core::prop_value{natui::core::line_break_mode::no_wrap}";
                    case core::line_break_mode::word_wrap:
                        return "natui::core::prop_value{natui::core::line_break_mode::word_wrap}";
                    case core::line_break_mode::character_wrap:
                        return "natui::core::prop_value{natui::core::line_break_mode::character_wrap}";
                    case core::line_break_mode::head_truncation:
                        return "natui::core::prop_value{natui::core::line_break_mode::head_truncation}";
                    case core::line_break_mode::tail_truncation:
                        return "natui::core::prop_value{natui::core::line_break_mode::tail_truncation}";
                    case core::line_break_mode::middle_truncation:
                        return "natui::core::prop_value{natui::core::line_break_mode::middle_truncation}";
                }
            }
            if (const auto* td = std::get_if<core::text_decorations>(&v))
            {
                return std::format("natui::core::prop_value{{{}}}", emit_text_decorations_expr(*td));
            }
            if (const auto* lo = std::get_if<core::layout_orientation>(&v))
            {
                switch (*lo)
                {
                    case core::layout_orientation::vertical:
                        return "natui::core::prop_value{natui::core::layout_orientation::vertical}";
                    case core::layout_orientation::horizontal:
                        return "natui::core::prop_value{natui::core::layout_orientation::horizontal}";
                    case core::layout_orientation::both:
                        return "natui::core::prop_value{natui::core::layout_orientation::both}";
                    case core::layout_orientation::neither:
                        return "natui::core::prop_value{natui::core::layout_orientation::neither}";
                }
            }
            if (const auto* fd = std::get_if<core::flex_direction>(&v))
            {
                switch (*fd)
                {
                    case core::flex_direction::row:
                        return "natui::core::prop_value{natui::core::flex_direction::row}";
                    case core::flex_direction::column:
                        return "natui::core::prop_value{natui::core::flex_direction::column}";
                    case core::flex_direction::row_reverse:
                        return "natui::core::prop_value{natui::core::flex_direction::row_reverse}";
                    case core::flex_direction::column_reverse:
                        return "natui::core::prop_value{natui::core::flex_direction::column_reverse}";
                }
            }
            if (const auto* fb = std::get_if<core::flex_basis>(&v))
            {
                return std::format("natui::core::prop_value{{natui::core::flex_basis{{{}, {}, {}}}}}",
                                   fmt_float(fb->value), fb->is_auto ? "true" : "false",
                                   fb->is_relative ? "true" : "false");
            }
            if (const auto* r = std::get_if<gfx::rect>(&v))
            {
                return std::format("natui::core::prop_value{{natui::gfx::rect{{{}, {}, {}, {}}}}}",
                                   fmt_float(r->x), fmt_float(r->y), fmt_float(r->width), fmt_float(r->height));
            }
            if (const auto* af = std::get_if<core::absolute_layout_flags>(&v))
            {
                return std::format("natui::core::prop_value{{natui::core::absolute_layout_flags{{static_cast<std::uint8_t>({})}}}}",
                                   static_cast<std::uint32_t>(af->bits));
            }
            if (const auto* sh = std::get_if<core::shadow_spec>(&v))
            {
                return std::format(
                    "natui::core::prop_value{{natui::core::shadow_spec{{{}, natui::gfx::point{{{}, {}}}, {}, {}, {}}}}}",
                    emit_paint_expr(sh->brush), fmt_float(sh->offset.x), fmt_float(sh->offset.y),
                    fmt_float(sh->radius), fmt_float(sh->opacity), sh->enabled ? "true" : "false");
            }
            if (const auto* fts = std::get_if<core::formatted_text_spans>(&v))
            {
                std::string out = "natui::core::prop_value{natui::core::formatted_text_spans{";
                for (std::size_t i = 0; i < fts->size(); ++i)
                {
                    if (i > 0)
                    {
                        out.append(", ");
                    }
                    const auto& sp = (*fts)[i];
                    out.append(std::format(
                        "natui::core::text_span{{std::string({}), {}, {}, {}, {}, std::string({}), {}, {}}}",
                        escape_cpp_string(sp.text), emit_color_expr(sp.text_color),
                        emit_color_expr(sp.background_color), fmt_float(sp.font_size),
                        emit_font_attrs_expr(sp.font_attrs), escape_cpp_string(sp.font_family),
                        fmt_float(sp.character_spacing), emit_text_decorations_expr(sp.decorations)));
                }
                out.append("}}");
                return out;
            }
            if (const auto* dl = std::get_if<core::double_list>(&v))
            {
                std::string out = "natui::core::prop_value{natui::core::double_list{";
                for (std::size_t i = 0; i < dl->size(); ++i)
                {
                    if (i > 0)
                    {
                        out.append(", ");
                    }
                    out.append(fmt_float((*dl)[i]));
                }
                out.append("}}");
                return out;
            }
            if (const auto* fa = std::get_if<core::font_attributes>(&v))
            {
                return std::format("natui::core::prop_value{{{}}}", emit_font_attrs_expr(*fa));
            }
            if (const auto* kb = std::get_if<core::keyboard_kind>(&v))
            {
                switch (*kb)
                {
                    case core::keyboard_kind::default_kb:
                        return "natui::core::prop_value{natui::core::keyboard_kind::default_kb}";
                    case core::keyboard_kind::plain:
                        return "natui::core::prop_value{natui::core::keyboard_kind::plain}";
                    case core::keyboard_kind::email:
                        return "natui::core::prop_value{natui::core::keyboard_kind::email}";
                    case core::keyboard_kind::numeric:
                        return "natui::core::prop_value{natui::core::keyboard_kind::numeric}";
                    case core::keyboard_kind::telephone:
                        return "natui::core::prop_value{natui::core::keyboard_kind::telephone}";
                    case core::keyboard_kind::text:
                        return "natui::core::prop_value{natui::core::keyboard_kind::text}";
                    case core::keyboard_kind::url:
                        return "natui::core::prop_value{natui::core::keyboard_kind::url}";
                }
            }
            if (const auto* asp = std::get_if<core::image_aspect>(&v))
            {
                switch (*asp)
                {
                    case core::image_aspect::aspect_fit:
                        return "natui::core::prop_value{natui::core::image_aspect::aspect_fit}";
                    case core::image_aspect::aspect_fill:
                        return "natui::core::prop_value{natui::core::image_aspect::aspect_fill}";
                    case core::image_aspect::fill:
                        return "natui::core::prop_value{natui::core::image_aspect::fill}";
                    case core::image_aspect::center:
                        return "natui::core::prop_value{natui::core::image_aspect::center}";
                }
            }
            if (const auto* eas = std::get_if<core::editor_auto_size>(&v))
            {
                switch (*eas)
                {
                    case core::editor_auto_size::disabled:
                        return "natui::core::prop_value{natui::core::editor_auto_size::disabled}";
                    case core::editor_auto_size::text_changes:
                        return "natui::core::prop_value{natui::core::editor_auto_size::text_changes}";
                }
            }
            if (const auto* cbv = std::get_if<core::clear_button_visibility>(&v))
            {
                switch (*cbv)
                {
                    case core::clear_button_visibility::never:
                        return "natui::core::prop_value{natui::core::clear_button_visibility::never}";
                    case core::clear_button_visibility::while_editing:
                        return "natui::core::prop_value{natui::core::clear_button_visibility::while_editing}";
                }
            }
            if (const auto* img = std::get_if<core::image_source_spec>(&v))
            {
                return std::format(
                    "natui::core::prop_value{{natui::core::image_source_spec{{std::string({}), std::string({}), "
                    "std::string({}), {}, {}, {}}}}}",
                    escape_cpp_string(img->source), escape_cpp_string(img->font_glyph),
                    escape_cpp_string(img->font_family), fmt_float(img->font_size), emit_color_expr(img->font_color),
                    img->is_font ? "true" : "false");
            }
            if (const auto* sl = std::get_if<core::string_list>(&v))
            {
                std::string out = "natui::core::prop_value{natui::core::string_list{";
                for (std::size_t i = 0; i < sl->size(); ++i)
                {
                    if (i > 0)
                    {
                        out.append(", ");
                    }
                    out.append(std::format("std::string({})", escape_cpp_string((*sl)[i])));
                }
                out.append("}}");
                return out;
            }
            if (const auto* sil = std::get_if<core::swipe_item_list>(&v))
            {
                std::string out = "natui::core::prop_value{natui::core::swipe_item_list{";
                for (std::size_t i = 0; i < sil->size(); ++i)
                {
                    if (i > 0)
                    {
                        out.append(", ");
                    }
                    const auto& sp = (*sil)[i];
                    out.append(std::format("natui::core::swipe_item_spec{{std::string({}), {}, std::string({})}}",
                                           escape_cpp_string(sp.text), emit_color_expr(sp.background_color),
                                           escape_cpp_string(sp.icon_source)));
                }
                out.append("}}");
                return out;
            }
            if (const auto* fr = std::get_if<core::fill_rule>(&v))
            {
                return (*fr == core::fill_rule::non_zero)
                           ? "natui::core::prop_value{natui::core::fill_rule::non_zero}"
                           : "natui::core::prop_value{natui::core::fill_rule::even_odd}";
            }
            if (const auto* lj = std::get_if<core::pen_line_join>(&v))
            {
                switch (*lj)
                {
                    case core::pen_line_join::miter:
                        return "natui::core::prop_value{natui::core::pen_line_join::miter}";
                    case core::pen_line_join::bevel:
                        return "natui::core::prop_value{natui::core::pen_line_join::bevel}";
                    case core::pen_line_join::round:
                        return "natui::core::prop_value{natui::core::pen_line_join::round}";
                }
            }
            if (const auto* lc = std::get_if<core::pen_line_cap>(&v))
            {
                switch (*lc)
                {
                    case core::pen_line_cap::flat:
                        return "natui::core::prop_value{natui::core::pen_line_cap::flat}";
                    case core::pen_line_cap::square:
                        return "natui::core::prop_value{natui::core::pen_line_cap::square}";
                    case core::pen_line_cap::round:
                        return "natui::core::prop_value{natui::core::pen_line_cap::round}";
                }
            }
            if (const auto* sm = std::get_if<core::stretch_mode>(&v))
            {
                switch (*sm)
                {
                    case core::stretch_mode::none:
                        return "natui::core::prop_value{natui::core::stretch_mode::none}";
                    case core::stretch_mode::fill:
                        return "natui::core::prop_value{natui::core::stretch_mode::fill}";
                    case core::stretch_mode::uniform:
                        return "natui::core::prop_value{natui::core::stretch_mode::uniform}";
                    case core::stretch_mode::uniform_to_fill:
                        return "natui::core::prop_value{natui::core::stretch_mode::uniform_to_fill}";
                }
            }
            if (const auto* is = std::get_if<core::indicator_shape>(&v))
            {
                return (*is == core::indicator_shape::square)
                           ? "natui::core::prop_value{natui::core::indicator_shape::square}"
                           : "natui::core::prop_value{natui::core::indicator_shape::circle}";
            }
            if (const auto* pl = std::get_if<core::point_list>(&v))
            {
                std::string out = "natui::core::prop_value{natui::core::point_list{";
                for (std::size_t i = 0; i < pl->size(); ++i)
                {
                    if (i > 0)
                    {
                        out.append(", ");
                    }
                    out.append(std::format("natui::gfx::point{{{}, {}}}", fmt_float((*pl)[i].x),
                                           fmt_float((*pl)[i].y)));
                }
                out.append("}}");
                return out;
            }
            if (const auto* gr = std::get_if<core::geometry_ref>(&v))
            {
                return std::format("natui::core::prop_value{{{}}}", emit_geometry_ref_expr(*gr));
            }
            if (const auto* il = std::get_if<core::items_layout_spec>(&v))
            {
                const char* const kind_expr = [&]() -> const char* {
                    switch (il->kind)
                    {
                        case core::items_layout_kind::vertical_list:
                            return "natui::core::items_layout_kind::vertical_list";
                        case core::items_layout_kind::horizontal_list:
                            return "natui::core::items_layout_kind::horizontal_list";
                        case core::items_layout_kind::vertical_grid:
                            return "natui::core::items_layout_kind::vertical_grid";
                        case core::items_layout_kind::horizontal_grid:
                            return "natui::core::items_layout_kind::horizontal_grid";
                    }
                    return "natui::core::items_layout_kind::vertical_list";
                }();
                return std::format("natui::core::prop_value{{natui::core::items_layout_spec{{{}, {}, {}, {}}}}}",
                                   kind_expr, il->span, fmt_float(il->horizontal_spacing),
                                   fmt_float(il->vertical_spacing));
            }
            if (const auto* sm = std::get_if<core::selection_mode>(&v))
            {
                switch (*sm)
                {
                    case core::selection_mode::none:
                        return "natui::core::prop_value{natui::core::selection_mode::none}";
                    case core::selection_mode::single:
                        return "natui::core::prop_value{natui::core::selection_mode::single}";
                    case core::selection_mode::multiple:
                        return "natui::core::prop_value{natui::core::selection_mode::multiple}";
                }
            }
            if (const auto* is = std::get_if<core::item_sizing_strategy>(&v))
            {
                return (*is == core::item_sizing_strategy::measure_first_item)
                           ? "natui::core::prop_value{natui::core::item_sizing_strategy::measure_first_item}"
                           : "natui::core::prop_value{natui::core::item_sizing_strategy::measure_all_items}";
            }
            if (const auto* iusm = std::get_if<core::items_updating_scroll_mode>(&v))
            {
                switch (*iusm)
                {
                    case core::items_updating_scroll_mode::keep_items_in_view:
                        return "natui::core::prop_value{natui::core::items_updating_scroll_mode::keep_items_in_view}";
                    case core::items_updating_scroll_mode::keep_scroll_offset:
                        return "natui::core::prop_value{natui::core::items_updating_scroll_mode::keep_scroll_offset}";
                    case core::items_updating_scroll_mode::keep_last_item_in_view:
                        return "natui::core::prop_value{natui::core::items_updating_scroll_mode::keep_last_item_in_view}";
                }
            }
            if (const auto* ccr = std::get_if<core::collection_child_role>(&v))
            {
                switch (*ccr)
                {
                    case core::collection_child_role::item:
                        return "natui::core::prop_value{natui::core::collection_child_role::item}";
                    case core::collection_child_role::header:
                        return "natui::core::prop_value{natui::core::collection_child_role::header}";
                    case core::collection_child_role::footer:
                        return "natui::core::prop_value{natui::core::collection_child_role::footer}";
                    case core::collection_child_role::group_header:
                        return "natui::core::prop_value{natui::core::collection_child_role::group_header}";
                    case core::collection_child_role::group_footer:
                        return "natui::core::prop_value{natui::core::collection_child_role::group_footer}";
                    case core::collection_child_role::empty_view:
                        return "natui::core::prop_value{natui::core::collection_child_role::empty_view}";
                }
            }
            if (const auto* sv = std::get_if<std::string>(&v))
            {
                return std::format("natui::core::prop_value{{std::string({})}}", escape_cpp_string(*sv));
            }
            if (const auto* pt = std::get_if<gfx::paint>(&v))
            {
                return std::format("natui::core::prop_value{{{}}}", emit_paint_expr(*pt));
            }
            return "natui::core::prop_value{}";
        }

        struct collected_binding
        {
            std::size_t target_slot{0};
            core::prop_id pid{};
            std::string path;
            std::string mode{"natui::core::binding_mode::one_way"};
            std::string string_format;
            std::string fallback_literal;
        };

        struct collected_symbols
        {
            std::vector<std::string> x_names;
            std::unordered_set<std::string> seen_names;
            std::vector<compiled_event_hook> events;
            std::unordered_set<std::string> seen_events;
            std::vector<collected_binding> bindings;
        };

        [[nodiscard]] bool collect_element_symbols(const element_ast& el, collected_symbols& sym, std::string& err)
        {
            if (!el.x_name.empty())
            {
                if (!sym.seen_names.insert(el.x_name).second)
                {
                    err = "Duplicate x:Name in XAML: " + el.x_name;
                    return false;
                }
                sym.x_names.push_back(el.x_name);
            }
            for (const auto& ev : el.events)
            {
                const std::string key = std::string(core::describe(ev.id).cpp_name) + ":" + ev.handler_name;
                if (sym.seen_events.insert(key).second)
                {
                    sym.events.push_back(ev);
                }
            }
            for (const auto& c : el.children)
            {
                if (!collect_element_symbols(c, sym, err))
                {
                    return false;
                }
            }
            return true;
        }

        void collect_bindings_only(const element_ast& el, std::vector<collected_binding>& out, std::size_t& next_slot)
        {
            std::optional<std::size_t> my_slot;
            for (const auto& pa : el.props)
            {
                if (const auto* m = std::get_if<std::shared_ptr<const markup_expr>>(&pa.value))
                {
                    if (*m && (*m)->kind == markup_kind::binding)
                    {
                        if (!my_slot.has_value())
                        {
                            my_slot = next_slot++;
                        }
                        collected_binding b;
                        b.target_slot = *my_slot;
                        b.pid = pa.id;
                        if (const auto p_arg = (*m)->find_arg("Path"))
                        {
                            b.path = p_arg->literal_text;
                        }
                        else
                        {
                            b.path = (*m)->positional_arg;
                        }
                        if (const auto m_arg = (*m)->find_arg("Mode"))
                        {
                            if (m_arg->literal_text == "TwoWay")
                            {
                                b.mode = "natui::core::binding_mode::two_way";
                            }
                            else if (m_arg->literal_text == "OneTime")
                            {
                                b.mode = "natui::core::binding_mode::one_time";
                            }
                            else if (m_arg->literal_text == "OneWayToSource")
                            {
                                b.mode = "natui::core::binding_mode::one_way_to_source";
                            }
                        }
                        if (const auto sf = (*m)->find_arg("StringFormat"))
                        {
                            b.string_format = sf->literal_text;
                        }
                        if (const auto fb = (*m)->find_arg("FallbackValue"))
                        {
                            b.fallback_literal = fb->literal_text;
                        }
                        out.push_back(std::move(b));
                    }
                }
            }
            for (const auto& c : el.children)
            {
                collect_bindings_only(c, out, next_slot);
            }
        }

        void emit_resources_block(std::ostringstream& cpp, const resource_dict_ast& res, std::string_view dict_expr,
                                  const std::string& indent)
        {
            for (const auto& rv : res.values)
            {
                if (const auto* pv = std::get_if<core::prop_value>(&rv.value))
                {
                    cpp << indent << dict_expr << ".set(" << escape_cpp_string(rv.key) << ", "
                        << emit_prop_value_expr(*pv) << ");\n";
                }
            }
            for (std::size_t si = 0; si < res.styles.size(); ++si)
            {
                const auto& st = res.styles[si];
                const std::string svar = std::format("st_{}", si);
                cpp << indent << "auto " << svar << " = std::make_shared<natui::core::style>("
                    << escape_cpp_string(st.target_type) << ");\n";
                if (!st.based_on_key.empty())
                {
                    cpp << indent << svar << "->set_base_resource_key(" << escape_cpp_string(st.based_on_key) << ");\n";
                }
                for (const auto& setter : st.setters)
                {
                    const std::string pid_expr =
                        std::format("natui::core::prop_id::{}", core::describe(setter.id).cpp_name);
                    if (const auto* pv = std::get_if<core::prop_value>(&setter.value))
                    {
                        if (setter.id == core::prop_id::font_size && setter.named_font_size == "large")
                        {
                            cpp << indent << svar << "->add_setter(" << pid_expr
                                << ", natui::core::prop_value{(ctx != nullptr ? ctx->named_font_large : 22.0)});\n";
                        }
                        else
                        {
                            cpp << indent << svar << "->add_setter(" << pid_expr << ", " << emit_prop_value_expr(*pv)
                                << ");\n";
                        }
                    }
                    else if (const auto* m = std::get_if<std::shared_ptr<const markup_expr>>(&setter.value))
                    {
                        if (*m && (*m)->kind == markup_kind::dynamic_resource)
                        {
                            cpp << indent << svar << "->add_dynamic_resource_setter(" << pid_expr << ", "
                                << escape_cpp_string((*m)->positional_arg) << ");\n";
                        }
                        else if (*m && (*m)->kind == markup_kind::static_resource)
                        {
                            cpp << indent << "{\n"
                                << indent << "    natui::core::prop_value rval;\n"
                                << indent << "    if (" << dict_expr << ".try_get("
                                << escape_cpp_string((*m)->positional_arg) << ", rval))\n"
                                << indent << "    {\n"
                                << indent << "        " << svar << "->add_setter(" << pid_expr << ", std::move(rval));\n"
                                << indent << "    }\n"
                                << indent << "}\n";
                        }
                    }
                }
                if (st.key.empty())
                {
                    cpp << indent << dict_expr << ".add_style(std::move(" << svar << "));\n";
                }
                else
                {
                    cpp << indent << dict_expr << ".set(" << escape_cpp_string(st.key) << ", natui::core::prop_value{std::move("
                        << svar << ")});\n";
                }
            }
        }

        void emit_markup_prop_assign(std::ostringstream& cpp, std::string_view node_var, core::prop_id pid,
                                     const markup_expr& m, const std::string& indent)
        {
            const std::string pid_expr = std::format("natui::core::prop_id::{}", core::describe(pid).cpp_name);
            switch (m.kind)
            {
                case markup_kind::static_resource:
                    cpp << indent << "{\n"
                        << indent << "    natui::core::prop_value rval;\n"
                        << indent << "    if (" << node_var << "->try_get_resource("
                        << escape_cpp_string(m.positional_arg) << ", rval))\n"
                        << indent << "    {\n"
                        << indent << "        " << node_var << "->set_prop(" << pid_expr << ", std::move(rval));\n"
                        << indent << "    }\n"
                        << indent << "}\n";
                    break;
                case markup_kind::dynamic_resource:
                    cpp << indent << node_var << "->set_dynamic_resource(" << pid_expr << ", "
                        << escape_cpp_string(m.positional_arg) << ");\n";
                    break;
                case markup_kind::app_theme_binding:
                {
                    const auto light = m.find_arg("Light");
                    const auto dark = m.find_arg("Dark");
                    cpp << indent << "{\n"
                        << indent << "    const bool is_dark = (ctx != nullptr) && ctx->dark_theme;\n"
                        << indent << "    natui::core::prop_value tv;\n";
                    auto emit_branch = [&](const std::shared_ptr<const markup_expr>& branch) {
                        if (!branch)
                        {
                            return;
                        }
                        if (branch->kind == markup_kind::static_resource)
                        {
                            cpp << indent << "        (void)" << node_var << "->try_get_resource("
                                << escape_cpp_string(branch->positional_arg) << ", tv);\n";
                        }
                        else if (core::describe(pid).kind == core::prop_val_kind::color)
                        {
                            cpp << indent << "        if (const auto c = natui::gfx::color::try_parse("
                                << escape_cpp_string(branch->literal_text) << ")) { tv = *c; }\n";
                        }
                        else if (core::describe(pid).kind == core::prop_val_kind::paint)
                        {
                            cpp << indent << "        if (const auto c = natui::gfx::color::try_parse("
                                << escape_cpp_string(branch->literal_text)
                                << ")) { tv = natui::gfx::paint{natui::gfx::solid_paint{*c}}; }\n";
                        }
                        else if (core::describe(pid).kind == core::prop_val_kind::text)
                        {
                            cpp << indent << "        tv = std::string(" << escape_cpp_string(branch->literal_text)
                                << ");\n";
                        }
                    };
                    cpp << indent << "    if (!is_dark)\n" << indent << "    {\n";
                    emit_branch(light ? light : dark);
                    cpp << indent << "    }\n" << indent << "    else\n" << indent << "    {\n";
                    emit_branch(dark ? dark : light);
                    cpp << indent << "    }\n"
                        << indent << "    if (!std::holds_alternative<std::monostate>(tv))\n"
                        << indent << "    {\n"
                        << indent << "        " << node_var << "->set_prop(" << pid_expr << ", std::move(tv));\n"
                        << indent << "    }\n"
                        << indent << "}\n";
                    break;
                }
                case markup_kind::on_platform:
                {
                    auto pick_text = [&](std::string_view key) -> std::string {
                        if (const auto a = m.find_arg(key))
                        {
                            return a->literal_text;
                        }
                        if (const auto def = m.find_arg("Default"))
                        {
                            return def->literal_text;
                        }
                        return {};
                    };
                    cpp << indent << "{\n";
                    auto emit_set = [&](std::string_view val) {
                        if (val.empty())
                        {
                            return;
                        }
                        if (core::describe(pid).kind == core::prop_val_kind::floating)
                        {
                            cpp << indent << "    " << node_var << "->set_prop(" << pid_expr << ", std::stod("
                                << escape_cpp_string(val) << "));\n";
                        }
                        else
                        {
                            cpp << indent << "    " << node_var << "->set_prop(" << pid_expr << ", std::string("
                                << escape_cpp_string(val) << "));\n";
                        }
                    };
                    cpp << "#ifdef __ANDROID__\n";
                    emit_set(pick_text("Android"));
                    cpp << "#elifdef __APPLE__\n";
                    emit_set(pick_text("MacCatalyst").empty() ? pick_text("iOS") : pick_text("MacCatalyst"));
                    cpp << "#elifdef _WIN32\n";
                    emit_set(pick_text("WinUI"));
                    cpp << "#elifdef __linux__\n";
                    emit_set(pick_text("Linux"));
                    cpp << "#else\n";
                    emit_set(pick_text("Default"));
                    cpp << "#endif\n" << indent << "}\n";
                    break;
                }
                case markup_kind::x_null:
                    cpp << indent << node_var << "->clear_prop(" << pid_expr << ");\n";
                    break;
                case markup_kind::binding:
                case markup_kind::literal:
                case markup_kind::relative_source:
                case markup_kind::on_idiom:
                case markup_kind::x_static:
                    break;
            }
        }

        void emit_element_builder(std::ostringstream& cpp, const element_ast& el, std::string_view out_unique_var,
                                  std::string_view parent_raw_var, int& counter, std::size_t& binding_slot,
                                  bool wire_events_and_fields, bool bind_to_item = false,
                                  const std::string& indent = "    ")
        {
            const int id = counter++;
            const std::string created_var =
                parent_raw_var.empty() ? std::string(out_unique_var) : std::format("owned_{}", id);
            const std::string raw_var = std::format("n_{}", id);
            cpp << indent << "auto " << created_var << " = natui::ui::node::create(natui::core::control_kind::"
                << core::describe(el.kind).cpp_name << ", ctx);\n";
            cpp << indent << "natui::ui::node* const " << raw_var << " = ";
            if (parent_raw_var.empty())
            {
                cpp << created_var << ".get();\n";
            }
            else
            {
                cpp << "&" << parent_raw_var << "->add_child(std::move(" << created_var << "));\n";
            }
            cpp << indent << "(void)" << raw_var << ";\n";

            if (wire_events_and_fields && !bind_to_item && !el.x_name.empty())
            {
                cpp << indent << "this->" << el.x_name << " = " << raw_var << ";\n";
                cpp << indent << raw_var << "->set_name(" << escape_cpp_string(el.x_name) << ");\n";
            }

            if (!el.resources.values.empty() || !el.resources.styles.empty())
            {
                cpp << indent << "{\n";
                cpp << indent << "    auto& res_dict = " << raw_var << "->resources();\n";
                emit_resources_block(cpp, el.resources, "res_dict", indent + "    ");
                cpp << indent << "}\n";
            }

            bool has_binding_on_self = false;
            for (const auto& pa : el.props)
            {
                const std::string pid_expr = std::format("natui::core::prop_id::{}", core::describe(pa.id).cpp_name);
                if (const auto* pv = std::get_if<core::prop_value>(&pa.value))
                {
                    if (pa.id == core::prop_id::font_size && pa.named_font_size == "large")
                    {
                        cpp << indent << raw_var << "->set_prop(" << pid_expr
                            << ", natui::core::prop_value{(ctx != nullptr ? ctx->named_font_large : 22.0)});\n";
                    }
                    else
                    {
                        cpp << indent << raw_var << "->set_prop(" << pid_expr << ", " << emit_prop_value_expr(*pv)
                            << ");\n";
                    }
                }
                else if (const auto* m = std::get_if<std::shared_ptr<const markup_expr>>(&pa.value))
                {
                    if (*m)
                    {
                        if ((*m)->kind == markup_kind::binding)
                        {
                            if (bind_to_item)
                            {
                                std::string path = (*m)->positional_arg;
                                if (const auto p_arg = (*m)->find_arg("Path"))
                                {
                                    path = p_arg->literal_text;
                                }
                                std::string str_fmt;
                                if (const auto sf = (*m)->find_arg("StringFormat"))
                                {
                                    str_fmt = sf->literal_text;
                                }
                                const auto kind = core::describe(pa.id).kind;
                                if (kind == core::prop_val_kind::text)
                                {
                                    const std::string text_expr =
                                        str_fmt.empty()
                                            ? std::format("item.field_or_text({})", escape_cpp_string(path))
                                            : std::format("item.format_field({}, {})", escape_cpp_string(path),
                                                          escape_cpp_string(str_fmt));
                                    cpp << indent << raw_var << "->set_prop(" << pid_expr
                                        << ", natui::core::prop_value{" << text_expr << "});\n";
                                }
                                else if (kind == core::prop_val_kind::image_source)
                                {
                                    cpp << indent << "natui::core::image_source_spec " << raw_var << "_img{};\n";
                                    cpp << indent << raw_var << "_img.source = item.field_or_text("
                                        << escape_cpp_string(path) << ");\n";
                                    cpp << indent << raw_var << "->set_prop(" << pid_expr
                                        << ", natui::core::prop_value{std::move(" << raw_var << "_img)});\n";
                                }
                                else if (pa.id == core::prop_id::items_source &&
                                         (el.kind == core::control_kind::collection_view ||
                                          el.kind == core::control_kind::carousel_view))
                                {
                                    cpp << indent << raw_var << "->ensure_collection().items = item.children;\n";
                                    cpp << indent << raw_var << "->ensure_collection().has_structured_items = true;\n";
                                }
                            }
                            else
                            {
                                has_binding_on_self = true;
                            }
                        }
                        else
                        {
                            emit_markup_prop_assign(cpp, raw_var, pa.id, **m, indent);
                        }
                    }
                }
            }
            if (wire_events_and_fields && !bind_to_item && has_binding_on_self)
            {
                (void)binding_slot++;
                cpp << indent << "binding_targets_.push_back(" << raw_var << ");\n";
            }

            if (wire_events_and_fields && !bind_to_item)
            {
                for (const auto& ev : el.events)
                {
                    if (ev.id == core::event_id::clicked)
                    {
                        cpp << indent << raw_var << "->on_clicked().connect([this]() { if (on_" << ev.handler_name
                            << ") { on_" << ev.handler_name << "(); } });\n";
                    }
                    else if (ev.id == core::event_id::completed)
                    {
                        cpp << indent << raw_var << "->on_completed().connect([this]() { if (on_" << ev.handler_name
                            << ") { on_" << ev.handler_name << "(); } });\n";
                    }
                    else if (ev.id == core::event_id::text_changed)
                    {
                        cpp << indent << raw_var
                            << "->on_text_changed().connect([this](std::string_view old_v, std::string_view new_v) { "
                               "if (on_"
                            << ev.handler_name << ") { on_" << ev.handler_name << "(old_v, new_v); } });\n";
                    }
                    else if (ev.id == core::event_id::size_changed)
                    {
                        cpp << indent << raw_var
                            << "->on_size_changed().connect([this](natui::gfx::size sz) { if (on_" << ev.handler_name
                            << ") { on_" << ev.handler_name << "(sz); } });\n";
                    }
                    else if (ev.id == core::event_id::loaded)
                    {
                        cpp << indent << raw_var << "->on_loaded().connect([this]() { if (on_" << ev.handler_name
                            << ") { on_" << ev.handler_name << "(); } });\n";
                    }
                    else if (ev.id == core::event_id::unloaded)
                    {
                        cpp << indent << raw_var << "->on_unloaded().connect([this]() { if (on_" << ev.handler_name
                            << ") { on_" << ev.handler_name << "(); } });\n";
                    }
                }
            }

            for (const auto& child : el.children)
            {
                emit_element_builder(cpp, child, {}, raw_var, counter, binding_slot, wire_events_and_fields,
                                     bind_to_item, indent);
            }

            if (el.collection_templates)
            {
                auto emit_tpl = [&](std::string_view field_name, const std::optional<element_ast>& tpl_ast) {
                    if (!tpl_ast.has_value())
                    {
                        return;
                    }
                    const std::string tpl_root_var = std::format("tpl_{}", counter++);
                    cpp << indent << raw_var << "->ensure_collection()." << field_name
                        << " = [](natui::ui::ui_context* ctx, const natui::ui::collection_item_data& item) -> "
                           "std::unique_ptr<natui::ui::node> {\n";
                    cpp << indent << "    (void)item;\n";
                    emit_element_builder(cpp, *tpl_ast, tpl_root_var, {}, counter, binding_slot, false, true,
                                         indent + "    ");
                    cpp << indent << "    return " << tpl_root_var << ";\n";
                    cpp << indent << "};\n";
                };
                emit_tpl("item_template", el.collection_templates->item_template);
                emit_tpl("group_header_template", el.collection_templates->group_header_template);
                emit_tpl("group_footer_template", el.collection_templates->group_footer_template);
                emit_tpl("header_template", el.collection_templates->header_template);
                emit_tpl("footer_template", el.collection_templates->footer_template);
                emit_tpl("empty_view_template", el.collection_templates->empty_view_template);
                if (el.collection_templates->empty_view_element.has_value())
                {
                    const std::string ev_root_var = std::format("ev_{}", counter++);
                    cpp << indent << raw_var
                        << "->ensure_collection().empty_view_factory = [](natui::ui::ui_context* ctx) -> "
                           "std::unique_ptr<natui::ui::node> {\n";
                    emit_element_builder(cpp, *el.collection_templates->empty_view_element, ev_root_var, {}, counter,
                                         binding_slot, false, false, indent + "    ");
                    cpp << indent << "    return " << ev_root_var << ";\n";
                    cpp << indent << "};\n";
                }
            }

            if (el.kind == core::control_kind::collection_view || el.kind == core::control_kind::carousel_view)
            {
                cpp << indent << raw_var << "->rebuild_collection_items();\n";
            }
        }
    } // namespace

    std::string escape_cpp_string(std::string_view s)
    {
        std::string out;
        out.reserve(s.size() + 4);
        out.push_back('"');
        bool prev_hex = false;
        for (std::size_t i = 0; i < s.size(); ++i)
        {
            const char c = s[i];
            const auto u = static_cast<unsigned char>(c);
            if (prev_hex && std::isxdigit(u) != 0)
            {
                out.append("\"\"");
            }
            prev_hex = false;
            switch (c)
            {
                case '\\':
                    out.append("\\\\");
                    break;
                case '"':
                    out.append("\\\"");
                    break;
                case '\n':
                    out.append("\\n");
                    break;
                case '\r':
                    out.append("\\r");
                    break;
                case '\t':
                    out.append("\\t");
                    break;
                case '?':
                    // Prevent accidental C++ trigraph formation if followed by '?'
                    if (i + 1 < s.size() && s[i + 1] == '?')
                    {
                        out.append("\\?");
                    }
                    else
                    {
                        out.push_back('?');
                    }
                    break;
                default:
                    if (u < 0x20U || u == 0x7FU)
                    {
                        out.append(std::format("\\x{:02x}", static_cast<unsigned int>(u)));
                        prev_hex = true;
                    }
                    else
                    {
                        out.push_back(c);
                    }
                    break;
            }
        }
        out.push_back('"');
        return out;
    }

    std::string to_snake_case_identifier(std::string_view pascal)
    {
        std::string out;
        out.reserve(pascal.size() + 4);
        for (std::size_t i = 0; i < pascal.size(); ++i)
        {
            const char c = pascal[i];
            const auto u = static_cast<unsigned char>(c);
            if (std::isupper(u) != 0)
            {
                if (i > 0 && (std::islower(static_cast<unsigned char>(pascal[i - 1])) != 0))
                {
                    out.push_back('_');
                }
                out.push_back(static_cast<char>(std::tolower(u)));
            }
            else if (std::isalnum(u) != 0 || c == '_')
            {
                out.push_back(c);
            }
        }
        if (!is_valid_cpp_identifier(out))
        {
            return {};
        }
        return out;
    }

    emitted_cpp emit_cpp(const xaml_document& doc, std::string_view header_include_name)
    {
        collected_symbols sym;
        std::string err;
        if (!collect_element_symbols(doc.root, sym, err))
        {
            return {.hpp = {}, .cpp = {}, .error = err};
        }
        std::size_t slot_count = 0;
        collect_bindings_only(doc.root, sym.bindings, slot_count);

        for (const auto& b : sym.bindings)
        {
            if (!b.path.empty() && to_snake_case_identifier(b.path).empty())
            {
                return {.hpp = {}, .cpp = {}, .error = "Invalid binding path identifier: " + b.path};
            }
        }

        std::ostringstream hpp;
        hpp << "// Auto-generated by natui-xamlc (single-source schema AOT XAML compiler). Do not edit.\n"
            << "#pragma once\n\n"
            << "#include <functional>\n"
            << "#include <memory>\n"
            << "#include <string>\n"
            << "#include <string_view>\n"
            << "#include <type_traits>\n"
            << "#include <vector>\n\n"
            << "#include \"natui/core/binding.hpp\"\n"
            << "#include \"natui/gfx/geometry.hpp\"\n"
            << "#include \"natui/ui/node.hpp\"\n\n"
            << "namespace " << doc.cpp_namespace << "\n{\n"
            << "    class " << doc.class_name << "\n    {\n"
            << "    public:\n"
            << "        std::unique_ptr<natui::ui::node> root;\n\n";

        if (!sym.x_names.empty())
        {
            hpp << "        // Named elements (non-owning pointers into `root`)\n";
            for (const auto& name : sym.x_names)
            {
                hpp << "        natui::ui::node* " << name << "{nullptr};\n";
            }
            hpp << '\n';
        }

        if (!sym.events.empty())
        {
            hpp << "        // Event callbacks\n";
            for (const auto& ev : sym.events)
            {
                if (ev.id == core::event_id::text_changed)
                {
                    hpp << "        std::function<void(std::string_view, std::string_view)> on_" << ev.handler_name
                        << ";\n";
                }
                else if (ev.id == core::event_id::size_changed)
                {
                    hpp << "        std::function<void(natui::gfx::size)> on_" << ev.handler_name << ";\n";
                }
                else
                {
                    hpp << "        std::function<void()> on_" << ev.handler_name << ";\n";
                }
            }
            hpp << '\n';
        }

        hpp << "        void initialize_component(natui::ui::ui_context* ctx = nullptr);\n\n";

        for (const auto& tpl : doc.templates)
        {
            hpp << "        [[nodiscard]] std::unique_ptr<natui::ui::node> create_template_" << tpl.key
                << "(natui::ui::ui_context* ctx = nullptr) const;\n";
        }
        if (!doc.templates.empty())
        {
            hpp << '\n';
        }

        hpp << "        template <class ViewModel>\n"
            << "        void bind_view_model(const std::shared_ptr<ViewModel>& vm)\n"
            << "        {\n";
        if (sym.bindings.empty())
        {
            hpp << "            (void)vm;\n";
        }
        else
        {
            hpp << "            if (!vm)\n"
                << "            {\n"
                << "                return;\n"
                << "            }\n";
            for (const auto& b : sym.bindings)
            {
                const std::string snake = to_snake_case_identifier(b.path);
                const std::string exact = is_valid_cpp_identifier(b.path) ? b.path : snake;
                const std::string pid_expr = std::format("natui::core::prop_id::{}", core::describe(b.pid).cpp_name);
                hpp << "            if (" << b.target_slot << "U < binding_targets_.size() && binding_targets_["
                    << b.target_slot << "U] != nullptr)\n"
                    << "            {\n"
                    << "                auto entry = std::make_shared<natui::core::binding_entry>();\n"
                    << "                entry->target_prop = " << pid_expr << ";\n"
                    << "                entry->mode = " << b.mode << ";\n"
                    << "                entry->source_property_name = " << escape_cpp_string(b.path) << ";\n";
                if (!b.string_format.empty())
                {
                    hpp << "                entry->string_format = " << escape_cpp_string(b.string_format) << ";\n";
                }
                hpp << "                entry->source_vm = vm;\n"
                    << "                std::weak_ptr<ViewModel> wvm = vm;\n"
                    << "                entry->read_from_source = [wvm]() -> natui::core::prop_value {\n"
                    << "                    if (const auto locked = wvm.lock())\n"
                    << "                    {\n"
                    << "                        if constexpr (requires { locked->" << snake << "(); })\n"
                    << "                        {\n"
                    << "                            using val_t = std::decay_t<decltype(locked->" << snake
                    << "())>;\n"
                    << "                            if constexpr (std::is_integral_v<val_t> && !std::is_same_v<val_t, bool>)\n"
                    << "                            {\n"
                    << "                                return natui::core::prop_value{static_cast<std::int32_t>(locked->"
                    << snake << "())};\n"
                    << "                            }\n"
                    << "                            else\n"
                    << "                            {\n"
                    << "                                return natui::core::prop_value{locked->" << snake << "()};\n"
                    << "                            }\n"
                    << "                        }\n"
                    << "                        else if constexpr (requires { locked->" << exact << "(); })\n"
                    << "                        {\n"
                    << "                            return natui::core::prop_value{locked->" << exact << "()};\n"
                    << "                        }\n"
                    << "                    }\n"
                    << "                    return natui::core::prop_value{};\n"
                    << "                };\n"
                    << "                entry->write_to_source = [wvm](const natui::core::prop_value& pv) {\n"
                    << "                    if (const auto locked = wvm.lock())\n"
                    << "                    {\n"
                    << "                        if constexpr (requires { locked->set_" << snake
                    << "(std::declval<std::string>()); })\n"
                    << "                        {\n"
                    << "                            if (const auto* s = std::get_if<std::string>(&pv))\n"
                    << "                            {\n"
                    << "                                locked->set_" << snake << "(*s);\n"
                    << "                            }\n"
                    << "                        }\n"
                    << "                        else if constexpr (requires { locked->set_" << snake
                    << "(std::declval<std::int32_t>()); })\n"
                    << "                        {\n"
                    << "                            if (const auto* iv = std::get_if<std::int32_t>(&pv))\n"
                    << "                            {\n"
                    << "                                locked->set_" << snake << "(*iv);\n"
                    << "                            }\n"
                    << "                        }\n"
                    << "                    }\n"
                    << "                };\n"
                    << "                binding_targets_[" << b.target_slot << "U]->add_binding(std::move(entry));\n"
                    << "            }\n";
            }
        }
        hpp << "        }\n\n"
            << "    private:\n"
            << "        std::vector<natui::ui::node*> binding_targets_;\n"
            << "    };\n"
            << "} // namespace " << doc.cpp_namespace << "\n";

        std::ostringstream cpp;
        cpp << "// Auto-generated by natui-xamlc. Do not edit.\n"
            << "#include " << escape_cpp_string(header_include_name) << "\n\n"
            << "#include <string>\n"
            << "#include <utility>\n\n"
            << "#include \"natui/core/prop_value.hpp\"\n"
            << "#include \"natui/core/resource_dictionary.hpp\"\n"
            << "#include \"natui/core/schema.hpp\"\n"
            << "#include \"natui/core/style.hpp\"\n"
            << "#include \"natui/gfx/color.hpp\"\n\n"
            << "namespace " << doc.cpp_namespace << "\n{\n"
            << "    void " << doc.class_name << "::initialize_component(natui::ui::ui_context* ctx)\n"
            << "    {\n"
            << "        binding_targets_.clear();\n";
        int counter = 0;
        std::size_t binding_slot = 0;
        emit_element_builder(cpp, doc.root, "built_root", {}, counter, binding_slot, true);
        cpp << "        this->root = std::move(built_root);\n"
            << "    }\n";

        for (const auto& tpl : doc.templates)
        {
            cpp << "\n    std::unique_ptr<natui::ui::node> " << doc.class_name << "::create_template_" << tpl.key
                << "(natui::ui::ui_context* ctx) const\n"
                << "    {\n";
            int tpl_counter = 0;
            std::size_t dummy_slot = 0;
            emit_element_builder(cpp, tpl.root, "tpl_root", {}, tpl_counter, dummy_slot, false);
            cpp << "        return tpl_root;\n"
                << "    }\n";
        }
        cpp << "} // namespace " << doc.cpp_namespace << "\n";

        return {.hpp = hpp.str(), .cpp = cpp.str(), .error = {}};
    }
} // namespace natui::xamlc
