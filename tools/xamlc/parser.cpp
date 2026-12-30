#include "parser.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <fstream>
#include <iterator>
#include <pugixml.hpp>

#include "natui/core/charconv_sv.hpp"
#include "natui/core/utf8.hpp"
#include "natui/gfx/color.hpp"

namespace natui::xamlc
{
    namespace
    {
        constexpr std::array<std::string_view, 86> k_cpp_keywords = {
            "alignas",   "alignof",    "and",          "and_eq",     "asm",         "auto",
            "bitand",    "bitor",      "bool",         "break",      "case",        "catch",
            "char",      "char8_t",    "char16_t",     "char32_t",   "class",       "compl",
            "concept",   "const",      "consteval",    "constexpr",  "constinit",   "const_cast",
            "continue",  "co_await",   "co_return",    "co_yield",   "decltype",    "default",
            "delete",    "do",         "double",       "dynamic_cast", "else",      "enum",
            "explicit",  "export",     "extern",       "false",      "float",       "for",
            "friend",    "goto",       "if",           "inline",     "int",         "long",
            "mutable",   "namespace",  "new",          "noexcept",   "not",         "not_eq",
            "nullptr",   "operator",   "or",           "or_eq",      "private",     "protected",
            "public",    "register",   "reinterpret_cast", "requires", "return",    "short",
            "signed",    "sizeof",     "static",       "static_assert", "static_cast", "struct",
            "switch",    "template",   "this",         "thread_local", "throw",     "true",
            "try",       "typedef",    "typeid",       "typename",   "union",       "unsigned",
            "using",     "virtual",
        };

        constexpr std::array<std::string_view, 12> k_more_keywords = {
            "void", "volatile", "wchar_t", "while", "xor", "xor_eq",
            "override", "final", "import", "module", "NULL", "std",
        };

        [[nodiscard]] bool is_cpp_keyword(std::string_view s) noexcept
        {
            return std::ranges::any_of(k_cpp_keywords, [s](std::string_view kw) { return s == kw; }) ||
                   std::ranges::any_of(k_more_keywords, [s](std::string_view kw) { return s == kw; });
        }

        [[nodiscard]] std::string_view strip_xml_prefix(std::string_view s)
        {
            const std::size_t colon = s.find(':');
            return colon == std::string_view::npos ? s : s.substr(colon + 1);
        }

        [[nodiscard]] std::string_view trim_sv(std::string_view s) noexcept
        {
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front())) != 0)
            {
                s.remove_prefix(1);
            }
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())) != 0)
            {
                s.remove_suffix(1);
            }
            return s;
        }

        [[nodiscard]] bool parse_prop_literal(core::prop_val_kind kind, std::string_view raw, core::prop_value& out,
                                              std::string& err)
        {
            const std::string_view v = trim_sv(raw);
            switch (kind)
            {
                case core::prop_val_kind::none:
                    out = std::monostate{};
                    return true;
                case core::prop_val_kind::boolean:
                    if (v == "True" || v == "true")
                    {
                        out = true;
                        return true;
                    }
                    if (v == "False" || v == "false")
                    {
                        out = false;
                        return true;
                    }
                    err = "Invalid boolean literal: " + std::string(v);
                    return false;
                case core::prop_val_kind::integer:
                {
                    std::int32_t iv = 0;
                    if (!core::parse_exact_sv(v, iv))
                    {
                        err = "Invalid integer literal: " + std::string(v);
                        return false;
                    }
                    out = iv;
                    return true;
                }
                case core::prop_val_kind::floating:
                {
                    if (v == "Micro")
                    {
                        out = 12.0;
                        return true;
                    }
                    if (v == "Small" || v == "Default" || v == "Caption")
                    {
                        out = (v == "Caption") ? 12.0 : 14.0;
                        return true;
                    }
                    if (v == "Medium" || v == "Body" || v == "Header")
                    {
                        out = 17.0;
                        return true;
                    }
                    if (v == "Subtitle")
                    {
                        out = 20.0;
                        return true;
                    }
                    if (v == "Large")
                    {
                        out = 22.0;
                        return true;
                    }
                    if (v == "Title")
                    {
                        out = 28.0;
                        return true;
                    }
                    double dv = 0.0;
                    if (!core::parse_exact_sv(v, dv) || !std::isfinite(dv))
                    {
                        err = "Invalid finite floating-point literal: " + std::string(v);
                        return false;
                    }
                    out = dv;
                    return true;
                }
                case core::prop_val_kind::color:
                {
                    const auto c = gfx::color::try_parse(v);
                    if (!c.has_value())
                    {
                        err = "Invalid Color literal: " + std::string(v);
                        return false;
                    }
                    out = *c;
                    return true;
                }
                case core::prop_val_kind::thickness:
                {
                    const auto t = core::try_parse_thickness(v);
                    if (!t.has_value())
                    {
                        err = "Invalid Thickness literal: " + std::string(v);
                        return false;
                    }
                    out = *t;
                    return true;
                }
                case core::prop_val_kind::corner_radius:
                {
                    const auto cr = core::try_parse_corner_radius(v);
                    if (!cr.has_value())
                    {
                        err = "Invalid CornerRadius literal: " + std::string(v);
                        return false;
                    }
                    out = *cr;
                    return true;
                }
                case core::prop_val_kind::layout_options:
                {
                    const auto lo = core::try_parse_layout_options(v);
                    if (!lo.has_value())
                    {
                        err = "Invalid LayoutOptions literal: " + std::string(v);
                        return false;
                    }
                    out = *lo;
                    return true;
                }
                case core::prop_val_kind::grid_definitions:
                {
                    const auto gd = core::try_parse_grid_definitions(v);
                    if (!gd.has_value())
                    {
                        err = "Invalid Grid definitions literal: " + std::string(v);
                        return false;
                    }
                    out = *gd;
                    return true;
                }
                case core::prop_val_kind::text_alignment:
                    if (const auto ta = core::try_parse_text_alignment(v))
                    {
                        out = *ta;
                        return true;
                    }
                    err = "Invalid TextAlignment literal: " + std::string(v);
                    return false;
                case core::prop_val_kind::line_break_mode:
                    if (const auto lbm = core::try_parse_line_break_mode(v))
                    {
                        out = *lbm;
                        return true;
                    }
                    err = "Invalid LineBreakMode literal: " + std::string(v);
                    return false;
                case core::prop_val_kind::text_decorations:
                    if (const auto td = core::try_parse_text_decorations(v))
                    {
                        out = *td;
                        return true;
                    }
                    err = "Invalid TextDecorations literal: " + std::string(v);
                    return false;
                case core::prop_val_kind::layout_orientation:
                    if (const auto lo = core::try_parse_orientation(v))
                    {
                        out = *lo;
                        return true;
                    }
                    err = "Invalid Orientation literal: " + std::string(v);
                    return false;
                case core::prop_val_kind::flex_direction:
                    if (const auto fd = core::try_parse_flex_direction(v))
                    {
                        out = *fd;
                        return true;
                    }
                    err = "Invalid FlexLayout Direction literal: " + std::string(v);
                    return false;
                case core::prop_val_kind::flex_basis:
                    if (const auto fb = core::try_parse_flex_basis(v))
                    {
                        out = *fb;
                        return true;
                    }
                    err = "Invalid FlexLayout.Basis literal: " + std::string(v);
                    return false;
                case core::prop_val_kind::rect:
                    if (const auto r = core::try_parse_absolute_bounds(v))
                    {
                        out = *r;
                        return true;
                    }
                    err = "Invalid AbsoluteLayout.LayoutBounds literal: " + std::string(v);
                    return false;
                case core::prop_val_kind::absolute_flags:
                    if (const auto af = core::try_parse_absolute_flags(v))
                    {
                        out = *af;
                        return true;
                    }
                    err = "Invalid AbsoluteLayout.LayoutFlags literal: " + std::string(v);
                    return false;
                case core::prop_val_kind::double_list:
                    if (const auto dl = core::try_parse_double_list(v))
                    {
                        out = *dl;
                        return true;
                    }
                    err = "Invalid double list literal: " + std::string(v);
                    return false;
                case core::prop_val_kind::font_attributes:
                    if (const auto fa = core::try_parse_font_attributes(v))
                    {
                        out = *fa;
                        return true;
                    }
                    err = "Invalid FontAttributes literal: " + std::string(v);
                    return false;
                case core::prop_val_kind::keyboard:
                    if (v == "Default")
                    {
                        out = core::keyboard_kind::default_kb;
                        return true;
                    }
                    if (v == "Plain")
                    {
                        out = core::keyboard_kind::plain;
                        return true;
                    }
                    if (v == "Email")
                    {
                        out = core::keyboard_kind::email;
                        return true;
                    }
                    if (v == "Numeric")
                    {
                        out = core::keyboard_kind::numeric;
                        return true;
                    }
                    if (v == "Telephone")
                    {
                        out = core::keyboard_kind::telephone;
                        return true;
                    }
                    if (v == "Text")
                    {
                        out = core::keyboard_kind::text;
                        return true;
                    }
                    if (v == "Url")
                    {
                        out = core::keyboard_kind::url;
                        return true;
                    }
                    err = "Invalid Keyboard literal: " + std::string(v);
                    return false;
                case core::prop_val_kind::image_aspect:
                    if (const auto asp = core::try_parse_image_aspect(v))
                    {
                        out = *asp;
                        return true;
                    }
                    err = "Invalid Aspect literal: " + std::string(v);
                    return false;
                case core::prop_val_kind::editor_auto_size:
                    if (const auto eas = core::try_parse_editor_auto_size(v))
                    {
                        out = *eas;
                        return true;
                    }
                    err = "Invalid AutoSize literal: " + std::string(v);
                    return false;
                case core::prop_val_kind::clear_button_visibility:
                    if (const auto cbv = core::try_parse_clear_button_visibility(v))
                    {
                        out = *cbv;
                        return true;
                    }
                    err = "Invalid ClearButtonVisibility literal: " + std::string(v);
                    return false;
                case core::prop_val_kind::image_source:
                {
                    core::image_source_spec img{};
                    img.source = std::string(v);
                    out = std::move(img);
                    return true;
                }
                case core::prop_val_kind::fill_rule:
                    if (const auto fr = core::try_parse_fill_rule(v))
                    {
                        out = *fr;
                        return true;
                    }
                    err = "Invalid FillRule literal: " + std::string(v);
                    return false;
                case core::prop_val_kind::pen_line_join:
                    if (const auto lj = core::try_parse_pen_line_join(v))
                    {
                        out = *lj;
                        return true;
                    }
                    err = "Invalid StrokeLineJoin literal: " + std::string(v);
                    return false;
                case core::prop_val_kind::pen_line_cap:
                    if (const auto lc = core::try_parse_pen_line_cap(v))
                    {
                        out = *lc;
                        return true;
                    }
                    err = "Invalid StrokeLineCap literal: " + std::string(v);
                    return false;
                case core::prop_val_kind::stretch_mode:
                    if (const auto sm = core::try_parse_stretch_mode(v))
                    {
                        out = *sm;
                        return true;
                    }
                    err = "Invalid Stretch/Aspect literal: " + std::string(v);
                    return false;
                case core::prop_val_kind::indicator_shape:
                    if (const auto is = core::try_parse_indicator_shape(v))
                    {
                        out = *is;
                        return true;
                    }
                    err = "Invalid IndicatorsShape literal: " + std::string(v);
                    return false;
                case core::prop_val_kind::point_list:
                    if (const auto pl = core::try_parse_point_list(v))
                    {
                        out = *pl;
                        return true;
                    }
                    err = "Invalid Points literal: " + std::string(v);
                    return false;
                case core::prop_val_kind::geometry:
                    err = "Geometry property requires element syntax or {StaticResource}";
                    return false;
                case core::prop_val_kind::items_layout:
                    if (const auto il = core::try_parse_items_layout(v))
                    {
                        out = *il;
                        return true;
                    }
                    err = "Invalid ItemsLayout literal: " + std::string(v);
                    return false;
                case core::prop_val_kind::selection_mode:
                    if (const auto sm = core::try_parse_selection_mode(v))
                    {
                        out = *sm;
                        return true;
                    }
                    err = "Invalid SelectionMode literal: " + std::string(v);
                    return false;
                case core::prop_val_kind::item_sizing_strategy:
                    if (const auto is = core::try_parse_item_sizing_strategy(v))
                    {
                        out = *is;
                        return true;
                    }
                    err = "Invalid ItemSizingStrategy literal: " + std::string(v);
                    return false;
                case core::prop_val_kind::items_updating_scroll_mode:
                    if (const auto iusm = core::try_parse_items_updating_scroll_mode(v))
                    {
                        out = *iusm;
                        return true;
                    }
                    err = "Invalid ItemsUpdatingScrollMode literal: " + std::string(v);
                    return false;
                case core::prop_val_kind::collection_child_role:
                    if (const auto ccr = core::try_parse_collection_child_role(v))
                    {
                        out = *ccr;
                        return true;
                    }
                    err = "Invalid ChildRole literal: " + std::string(v);
                    return false;
                case core::prop_val_kind::string_list:
                case core::prop_val_kind::swipe_items:
                    err = "Collection property requires element syntax";
                    return false;
                case core::prop_val_kind::text:
                    if (!core::is_valid_utf8(raw) || core::contains_nul(raw))
                    {
                        err = "Invalid UTF-8 or NUL byte in text property";
                        return false;
                    }
                    out = std::string(raw);
                    return true;
                case core::prop_val_kind::paint:
                {
                    if (const auto c = gfx::color::try_parse(v))
                    {
                        out = gfx::paint{gfx::solid_paint{*c}};
                        return true;
                    }
                    err = "Invalid Paint/Brush literal: " + std::string(v);
                    return false;
                }
                case core::prop_val_kind::shadow:
                case core::prop_val_kind::formatted_text:
                    err = "Property requires element syntax";
                    return false;
                case core::prop_val_kind::command:
                case core::prop_val_kind::style_ref:
                    err = "Property requires markup extension (Binding/StaticResource)";
                    return false;
            }
            return false;
        }

        [[nodiscard]] bool parse_prop_assignment(core::prop_id pid, std::string_view raw_value,
                                                 compiled_prop_assign& out, std::string& err)
        {
            out.id = pid;
            const core::prop_val_kind kind = core::describe(pid).kind;
            // Text properties allow "{}" escaped literal or "{Binding ...}"/"{StaticResource ...}".
            const std::string_view trimmed = trim_sv(raw_value);
            if (!trimmed.starts_with('{'))
            {
                core::prop_value lit_val;
                if (!parse_prop_literal(kind, raw_value, lit_val, err))
                {
                    return false;
                }
                out.value = std::move(lit_val);
                if (pid == core::prop_id::font_size && trimmed == "Large")
                {
                    out.named_font_size = "large";
                }
                return true;
            }

            const markup_parse_result mp = parse_markup_value(trimmed);
            if (!mp.ok())
            {
                err = mp.error;
                return false;
            }
            if (mp.expr->kind == markup_kind::literal)
            {
                core::prop_value lit_val;
                if (!parse_prop_literal(kind, mp.expr->literal_text, lit_val, err))
                {
                    return false;
                }
                out.value = std::move(lit_val);
                if (pid == core::prop_id::font_size && trim_sv(mp.expr->literal_text) == "Large")
                {
                    out.named_font_size = "large";
                }
                return true;
            }
            out.value = mp.expr;
            return true;
        }

        [[nodiscard]] bool parse_brush_element(const pugi::xml_node el, gfx::paint& out, std::string& err)
        {
            const std::string_view tag = el.name();
            if (tag == "SolidColorBrush")
            {
                if (const pugi::xml_attribute cattr = el.attribute("Color"))
                {
                    const auto c = gfx::color::try_parse(cattr.value());
                    if (!c)
                    {
                        err = std::string("Invalid SolidColorBrush Color: ") + cattr.value();
                        return false;
                    }
                    out = gfx::solid_paint{*c};
                    return true;
                }
                out = gfx::solid_paint{gfx::color{0.0F, 0.0F, 0.0F, 0.0F}};
                return true;
            }
            if (tag == "LinearGradientBrush")
            {
                gfx::linear_gradient_paint lg;
                if (const pugi::xml_attribute sa = el.attribute("StartPoint"))
                {
                    const auto pt = core::try_parse_point(sa.value());
                    if (!pt)
                    {
                        err = std::string("Invalid LinearGradientBrush StartPoint: ") + sa.value();
                        return false;
                    }
                    lg.start = *pt;
                }
                if (const pugi::xml_attribute ea = el.attribute("EndPoint"))
                {
                    const auto pt = core::try_parse_point(ea.value());
                    if (!pt)
                    {
                        err = std::string("Invalid LinearGradientBrush EndPoint: ") + ea.value();
                        return false;
                    }
                    lg.end = *pt;
                }
                for (const pugi::xml_node gc : el.children())
                {
                    if (gc.type() != pugi::node_element || std::string_view{gc.name()} != "GradientStop")
                    {
                        continue;
                    }
                    gfx::gradient_stop stop;
                    if (const pugi::xml_attribute ca = gc.attribute("Color"))
                    {
                        const auto c = gfx::color::try_parse(ca.value());
                        if (!c)
                        {
                            err = std::string("Invalid GradientStop Color: ") + ca.value();
                            return false;
                        }
                        stop.value = *c;
                    }
                    if (const pugi::xml_attribute oa = gc.attribute("Offset"))
                    {
                        double ov = 0.0;
                        if (!core::parse_exact_sv(trim_sv(oa.value()), ov) || !std::isfinite(ov))
                        {
                            err = std::string("Invalid GradientStop Offset: ") + oa.value();
                            return false;
                        }
                        stop.offset = static_cast<float>(ov);
                    }
                    lg.stops.push_back(stop);
                }
                out = std::move(lg);
                return true;
            }
            if (tag == "RadialGradientBrush")
            {
                gfx::radial_gradient_paint rg;
                if (const pugi::xml_attribute ca = el.attribute("Center"))
                {
                    const auto pt = core::try_parse_point(ca.value());
                    if (!pt)
                    {
                        err = std::string("Invalid RadialGradientBrush Center: ") + ca.value();
                        return false;
                    }
                    rg.center = *pt;
                }
                if (const pugi::xml_attribute ra = el.attribute("Radius"))
                {
                    double rv = 0.5;
                    if (!core::parse_exact_sv(trim_sv(ra.value()), rv) || !std::isfinite(rv))
                    {
                        err = std::string("Invalid RadialGradientBrush Radius: ") + ra.value();
                        return false;
                    }
                    rg.radius = rv;
                }
                for (const pugi::xml_node gc : el.children())
                {
                    if (gc.type() != pugi::node_element || std::string_view{gc.name()} != "GradientStop")
                    {
                        continue;
                    }
                    gfx::gradient_stop stop;
                    if (const pugi::xml_attribute ca = gc.attribute("Color"))
                    {
                        const auto c = gfx::color::try_parse(ca.value());
                        if (!c)
                        {
                            err = std::string("Invalid GradientStop Color: ") + ca.value();
                            return false;
                        }
                        stop.value = *c;
                    }
                    if (const pugi::xml_attribute oa = gc.attribute("Offset"))
                    {
                        double ov = 0.0;
                        if (!core::parse_exact_sv(trim_sv(oa.value()), ov) || !std::isfinite(ov))
                        {
                            err = std::string("Invalid GradientStop Offset: ") + oa.value();
                            return false;
                        }
                        stop.offset = static_cast<float>(ov);
                    }
                    rg.stops.push_back(stop);
                }
                out = std::move(rg);
                return true;
            }
            err = "Unsupported Brush element: " + std::string(tag);
            return false;
        }

        [[nodiscard]] bool parse_shadow_element(const pugi::xml_node el, core::shadow_spec& out, std::string& err)
        {
            if (std::string_view{el.name()} != "Shadow")
            {
                err = std::string("Expected <Shadow>, found <") + el.name() + ">";
                return false;
            }
            out.enabled = true;
            if (const pugi::xml_attribute ba = el.attribute("Brush"))
            {
                const auto c = gfx::color::try_parse(ba.value());
                if (!c)
                {
                    err = std::string("Invalid Shadow Brush color: ") + ba.value();
                    return false;
                }
                out.brush = gfx::solid_paint{*c};
            }
            if (const pugi::xml_attribute oa = el.attribute("Offset"))
            {
                const auto pt = core::try_parse_point(oa.value());
                if (!pt)
                {
                    err = std::string("Invalid Shadow Offset: ") + oa.value();
                    return false;
                }
                out.offset = *pt;
            }
            if (const pugi::xml_attribute ra = el.attribute("Radius"))
            {
                double rv = 0.0;
                if (!core::parse_exact_sv(trim_sv(ra.value()), rv) || !std::isfinite(rv))
                {
                    err = std::string("Invalid Shadow Radius: ") + ra.value();
                    return false;
                }
                out.radius = rv;
            }
            if (const pugi::xml_attribute opa = el.attribute("Opacity"))
            {
                double op = 1.0;
                if (!core::parse_exact_sv(trim_sv(opa.value()), op) || !std::isfinite(op))
                {
                    err = std::string("Invalid Shadow Opacity: ") + opa.value();
                    return false;
                }
                out.opacity = op;
            }
            return true;
        }

        [[nodiscard]] bool parse_formatted_string(const pugi::xml_node el, core::formatted_text_spans& out,
                                                  std::string& err)
        {
            if (std::string_view{el.name()} != "FormattedString")
            {
                err = std::string("Expected <FormattedString>, found <") + el.name() + ">";
                return false;
            }
            for (const pugi::xml_node sc : el.children())
            {
                if (sc.type() != pugi::node_element || std::string_view{sc.name()} != "Span")
                {
                    continue;
                }
                core::text_span sp;
                if (const pugi::xml_attribute ta = sc.attribute("Text"))
                {
                    sp.text = ta.value();
                }
                else
                {
                    sp.text = sc.text().as_string();
                }
                if (const pugi::xml_attribute tca = sc.attribute("TextColor"))
                {
                    const auto c = gfx::color::try_parse(tca.value());
                    if (!c)
                    {
                        err = std::string("Invalid Span TextColor: ") + tca.value();
                        return false;
                    }
                    sp.text_color = *c;
                }
                if (const pugi::xml_attribute bca = sc.attribute("BackgroundColor"))
                {
                    const auto c = gfx::color::try_parse(bca.value());
                    if (!c)
                    {
                        err = std::string("Invalid Span BackgroundColor: ") + bca.value();
                        return false;
                    }
                    sp.background_color = *c;
                }
                if (const pugi::xml_attribute fsa = sc.attribute("FontSize"))
                {
                    double fs = -1.0;
                    if (!core::parse_exact_sv(trim_sv(fsa.value()), fs) || !std::isfinite(fs))
                    {
                        err = std::string("Invalid Span FontSize: ") + fsa.value();
                        return false;
                    }
                    sp.font_size = fs;
                }
                if (const pugi::xml_attribute faa = sc.attribute("FontAttributes"))
                {
                    const auto fa = core::try_parse_font_attributes(faa.value());
                    if (!fa)
                    {
                        err = std::string("Invalid Span FontAttributes: ") + faa.value();
                        return false;
                    }
                    sp.font_attrs = *fa;
                }
                if (const pugi::xml_attribute ffa = sc.attribute("FontFamily"))
                {
                    sp.font_family = ffa.value();
                }
                if (const pugi::xml_attribute csa = sc.attribute("CharacterSpacing"))
                {
                    double cs = 0.0;
                    if (!core::parse_exact_sv(trim_sv(csa.value()), cs) || !std::isfinite(cs))
                    {
                        err = std::string("Invalid Span CharacterSpacing: ") + csa.value();
                        return false;
                    }
                    sp.character_spacing = cs;
                }
                if (const pugi::xml_attribute tda = sc.attribute("TextDecorations"))
                {
                    const auto td = core::try_parse_text_decorations(tda.value());
                    if (!td)
                    {
                        err = std::string("Invalid Span TextDecorations: ") + tda.value();
                        return false;
                    }
                    sp.decorations = *td;
                }
                out.push_back(std::move(sp));
            }
            return true;
        }

        [[nodiscard]] bool parse_image_source_element(const pugi::xml_node el, core::image_source_spec& out,
                                                      std::string& err)
        {
            const std::string_view tag = el.name();
            if (tag == "FontImageSource")
            {
                out.is_font = true;
                if (const pugi::xml_attribute ga = el.attribute("Glyph"))
                {
                    out.font_glyph = ga.value();
                }
                if (const pugi::xml_attribute ffa = el.attribute("FontFamily"))
                {
                    out.font_family = ffa.value();
                }
                if (const pugi::xml_attribute sa = el.attribute("Size"))
                {
                    double sz = 20.0;
                    if (!core::parse_exact_sv(trim_sv(sa.value()), sz) || !std::isfinite(sz))
                    {
                        err = std::string("Invalid FontImageSource Size: ") + sa.value();
                        return false;
                    }
                    out.font_size = sz;
                }
                if (const pugi::xml_attribute ca = el.attribute("Color"))
                {
                    const auto c = gfx::color::try_parse(ca.value());
                    if (!c)
                    {
                        err = std::string("Invalid FontImageSource Color: ") + ca.value();
                        return false;
                    }
                    out.font_color = *c;
                }
                return true;
            }
            if (tag == "FileImageSource")
            {
                out.is_font = false;
                if (const pugi::xml_attribute fa = el.attribute("File"))
                {
                    out.source = fa.value();
                }
                return true;
            }
            if (tag == "UriImageSource")
            {
                out.is_font = false;
                if (const pugi::xml_attribute ua = el.attribute("Uri"))
                {
                    out.source = ua.value();
                }
                return true;
            }
            err = "Unsupported ImageSource element: " + std::string(tag);
            return false;
        }

        [[nodiscard]] bool parse_swipe_items_element(const pugi::xml_node el, core::swipe_item_list& out,
                                                     std::string& err)
        {
            for (const pugi::xml_node item : el.children())
            {
                if (item.type() != pugi::node_element)
                {
                    continue;
                }
                const std::string_view iname = item.name();
                if (iname == "SwipeItems")
                {
                    if (!parse_swipe_items_element(item, out, err))
                    {
                        return false;
                    }
                }
                else if (iname == "SwipeItem")
                {
                    core::swipe_item_spec sp;
                    if (const pugi::xml_attribute ta = item.attribute("Text"))
                    {
                        sp.text = ta.value();
                    }
                    if (const pugi::xml_attribute bca = item.attribute("BackgroundColor"))
                    {
                        const auto c = gfx::color::try_parse(bca.value());
                        if (!c)
                        {
                            err = std::string("Invalid SwipeItem BackgroundColor: ") + bca.value();
                            return false;
                        }
                        sp.background_color = *c;
                    }
                    if (const pugi::xml_attribute ia = item.attribute("IconImageSource"))
                    {
                        sp.icon_source = ia.value();
                    }
                    out.push_back(std::move(sp));
                }
            }
            return true;
        }

        [[nodiscard]] bool is_geometry_tag(std::string_view tag) noexcept
        {
            return tag == "EllipseGeometry" || tag == "RectangleGeometry" || tag == "RoundRectangleGeometry" ||
                   tag == "PathGeometry" || tag == "GeometryGroup" || tag == "RoundRectangle" || tag == "Ellipse" ||
                   tag == "Rectangle" || tag == "Polygon";
        }

        [[nodiscard]] bool parse_geometry_element(const pugi::xml_node el, core::geometry_ref& out, std::size_t depth,
                                                  std::string& err)
        {
            if (depth > k_max_xml_depth)
            {
                err = "Geometry exceeds maximum XML element depth";
                return false;
            }
            const std::string_view tag = el.name();
            auto spec = std::make_shared<core::geometry_spec>();

            if (tag == "EllipseGeometry" || tag == "Ellipse")
            {
                spec->kind = core::geometry_kind::ellipse;
                if (const pugi::xml_attribute ca = el.attribute("Center"))
                {
                    const auto pt = core::try_parse_point(ca.value());
                    if (!pt)
                    {
                        err = std::string("Invalid EllipseGeometry Center: ") + ca.value();
                        return false;
                    }
                    spec->center = *pt;
                }
                if (const pugi::xml_attribute rx = el.attribute("RadiusX"))
                {
                    if (!core::parse_exact_sv(trim_sv(rx.value()), spec->radius_x) || !std::isfinite(spec->radius_x))
                    {
                        err = std::string("Invalid EllipseGeometry RadiusX: ") + rx.value();
                        return false;
                    }
                }
                if (const pugi::xml_attribute ry = el.attribute("RadiusY"))
                {
                    if (!core::parse_exact_sv(trim_sv(ry.value()), spec->radius_y) || !std::isfinite(spec->radius_y))
                    {
                        err = std::string("Invalid EllipseGeometry RadiusY: ") + ry.value();
                        return false;
                    }
                }
                out.ptr = std::move(spec);
                return true;
            }
            if (tag == "RectangleGeometry" || tag == "Rectangle")
            {
                spec->kind = core::geometry_kind::rectangle;
                if (const pugi::xml_attribute ra = el.attribute("Rect"))
                {
                    const auto r = core::try_parse_absolute_bounds(ra.value());
                    if (!r)
                    {
                        err = std::string("Invalid RectangleGeometry Rect: ") + ra.value();
                        return false;
                    }
                    spec->rect = *r;
                }
                double rx = 0.0;
                double ry = 0.0;
                if (const pugi::xml_attribute rxa = el.attribute("RadiusX"))
                {
                    (void)core::parse_exact_sv(trim_sv(rxa.value()), rx);
                }
                if (const pugi::xml_attribute rya = el.attribute("RadiusY"))
                {
                    (void)core::parse_exact_sv(trim_sv(rya.value()), ry);
                }
                if (rx > 0.0 || ry > 0.0)
                {
                    spec->kind = core::geometry_kind::round_rectangle;
                    spec->corner_radius = gfx::corner_radius{std::max(rx, ry)};
                }
                out.ptr = std::move(spec);
                return true;
            }
            if (tag == "RoundRectangleGeometry" || tag == "RoundRectangle")
            {
                spec->kind = core::geometry_kind::round_rectangle;
                if (const pugi::xml_attribute ra = el.attribute("Rect"))
                {
                    const auto r = core::try_parse_absolute_bounds(ra.value());
                    if (!r)
                    {
                        err = std::string("Invalid RoundRectangleGeometry Rect: ") + ra.value();
                        return false;
                    }
                    spec->rect = *r;
                }
                if (const pugi::xml_attribute cra = el.attribute("CornerRadius"))
                {
                    const auto cr = core::try_parse_corner_radius(cra.value());
                    if (!cr)
                    {
                        err = std::string("Invalid RoundRectangle CornerRadius: ") + cra.value();
                        return false;
                    }
                    spec->corner_radius = *cr;
                }
                out.ptr = std::move(spec);
                return true;
            }
            if (tag == "Polygon")
            {
                spec->kind = core::geometry_kind::polygon;
                if (const pugi::xml_attribute pa = el.attribute("Points"))
                {
                    const auto pl = core::try_parse_point_list(pa.value());
                    if (!pl)
                    {
                        err = std::string("Invalid Polygon Points: ") + pa.value();
                        return false;
                    }
                    spec->points = *pl;
                }
                if (const pugi::xml_attribute fra = el.attribute("FillRule"))
                {
                    if (const auto fr = core::try_parse_fill_rule(fra.value()))
                    {
                        spec->rule = *fr;
                    }
                }
                if (const pugi::xml_attribute sta = el.attribute("StrokeThickness"))
                {
                    double st = 0.0;
                    if (!core::parse_exact_sv(sta.value(), st) || !std::isfinite(st) || st < 0.0)
                    {
                        err = std::string("Invalid Polygon StrokeThickness: ") + sta.value();
                        return false;
                    }
                    spec->stroke_thickness = st;
                }
                out.ptr = std::move(spec);
                return true;
            }
            if (tag == "PathGeometry")
            {
                spec->kind = core::geometry_kind::path_data;
                if (const pugi::xml_attribute fa = el.attribute("Figures"))
                {
                    spec->path_data = fa.value();
                }
                else
                {
                    std::string d;
                    auto parse_figure = [&](const pugi::xml_node fig) -> bool {
                        if (const pugi::xml_attribute sp = fig.attribute("StartPoint"))
                        {
                            const auto pt = core::try_parse_point(sp.value());
                            if (!pt)
                            {
                                err = std::string("Invalid PathFigure StartPoint: ") + sp.value();
                                return false;
                            }
                            d.append("M ").append(std::to_string(pt->x)).append(" ").append(std::to_string(pt->y)).push_back(' ');
                        }
                        for (const pugi::xml_node seg : fig.children())
                        {
                            if (seg.type() != pugi::node_element)
                            {
                                continue;
                            }
                            if (std::string_view{seg.name()} == "LineSegment")
                            {
                                if (const pugi::xml_attribute pa = seg.attribute("Point"))
                                {
                                    const auto pt = core::try_parse_point(pa.value());
                                    if (!pt)
                                    {
                                        err = std::string("Invalid LineSegment Point: ") + pa.value();
                                        return false;
                                    }
                                    d.append("L ").append(std::to_string(pt->x)).append(" ").append(std::to_string(pt->y)).push_back(' ');
                                }
                            }
                        }
                        d.append("Z ");
                        return true;
                    };
                    for (const pugi::xml_node ch : el.children())
                    {
                        if (ch.type() != pugi::node_element)
                        {
                            continue;
                        }
                        const std::string_view cn = ch.name();
                        if (cn == "PathGeometry.Figures")
                        {
                            for (const pugi::xml_node fc : ch.children())
                            {
                                if (fc.type() == pugi::node_element && std::string_view{fc.name()} == "PathFigure")
                                {
                                    if (!parse_figure(fc))
                                    {
                                        return false;
                                    }
                                }
                            }
                        }
                        else if (cn == "PathFigure")
                        {
                            if (!parse_figure(ch))
                            {
                                return false;
                            }
                        }
                    }
                    spec->path_data = std::move(d);
                }
                if (const pugi::xml_attribute fra = el.attribute("FillRule"))
                {
                    if (const auto fr = core::try_parse_fill_rule(fra.value()))
                    {
                        spec->rule = *fr;
                    }
                }
                out.ptr = std::move(spec);
                return true;
            }
            if (tag == "GeometryGroup")
            {
                spec->kind = core::geometry_kind::group;
                if (const pugi::xml_attribute fra = el.attribute("FillRule"))
                {
                    const auto fr = core::try_parse_fill_rule(fra.value());
                    if (!fr)
                    {
                        err = std::string("Invalid GeometryGroup FillRule: ") + fra.value();
                        return false;
                    }
                    spec->rule = *fr;
                }
                for (const pugi::xml_node ch : el.children())
                {
                    if (ch.type() != pugi::node_element)
                    {
                        continue;
                    }
                    core::geometry_ref sub;
                    if (!parse_geometry_element(ch, sub, depth + 1, err))
                    {
                        return false;
                    }
                    spec->children.push_back(std::move(sub));
                }
                out.ptr = std::move(spec);
                return true;
            }
            err = "Unsupported geometry element: " + std::string(tag);
            return false;
        }

        void substitute_content_presenter(element_ast& node, const std::vector<element_ast>& replacement)
        {
            for (std::size_t i = 0; i < node.children.size();)
            {
                if (node.children[i].kind == core::control_kind::content_presenter)
                {
                    node.children.erase(node.children.begin() + static_cast<std::ptrdiff_t>(i));
                    node.children.insert(node.children.begin() + static_cast<std::ptrdiff_t>(i),
                                         replacement.begin(), replacement.end());
                    i += replacement.size();
                }
                else
                {
                    substitute_content_presenter(node.children[i], replacement);
                    ++i;
                }
            }
        }

        [[nodiscard]] bool parse_resource_dict(pugi::xml_node dict_node, resource_dict_ast& out,
                                               std::vector<template_def>& templates, std::size_t depth,
                                               std::string& err);

        [[nodiscard]] bool parse_element(pugi::xml_node xml_el, element_ast& out,
                                         std::vector<template_def>& templates, std::size_t depth, std::string& err);

        [[nodiscard]] bool parse_style(const pugi::xml_node st_node, style_def& out, std::string& err)
        {
            if (const pugi::xml_attribute key_attr = st_node.attribute("x:Key"))
            {
                out.key = key_attr.value();
            }
            const pugi::xml_attribute tt_attr = st_node.attribute("TargetType");
            if (!tt_attr)
            {
                err = "<Style> requires TargetType attribute";
                return false;
            }
            out.target_type = tt_attr.value();
            if (!core::find_control_by_xaml(out.target_type).has_value())
            {
                err = "Unknown Style TargetType: " + out.target_type;
                return false;
            }
            if (const pugi::xml_attribute bo_attr = st_node.attribute("BasedOn"))
            {
                const markup_parse_result bo = parse_markup_value(bo_attr.value());
                if (!bo.ok() || bo.expr->kind != markup_kind::static_resource || bo.expr->positional_arg.empty())
                {
                    err = "Style BasedOn must be {StaticResource <Key>}";
                    return false;
                }
                out.based_on_key = bo.expr->positional_arg;
            }

            for (const pugi::xml_node child : st_node.children())
            {
                if (child.type() != pugi::node_element)
                {
                    continue;
                }
                const std::string_view cname = child.name();
                if (cname != "Setter")
                {
                    err = "Unsupported child element inside <Style>: " + std::string(cname);
                    return false;
                }
                const pugi::xml_attribute prop_attr = child.attribute("Property");
                if (!prop_attr)
                {
                    err = "<Setter> requires Property attribute";
                    return false;
                }
                const auto pid = core::find_prop_by_xaml(prop_attr.value());
                if (!pid.has_value())
                {
                    err = std::string("Unknown Setter Property: ") + prop_attr.value();
                    return false;
                }

                std::string raw_val;
                bool has_val = false;
                if (const pugi::xml_attribute val_attr = child.attribute("Value"))
                {
                    raw_val = val_attr.value();
                    has_val = true;
                }
                else
                {
                    for (const pugi::xml_node sv_child : child.children())
                    {
                        if (sv_child.type() == pugi::node_element && std::string_view{sv_child.name()} == "Setter.Value")
                        {
                            raw_val = trim_sv(sv_child.text().as_string());
                            has_val = true;
                        }
                    }
                }
                if (!has_val)
                {
                    err = std::string("<Setter> for ") + prop_attr.value() + " is missing Value";
                    return false;
                }
                compiled_prop_assign assign;
                if (!parse_prop_assignment(*pid, raw_val, assign, err))
                {
                    return false;
                }
                out.setters.push_back(std::move(assign));
            }
            return true;
        }

        [[nodiscard]] bool parse_resource_dict(const pugi::xml_node dict_node, resource_dict_ast& out,
                                               std::vector<template_def>& templates, std::size_t depth,
                                               std::string& err)
        {
            if (depth > k_max_xml_depth)
            {
                err = "XAML exceeds maximum XML element depth (128)";
                return false;
            }
            for (const pugi::xml_node child : dict_node.children())
            {
                if (child.type() != pugi::node_element)
                {
                    continue;
                }
                const std::string_view tag = child.name();
                if (tag == "ResourceDictionary")
                {
                    if (!parse_resource_dict(child, out, templates, depth + 1, err))
                    {
                        return false;
                    }
                }
                else if (tag == "ResourceDictionary.MergedDictionaries")
                {
                    for (const pugi::xml_node md : child.children())
                    {
                        if (md.type() == pugi::node_element)
                        {
                            if (!parse_resource_dict(md, out, templates, depth + 2, err))
                            {
                                return false;
                            }
                        }
                    }
                }
                else if (tag == "Style")
                {
                    style_def st;
                    if (!parse_style(child, st, err))
                    {
                        return false;
                    }
                    out.styles.push_back(std::move(st));
                }
                else if (tag == "DataTemplate" || tag == "ControlTemplate")
                {
                    const pugi::xml_attribute key_attr = child.attribute("x:Key");
                    if (!key_attr || std::string_view{key_attr.value()}.empty())
                    {
                        err = std::string("<") + std::string(tag) + "> inside Resources requires x:Key";
                        return false;
                    }
                    if (!is_valid_cpp_identifier(key_attr.value()))
                    {
                        err = std::string("Invalid template x:Key identifier: ") + key_attr.value();
                        return false;
                    }
                    pugi::xml_node tpl_root;
                    for (const pugi::xml_node tc : child.children())
                    {
                        if (tc.type() == pugi::node_element)
                        {
                            tpl_root = tc;
                            break;
                        }
                    }
                    if (!tpl_root)
                    {
                        err = std::string("<") + std::string(tag) + "> must contain a single root element";
                        return false;
                    }
                    template_def tdef;
                    tdef.key = key_attr.value();
                    tdef.is_control_template = (tag == "ControlTemplate");
                    if (!parse_element(tpl_root, tdef.root, templates, depth + 2, err))
                    {
                        return false;
                    }
                    templates.push_back(std::move(tdef));
                }
                else if (tag == "SolidColorBrush")
                {
                    const pugi::xml_attribute key_attr = child.attribute("x:Key");
                    if (!key_attr || std::string_view{key_attr.value()}.empty())
                    {
                        err = "Resource entry requires x:Key";
                        return false;
                    }
                    gfx::paint pt;
                    if (!parse_brush_element(child, pt, err))
                    {
                        return false;
                    }
                    resource_value_def rval;
                    rval.key = key_attr.value();
                    rval.value = core::prop_value{std::move(pt)};
                    out.values.push_back(std::move(rval));
                }
                else if (tag == "Color" || tag == "x:Double" || tag == "x:String" || tag == "Thickness" ||
                         tag == "x:Boolean" || tag == "x:Int32")
                {
                    const pugi::xml_attribute key_attr = child.attribute("x:Key");
                    if (!key_attr || std::string_view{key_attr.value()}.empty())
                    {
                        err = "Resource entry requires x:Key";
                        return false;
                    }
                    const std::string_view txt = trim_sv(child.text().as_string());
                    resource_value_def rval;
                    rval.key = key_attr.value();
                    core::prop_val_kind k = core::prop_val_kind::text;
                    if (tag == "Color")
                    {
                        k = core::prop_val_kind::color;
                    }
                    else if (tag == "x:Double")
                    {
                        k = core::prop_val_kind::floating;
                    }
                    else if (tag == "Thickness")
                    {
                        k = core::prop_val_kind::thickness;
                    }
                    else if (tag == "x:Boolean")
                    {
                        k = core::prop_val_kind::boolean;
                    }
                    else if (tag == "x:Int32")
                    {
                        k = core::prop_val_kind::integer;
                    }
                    core::prop_value pv;
                    if (!parse_prop_literal(k, txt, pv, err))
                    {
                        return false;
                    }
                    rval.value = std::move(pv);
                    out.values.push_back(std::move(rval));
                }
                else if (tag.ends_with("Converter") && !child.attribute("x:Key").empty())
                {
                    continue;
                }
                else if (is_geometry_tag(tag) && !child.attribute("x:Key").empty())
                {
                    const pugi::xml_attribute key_attr = child.attribute("x:Key");
                    core::geometry_ref gref;
                    if (!parse_geometry_element(child, gref, depth + 1, err))
                    {
                        return false;
                    }
                    resource_value_def rval;
                    rval.key = key_attr.value();
                    rval.value = core::prop_value{std::move(gref)};
                    out.values.push_back(std::move(rval));
                }
                else
                {
                    err = "Unsupported resource dictionary tag: " + std::string(tag);
                    return false;
                }
            }
            return true;
        }

        [[nodiscard]] bool parse_element(const pugi::xml_node xml_el, element_ast& out,
                                         std::vector<template_def>& templates, std::size_t depth, std::string& err)
        {
            if (depth > k_max_xml_depth)
            {
                err = "XAML exceeds maximum XML element depth (128)";
                return false;
            }
            const std::string_view tag = xml_el.name();
            if (tag == "TitleBar")
            {
                out.kind = core::control_kind::grid;
                auto add_prop = [&](core::prop_id pid, std::string_view val, std::vector<compiled_prop_assign>& dst)
                    -> bool {
                    compiled_prop_assign assign;
                    if (!parse_prop_assignment(pid, val, assign, err))
                    {
                        return false;
                    }
                    dst.push_back(std::move(assign));
                    return true;
                };
                if (!add_prop(core::prop_id::column_definitions, "Auto,Auto,Auto,Auto,*,Auto", out.props) ||
                    !add_prop(core::prop_id::is_title_bar, "true", out.props))
                {
                    return false;
                }
                std::string tb_title;
                std::string tb_subtitle;
                std::string tb_fg;
                for (const pugi::xml_attribute attr : xml_el.attributes())
                {
                    const std::string_view aname = attr.name();
                    const std::string_view aval = attr.value();
                    if (aname == "xmlns" || aname.starts_with("xmlns:") || aname == "x:Class" ||
                        aname == "SafeAreaEdges")
                    {
                        continue;
                    }
                    if (aname == "x:Name")
                    {
                        if (!is_valid_cpp_identifier(aval))
                        {
                            err = "Invalid x:Name C++ identifier: " + std::string(aval);
                            return false;
                        }
                        out.x_name = std::string(aval);
                        continue;
                    }
                    if (aname == "Title")
                    {
                        tb_title = std::string(aval);
                        continue;
                    }
                    if (aname == "Subtitle")
                    {
                        tb_subtitle = std::string(aval);
                        continue;
                    }
                    if (aname == "ForegroundColor")
                    {
                        tb_fg = std::string(aval);
                        continue;
                    }
                    const auto pid = core::find_prop_by_xaml(aname);
                    if (!pid.has_value())
                    {
                        err = "Unknown XAML property '" + std::string(aname) + "' on <TitleBar>";
                        return false;
                    }
                    if ((core::describe(*pid).flags & core::k_flag_read_only) != 0U)
                    {
                        err = "Cannot assign read-only XAML property: " + std::string(aname);
                        return false;
                    }
                    if (!add_prop(*pid, aval, out.props))
                    {
                        return false;
                    }
                }
                for (const pugi::xml_node child : xml_el.children())
                {
                    if (child.type() != pugi::node_element)
                    {
                        continue;
                    }
                    const std::string_view cname = child.name();
                    const std::string_view prefix = "TitleBar.";
                    if (!cname.starts_with(prefix))
                    {
                        err = "Unexpected child element <" + std::string(cname) + "> inside <TitleBar>";
                        return false;
                    }
                    const std::string_view prop = cname.substr(prefix.size());
                    const auto slot_col = [&]() -> std::optional<std::string_view> {
                        if (prop == "LeadingContent")
                        {
                            return "0";
                        }
                        if (prop == "Icon")
                        {
                            return "1";
                        }
                        if (prop == "Content")
                        {
                            return "4";
                        }
                        if (prop == "TrailingContent")
                        {
                            return "5";
                        }
                        return std::nullopt;
                    }();
                    if (slot_col.has_value())
                    {
                        for (const pugi::xml_node sc : child.children())
                        {
                            if (sc.type() != pugi::node_element)
                            {
                                continue;
                            }
                            element_ast sub;
                            if (!parse_element(sc, sub, templates, depth + 1, err))
                            {
                                return false;
                            }
                            if (!add_prop(core::prop_id::grid_column, *slot_col, sub.props))
                            {
                                return false;
                            }
                            out.children.push_back(std::move(sub));
                        }
                    }
                    else if (prop == "Title")
                    {
                        tb_title = std::string(trim_sv(child.text().as_string()));
                    }
                    else if (prop == "Subtitle")
                    {
                        tb_subtitle = std::string(trim_sv(child.text().as_string()));
                    }
                    else if (prop == "ForegroundColor")
                    {
                        tb_fg = std::string(trim_sv(child.text().as_string()));
                    }
                    else
                    {
                        const auto pid = core::find_prop_by_xaml(prop);
                        if (!pid.has_value())
                        {
                            err = "Unknown property element <" + std::string(cname) + ">";
                            return false;
                        }
                        if (!add_prop(*pid, trim_sv(child.text().as_string()), out.props))
                        {
                            return false;
                        }
                    }
                }
                auto add_label_slot = [&](std::string_view col, std::string_view txt, std::string_view margin_str,
                                          std::optional<std::string_view> opacity_str) -> bool {
                    element_ast lbl;
                    lbl.kind = core::control_kind::label;
                    if (!add_prop(core::prop_id::grid_column, col, lbl.props) ||
                        !add_prop(core::prop_id::text, txt, lbl.props) ||
                        !add_prop(core::prop_id::font_size, "12", lbl.props) ||
                        !add_prop(core::prop_id::margin, margin_str, lbl.props) ||
                        !add_prop(core::prop_id::horizontal_options, "Start", lbl.props) ||
                        !add_prop(core::prop_id::vertical_options, "Center", lbl.props) ||
                        !add_prop(core::prop_id::line_break_mode_prop, "NoWrap", lbl.props))
                    {
                        return false;
                    }
                    if (opacity_str.has_value() && !add_prop(core::prop_id::opacity, *opacity_str, lbl.props))
                    {
                        return false;
                    }
                    if (!tb_fg.empty() && !add_prop(core::prop_id::text_color, tb_fg, lbl.props))
                    {
                        return false;
                    }
                    out.children.push_back(std::move(lbl));
                    return true;
                };
                if (!tb_title.empty() && !add_label_slot("2", tb_title, "16,0,16,0", std::nullopt))
                {
                    return false;
                }
                if (!tb_subtitle.empty() && !add_label_slot("3", tb_subtitle, "0,0,16,0", "0.7"))
                {
                    return false;
                }
                return true;
            }
            const auto kind = core::find_control_by_xaml(tag);
            if (!kind.has_value())
            {
                err = "Unknown XAML control element: " + std::string(tag);
                return false;
            }
            out.kind = *kind;

            for (const pugi::xml_attribute attr : xml_el.attributes())
            {
                const std::string_view aname = attr.name();
                const std::string_view aval = attr.value();
                if (aname == "xmlns" || aname.starts_with("xmlns:"))
                {
                    continue;
                }
                if (aname == "x:Class" || aname == "SafeAreaEdges" ||
                    aname == "HorizontalScrollBarVisibility" || aname == "VerticalScrollBarVisibility")
                {
                    continue;
                }
                if (aname == "x:Name")
                {
                    if (!is_valid_cpp_identifier(aval))
                    {
                        err = "Invalid x:Name C++ identifier: " + std::string(aval);
                        return false;
                    }
                    out.x_name = std::string(aval);
                    continue;
                }
                if (aname == "x:DataType")
                {
                    if (!is_valid_cpp_namespace(aval))
                    {
                        err = "Invalid x:DataType identifier: " + std::string(aval);
                        return false;
                    }
                    out.x_data_type = std::string(aval);
                    continue;
                }
                if (aname == "x:TypeArguments")
                {
                    if (!is_valid_type_arguments(aval))
                    {
                        err = "Malformed or unbalanced x:TypeArguments: " + std::string(aval);
                        return false;
                    }
                    continue;
                }
                if (const auto ev = core::find_event_by_xaml(aname))
                {
                    if (!is_valid_cpp_identifier(aval))
                    {
                        err = "Invalid event handler identifier: " + std::string(aval);
                        return false;
                    }
                    out.events.push_back(compiled_event_hook{.id = *ev, .handler_name = std::string(aval)});
                    continue;
                }
                const bool is_shape = (out.kind == core::control_kind::ellipse ||
                                       out.kind == core::control_kind::rectangle ||
                                       out.kind == core::control_kind::line ||
                                       out.kind == core::control_kind::polygon ||
                                       out.kind == core::control_kind::polyline ||
                                       out.kind == core::control_kind::path_shape);
                const std::optional<core::prop_id> pid =
                    (is_shape && aname == "Aspect") ? std::optional<core::prop_id>{core::prop_id::shape_aspect}
                                                    : core::find_prop_by_xaml(aname);
                if (!pid.has_value())
                {
                    err = "Unknown XAML property '" + std::string(aname) + "' on <" + std::string(tag) + ">";
                    return false;
                }
                if ((core::describe(*pid).flags & core::k_flag_read_only) != 0U)
                {
                    err = "Cannot assign read-only XAML property: " + std::string(aname);
                    return false;
                }
                compiled_prop_assign assign;
                if (!parse_prop_assignment(*pid, aval, assign, err))
                {
                    return false;
                }
                out.props.push_back(std::move(assign));
            }

            std::optional<element_ast> inline_control_template;
            // Element children & property-element tags (<Grid.RowDefinitions>, <ContentPage.Resources>, etc.)
            for (const pugi::xml_node child : xml_el.children())
            {
                if (child.type() != pugi::node_element)
                {
                    continue;
                }
                const std::string_view cname = child.name();
                if (const std::size_t dot = cname.find('.'); dot != std::string_view::npos)
                {
                    const std::string_view owner = cname.substr(0, dot);
                    const std::string_view prop = cname.substr(dot + 1);
                    if (owner == "FlyoutBase")
                    {
                        continue;
                    }
                    if (owner != tag)
                    {
                        err = "Mismatched property-element owner: " + std::string(cname);
                        return false;
                    }
                    if (prop == "GestureRecognizers" || prop == "MenuBarItems" || prop == "ToolbarItems")
                    {
                        continue;
                    }
                    if (prop == "Resources")
                    {
                        if (!parse_resource_dict(child, out.resources, templates, depth + 1, err))
                        {
                            return false;
                        }
                    }
                    else if (prop == "Content" || prop == "Children")
                    {
                        std::size_t added_children = 0;
                        for (const pugi::xml_node gc : child.children())
                        {
                            if (gc.type() == pugi::node_element)
                            {
                                element_ast sub;
                                if (!parse_element(gc, sub, templates, depth + 1, err))
                                {
                                    return false;
                                }
                                out.children.push_back(std::move(sub));
                                ++added_children;
                            }
                        }
                        if (prop == "Content" && added_children == 0 &&
                            out.kind == core::control_kind::radio_button)
                        {
                            const std::string_view ctxt = trim_sv(child.text().as_string());
                            if (!ctxt.empty())
                            {
                                out.props.push_back(compiled_prop_assign{
                                    .id = core::prop_id::content_text, .value = core::prop_value{std::string(ctxt)}});
                            }
                        }
                    }
                    else if (prop == "RowDefinitions" || prop == "ColumnDefinitions")
                    {
                        core::grid_length_list defs;
                        for (const pugi::xml_node dc : child.children())
                        {
                            if (dc.type() != pugi::node_element)
                            {
                                continue;
                            }
                            const std::string_view dname = dc.name();
                            if ((prop == "RowDefinitions" && dname != "RowDefinition") ||
                                (prop == "ColumnDefinitions" && dname != "ColumnDefinition"))
                            {
                                err = "Unexpected definition element: " + std::string(dname);
                                return false;
                            }
                            const char* const attr_name = (prop == "RowDefinitions") ? "Height" : "Width";
                            const pugi::xml_attribute len_attr = dc.attribute(attr_name);
                            const std::string_view len_str =
                                !len_attr.empty() ? std::string_view{len_attr.value()} : std::string_view{"*"};
                            const auto parsed = core::try_parse_grid_definitions(len_str);
                            if (!parsed.has_value() || parsed->size() != 1)
                            {
                                err = "Invalid Row/ColumnDefinition length: " + std::string(len_str);
                                return false;
                            }
                            defs.push_back((*parsed)[0]);
                        }
                        const core::prop_id pid = (prop == "RowDefinitions") ? core::prop_id::row_definitions
                                                                             : core::prop_id::column_definitions;
                        out.props.push_back(compiled_prop_assign{.id = pid, .value = core::prop_value{std::move(defs)}});
                    }
                    else if (prop == "StrokeShape" || prop == "Clip")
                    {
                        const core::prop_id target_pid =
                            (prop == "StrokeShape") ? core::prop_id::stroke_shape : core::prop_id::clip;
                        for (const pugi::xml_node sc : child.children())
                        {
                            if (sc.type() != pugi::node_element)
                            {
                                continue;
                            }
                            const std::string_view sname = sc.name();
                            if (prop == "StrokeShape" && sname == "RoundRectangle")
                            {
                                if (const pugi::xml_attribute cra = sc.attribute("CornerRadius"))
                                {
                                    compiled_prop_assign assign;
                                    if (!parse_prop_assignment(core::prop_id::corner_radius, cra.value(), assign, err))
                                    {
                                        return false;
                                    }
                                    out.props.push_back(std::move(assign));
                                }
                            }
                            core::geometry_ref gref;
                            if (!parse_geometry_element(sc, gref, depth + 2, err))
                            {
                                return false;
                            }
                            out.props.push_back(
                                compiled_prop_assign{.id = target_pid, .value = core::prop_value{std::move(gref)}});
                            break;
                        }
                    }
                    else if (prop == "Data" && out.kind == core::control_kind::path_shape)
                    {
                        for (const pugi::xml_node sc : child.children())
                        {
                            if (sc.type() != pugi::node_element)
                            {
                                continue;
                            }
                            core::geometry_ref gref;
                            if (!parse_geometry_element(sc, gref, depth + 2, err))
                            {
                                return false;
                            }
                            if (gref.ptr != nullptr)
                            {
                                out.props.push_back(
                                    compiled_prop_assign{.id = core::prop_id::path_data,
                                                         .value = core::prop_value{gref.ptr->path_data}});
                            }
                            break;
                        }
                    }
                    else if (prop == "RenderTransform")
                    {
                        for (const pugi::xml_node rc : child.children())
                        {
                            if (rc.type() == pugi::node_element && std::string_view{rc.name()} == "RotateTransform")
                            {
                                if (const pugi::xml_attribute aa = rc.attribute("Angle"))
                                {
                                    compiled_prop_assign assign;
                                    const core::prop_id target_rot =
                                        (out.kind == core::control_kind::path_shape)
                                            ? core::prop_id::path_render_rotation
                                            : core::prop_id::rotation;
                                    if (!parse_prop_assignment(target_rot, aa.value(), assign, err))
                                    {
                                        return false;
                                    }
                                    out.props.push_back(std::move(assign));
                                }
                            }
                        }
                    }
                    else if (prop == "ControlTemplate")
                    {
                        for (const pugi::xml_node ctc : child.children())
                        {
                            if (ctc.type() == pugi::node_element && std::string_view{ctc.name()} == "ControlTemplate")
                            {
                                for (const pugi::xml_node tc : ctc.children())
                                {
                                    if (tc.type() == pugi::node_element)
                                    {
                                        element_ast tpl_root;
                                        if (!parse_element(tc, tpl_root, templates, depth + 2, err))
                                        {
                                            return false;
                                        }
                                        inline_control_template = std::move(tpl_root);
                                        break;
                                    }
                                }
                                break;
                            }
                        }
                    }
                    else if (prop == "FormattedText")
                    {
                        core::formatted_text_spans spans;
                        for (const pugi::xml_node fc : child.children())
                        {
                            if (fc.type() == pugi::node_element)
                            {
                                if (!parse_formatted_string(fc, spans, err))
                                {
                                    return false;
                                }
                                break;
                            }
                        }
                        out.props.push_back(
                            compiled_prop_assign{.id = core::prop_id::formatted_text,
                                                 .value = core::prop_value{std::move(spans)}});
                    }
                    else if (prop == "Shadow")
                    {
                        core::shadow_spec sh;
                        for (const pugi::xml_node sc : child.children())
                        {
                            if (sc.type() == pugi::node_element)
                            {
                                if (!parse_shadow_element(sc, sh, err))
                                {
                                    return false;
                                }
                                break;
                            }
                        }
                        out.props.push_back(
                            compiled_prop_assign{.id = core::prop_id::shadow, .value = core::prop_value{std::move(sh)}});
                    }
                    else if (prop == "Items" || prop == "ItemsSource" || prop == "SelectedItems")
                    {
                        core::string_list sl;
                        auto collect_strings = [&](auto&& self, pugi::xml_node parent) -> void {
                            for (const pugi::xml_node ic : parent.children())
                            {
                                if (ic.type() != pugi::node_element)
                                {
                                    continue;
                                }
                                const std::string_view iname = ic.name();
                                if (iname == "x:Array")
                                {
                                    self(self, ic);
                                }
                                else if (iname == "x:String" || iname == "String")
                                {
                                    sl.emplace_back(ic.text().as_string());
                                }
                            }
                        };
                        collect_strings(collect_strings, child);
                        const core::prop_id pid = (prop == "Items")
                                                      ? core::prop_id::items
                                                      : (prop == "ItemsSource" ? core::prop_id::items_source
                                                                               : core::prop_id::selected_items);
                        out.props.push_back(compiled_prop_assign{.id = pid, .value = core::prop_value{std::move(sl)}});
                    }
                    else if (prop == "ItemTemplate" || prop == "GroupHeaderTemplate" ||
                             prop == "GroupFooterTemplate" || prop == "HeaderTemplate" || prop == "FooterTemplate" ||
                             prop == "EmptyViewTemplate")
                    {
                        std::optional<element_ast> tpl_root;
                        for (const pugi::xml_node dt : child.children())
                        {
                            if (dt.type() == pugi::node_element && std::string_view{dt.name()} == "DataTemplate")
                            {
                                for (const pugi::xml_node tc : dt.children())
                                {
                                    if (tc.type() == pugi::node_element)
                                    {
                                        element_ast parsed_tpl;
                                        if (!parse_element(tc, parsed_tpl, templates, depth + 2, err))
                                        {
                                            return false;
                                        }
                                        tpl_root = std::move(parsed_tpl);
                                        break;
                                    }
                                }
                                break;
                            }
                        }
                        if (tpl_root.has_value())
                        {
                            if (!out.collection_templates)
                            {
                                out.collection_templates = std::make_shared<collection_templates_ast>();
                            }
                            if (prop == "ItemTemplate")
                            {
                                out.collection_templates->item_template = std::move(tpl_root);
                            }
                            else if (prop == "GroupHeaderTemplate")
                            {
                                out.collection_templates->group_header_template = std::move(tpl_root);
                            }
                            else if (prop == "GroupFooterTemplate")
                            {
                                out.collection_templates->group_footer_template = std::move(tpl_root);
                            }
                            else if (prop == "HeaderTemplate")
                            {
                                out.collection_templates->header_template = std::move(tpl_root);
                            }
                            else if (prop == "FooterTemplate")
                            {
                                out.collection_templates->footer_template = std::move(tpl_root);
                            }
                            else if (prop == "EmptyViewTemplate")
                            {
                                out.collection_templates->empty_view_template = std::move(tpl_root);
                            }
                        }
                    }
                    else if (prop == "EmptyView")
                    {
                        pugi::xml_node ev_el;
                        for (const pugi::xml_node ec : child.children())
                        {
                            if (ec.type() == pugi::node_element)
                            {
                                ev_el = ec;
                                break;
                            }
                        }
                        if (!ev_el.empty())
                        {
                            element_ast parsed_ev;
                            if (!parse_element(ev_el, parsed_ev, templates, depth + 2, err))
                            {
                                return false;
                            }
                            if (!out.collection_templates)
                            {
                                out.collection_templates = std::make_shared<collection_templates_ast>();
                            }
                            out.collection_templates->empty_view_element = std::move(parsed_ev);
                        }
                        else
                        {
                            const std::string_view txt = trim_sv(child.text().as_string());
                            if (!txt.empty())
                            {
                                out.props.push_back(compiled_prop_assign{.id = core::prop_id::empty_view_text,
                                                                         .value = core::prop_value{std::string(txt)}});
                            }
                        }
                    }
                    else if (prop == "ItemsLayout")
                    {
                        for (const pugi::xml_node lc : child.children())
                        {
                            if (lc.type() != pugi::node_element)
                            {
                                continue;
                            }
                            const std::string_view ltag = lc.name();
                            core::items_layout_spec spec{};
                            bool is_horiz = false;
                            if (const pugi::xml_attribute oa = lc.attribute("Orientation"))
                            {
                                if (const auto o = core::try_parse_orientation(oa.value()))
                                {
                                    is_horiz = (*o == core::layout_orientation::horizontal);
                                }
                            }
                            if (ltag == "GridItemsLayout")
                            {
                                spec.kind = is_horiz ? core::items_layout_kind::horizontal_grid
                                                     : core::items_layout_kind::vertical_grid;
                                if (const pugi::xml_attribute sa = lc.attribute("Span"))
                                {
                                    std::int32_t sp = 1;
                                    if (core::parse_exact_sv(trim_sv(sa.value()), sp) && sp >= 1)
                                    {
                                        spec.span = sp;
                                    }
                                }
                                if (const pugi::xml_attribute hsa = lc.attribute("HorizontalItemSpacing"))
                                {
                                    double hs = 0.0;
                                    if (core::parse_exact_sv(trim_sv(hsa.value()), hs) && std::isfinite(hs))
                                    {
                                        spec.horizontal_spacing = std::max(0.0, hs);
                                    }
                                }
                                if (const pugi::xml_attribute vsa = lc.attribute("VerticalItemSpacing"))
                                {
                                    double vs = 0.0;
                                    if (core::parse_exact_sv(trim_sv(vsa.value()), vs) && std::isfinite(vs))
                                    {
                                        spec.vertical_spacing = std::max(0.0, vs);
                                    }
                                }
                            }
                            else
                            {
                                spec.kind = is_horiz ? core::items_layout_kind::horizontal_list
                                                     : core::items_layout_kind::vertical_list;
                                if (const pugi::xml_attribute isa = lc.attribute("ItemSpacing"))
                                {
                                    double is = 0.0;
                                    if (core::parse_exact_sv(trim_sv(isa.value()), is) && std::isfinite(is))
                                    {
                                        const double c = std::max(0.0, is);
                                        if (is_horiz)
                                        {
                                            spec.horizontal_spacing = c;
                                        }
                                        else
                                        {
                                            spec.vertical_spacing = c;
                                        }
                                    }
                                }
                            }
                            out.props.push_back(
                                compiled_prop_assign{.id = core::prop_id::items_layout, .value = core::prop_value{spec}});
                            break;
                        }
                    }
                    else
                    {
                        const auto pid = core::find_prop_by_xaml(prop);
                        if (!pid.has_value())
                        {
                            err = "Unknown property-element: " + std::string(cname);
                            return false;
                        }
                        if (core::describe(*pid).kind == core::prop_val_kind::image_source)
                        {
                            pugi::xml_node child_el;
                            for (const pugi::xml_node bc : child.children())
                            {
                                if (bc.type() == pugi::node_element)
                                {
                                    child_el = bc;
                                    break;
                                }
                            }
                            if (!child_el.empty())
                            {
                                core::image_source_spec img_sp;
                                if (!parse_image_source_element(child_el, img_sp, err))
                                {
                                    return false;
                                }
                                out.props.push_back(
                                    compiled_prop_assign{.id = *pid, .value = core::prop_value{std::move(img_sp)}});
                                continue;
                            }
                        }
                        if (core::describe(*pid).kind == core::prop_val_kind::swipe_items)
                        {
                            core::swipe_item_list sil;
                            if (!parse_swipe_items_element(child, sil, err))
                            {
                                return false;
                            }
                            out.props.push_back(
                                compiled_prop_assign{.id = *pid, .value = core::prop_value{std::move(sil)}});
                            continue;
                        }
                        if (core::describe(*pid).kind == core::prop_val_kind::paint)
                        {
                            pugi::xml_node child_el;
                            for (const pugi::xml_node bc : child.children())
                            {
                                if (bc.type() == pugi::node_element)
                                {
                                    child_el = bc;
                                    break;
                                }
                            }
                            if (!child_el.empty())
                            {
                                gfx::paint pt;
                                if (!parse_brush_element(child_el, pt, err))
                                {
                                    return false;
                                }
                                out.props.push_back(
                                    compiled_prop_assign{.id = *pid, .value = core::prop_value{std::move(pt)}});
                                continue;
                            }
                        }
                        compiled_prop_assign assign;
                        if (!parse_prop_assignment(*pid, trim_sv(child.text().as_string()), assign, err))
                        {
                            return false;
                        }
                        out.props.push_back(std::move(assign));
                    }
                }
                else if (cname == "TableRoot" && out.kind == core::control_kind::table_view)
                {
                    for (const pugi::xml_node tc : child.children())
                    {
                        if (tc.type() == pugi::node_element)
                        {
                            element_ast sub;
                            if (!parse_element(tc, sub, templates, depth + 1, err))
                            {
                                return false;
                            }
                            out.children.push_back(std::move(sub));
                        }
                    }
                }
                else
                {
                    if (!core::describe(out.kind).is_container)
                    {
                        err = "Non-container control <" + std::string(tag) + "> cannot contain child <" +
                              std::string(cname) + ">";
                        return false;
                    }
                    element_ast sub;
                    if (!parse_element(child, sub, templates, depth + 1, err))
                    {
                        return false;
                    }
                    out.children.push_back(std::move(sub));
                }
            }

            // Support simple inline text content on Label / Button / RadioButton when Text/Content wasn't set explicitly
            if (!core::describe(out.kind).is_container ||
                (out.kind == core::control_kind::radio_button && out.children.empty()))
            {
                const std::string_view inner_txt = trim_sv(xml_el.text().as_string());
                if (!inner_txt.empty())
                {
                    const core::prop_id pid = (out.kind == core::control_kind::radio_button)
                                                  ? core::prop_id::content_text
                                                  : core::prop_id::text;
                    compiled_prop_assign assign;
                    if (!parse_prop_assignment(pid, inner_txt, assign, err))
                    {
                        return false;
                    }
                    out.props.push_back(std::move(assign));
                }
            }

            if (inline_control_template.has_value())
            {
                substitute_content_presenter(*inline_control_template, out.children);
                out.children.clear();
                out.children.push_back(std::move(*inline_control_template));
            }

            return true;
        }
    } // namespace

    bool is_valid_cpp_identifier(std::string_view s) noexcept
    {
        if (s.empty())
        {
            return false;
        }
        const auto first = static_cast<unsigned char>(s.front());
        if (std::isalpha(first) == 0 && first != '_')
        {
            return false;
        }
        for (std::size_t i = 1; i < s.size(); ++i)
        {
            const auto ch = static_cast<unsigned char>(s[i]);
            if (std::isalnum(ch) == 0 && ch != '_')
            {
                return false;
            }
        }
        return !is_cpp_keyword(s);
    }

    bool is_valid_cpp_namespace(std::string_view ns)
    {
        if (ns.empty())
        {
            return false;
        }
        std::size_t start = 0;
        while (start < ns.size())
        {
            const std::size_t sep = ns.find("::", start);
            const std::size_t dot_sep = ns.find('.', start);
            std::size_t next = ns.size();
            std::size_t skip = 0;
            if (sep != std::string_view::npos && (dot_sep == std::string_view::npos || sep < dot_sep))
            {
                next = sep;
                skip = 2;
            }
            else if (dot_sep != std::string_view::npos)
            {
                next = dot_sep;
                skip = 1;
            }
            const std::string_view seg = ns.substr(start, next - start);
            if (!is_valid_cpp_identifier(seg))
            {
                return false;
            }
            if (next == ns.size())
            {
                return true;
            }
            start = next + skip;
            if (start >= ns.size())
            {
                return false;
            }
        }
        return false;
    }

    bool is_valid_type_arguments(std::string_view args) noexcept
    {
        const std::string_view v = trim_sv(args);
        if (v.empty())
        {
            return false;
        }
        int paren_depth = 0;
        int angle_depth = 0;
        int bracket_depth = 0;
        for (const char c : v)
        {
            const auto u = static_cast<unsigned char>(c);
            if (std::isalnum(u) != 0 || c == '_' || c == ':' || c == '.' || c == ',' || c == ' ')
            {
                continue;
            }
            if (c == '(')
            {
                ++paren_depth;
            }
            else if (c == ')')
            {
                --paren_depth;
            }
            else if (c == '<')
            {
                ++angle_depth;
            }
            else if (c == '>')
            {
                --angle_depth;
            }
            else if (c == '[')
            {
                ++bracket_depth;
            }
            else if (c == ']')
            {
                --bracket_depth;
            }
            else
            {
                return false;
            }
            if (paren_depth < 0 || angle_depth < 0 || bracket_depth < 0)
            {
                return false;
            }
        }
        return paren_depth == 0 && angle_depth == 0 && bracket_depth == 0;
    }

    xaml_parse_result parse_xaml_string(std::string_view xml_text, std::string_view override_namespace,
                                        std::string_view override_class)
    {
        if (!core::is_valid_utf8(xml_text))
        {
            return {.doc = std::nullopt, .error = "Input XAML is not valid UTF-8"};
        }
        pugi::xml_document xdoc;
        // parse_minimal | parse_escapes disables DOCTYPE / XML entity expansion (XXE-safe).
        const pugi::xml_parse_result pr =
            xdoc.load_buffer(xml_text.data(), xml_text.size(), pugi::parse_minimal | pugi::parse_escapes);
        if (!pr)
        {
            return {.doc = std::nullopt, .error = std::string("XML parse error: ") + pr.description()};
        }
        const pugi::xml_node root_node = xdoc.document_element();
        if (!root_node)
        {
            return {.doc = std::nullopt, .error = "XAML document has no root element"};
        }

        xaml_document out;
        if (const pugi::xml_attribute cls_attr = root_node.attribute("x:Class"))
        {
            const std::string_view full = cls_attr.value();
            const std::size_t last_dot = full.rfind('.');
            const std::size_t last_col = full.rfind("::");
            if (last_col != std::string_view::npos && (last_dot == std::string_view::npos || last_col > last_dot))
            {
                out.cpp_namespace = std::string(full.substr(0, last_col));
                out.class_name = std::string(full.substr(last_col + 2));
            }
            else if (last_dot != std::string_view::npos)
            {
                out.cpp_namespace.clear();
                for (const char c : full.substr(0, last_dot))
                {
                    if (c == '.')
                    {
                        out.cpp_namespace.append("::");
                    }
                    else
                    {
                        out.cpp_namespace.push_back(c);
                    }
                }
                out.class_name = std::string(full.substr(last_dot + 1));
            }
            else
            {
                out.class_name = std::string(full);
            }
        }

        if (!override_namespace.empty())
        {
            out.cpp_namespace.clear();
            for (const char c : override_namespace)
            {
                if (c == '.')
                {
                    out.cpp_namespace.append("::");
                }
                else
                {
                    out.cpp_namespace.push_back(c);
                }
            }
        }
        if (!override_class.empty())
        {
            out.class_name = std::string(override_class);
        }
        if (out.class_name.empty())
        {
            out.class_name = std::string(strip_xml_prefix(root_node.name()));
        }

        if (!is_valid_cpp_namespace(out.cpp_namespace))
        {
            return {.doc = std::nullopt, .error = "Invalid C++ namespace: " + out.cpp_namespace};
        }
        if (!is_valid_cpp_identifier(out.class_name))
        {
            return {.doc = std::nullopt, .error = "Invalid C++ class name: " + out.class_name};
        }

        {
            struct depth_entry
            {
                pugi::xml_node node;
                std::size_t depth;
            };
            std::vector<depth_entry> depth_stack;
            depth_stack.push_back(depth_entry{root_node, 1U});
            while (!depth_stack.empty())
            {
                const depth_entry cur = depth_stack.back();
                depth_stack.pop_back();
                if (cur.depth > k_max_xml_depth)
                {
                    return {.doc = std::nullopt, .error = "XAML exceeds maximum XML element depth (128)"};
                }
                for (const pugi::xml_node ch : cur.node.children())
                {
                    if (ch.type() == pugi::node_element)
                    {
                        depth_stack.push_back(depth_entry{ch, cur.depth + 1U});
                    }
                }
            }
        }

        std::string err;
        if (!parse_element(root_node, out.root, out.templates, 1, err))
        {
            return {.doc = std::nullopt, .error = err};
        }
        out.root_data_type = out.root.x_data_type;
        return {.doc = std::move(out), .error = {}};
    }

    xaml_parse_result parse_xaml_file(std::string_view path, std::string_view override_namespace,
                                      std::string_view override_class)
    {
        std::ifstream in(std::string(path), std::ios::binary);
        if (!in)
        {
            return {.doc = std::nullopt, .error = "Failed to open XAML file: " + std::string(path)};
        }
        const std::string content{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        return parse_xaml_string(content, override_namespace, override_class);
    }
} // namespace natui::xamlc
