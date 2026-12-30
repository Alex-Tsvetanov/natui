#include "natui/core/schema.hpp"
#include "natui/core/charconv_sv.hpp"

#include <array>
#include <cctype>
#include <cmath>

namespace natui::core
{
    namespace
    {
        std::string_view trim_sv(std::string_view s) noexcept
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

        bool eq_ci(std::string_view a, std::string_view b) noexcept
        {
            if (a.size() != b.size())
            {
                return false;
            }
            for (std::size_t i = 0; i < a.size(); ++i)
            {
                if (std::tolower(static_cast<unsigned char>(a[i])) !=
                    std::tolower(static_cast<unsigned char>(b[i])))
                {
                    return false;
                }
            }
            return true;
        }

        std::optional<double> parse_finite_double(std::string_view s) noexcept
        {
            s = trim_sv(s);
            double val = 0.0;
            if (!parse_exact_sv(s, val) || !std::isfinite(val))
            {
                return std::nullopt;
            }
            return val;
        }

        constexpr std::array<control_descriptor, static_cast<std::size_t>(control_kind::count_)> k_controls = {{
#define NATUI_DESC_CTL(cpp_id, xaml_name, is_container, content_prop)                                                  \
    control_descriptor{control_kind::cpp_id, #cpp_id, xaml_name, is_container, content_prop},
            NATUI_SCHEMA_CONTROLS(NATUI_DESC_CTL)
#undef NATUI_DESC_CTL
        }};

        constexpr std::array<property_descriptor, static_cast<std::size_t>(prop_id::count_)> k_properties = {{
#define NATUI_DESC_PROP(cpp_id, xaml_name, val_kind, cpp_type, default_expr, flags)                                    \
    property_descriptor{prop_id::cpp_id, #cpp_id, xaml_name, prop_val_kind::val_kind, flags},
            NATUI_SCHEMA_PROPERTIES(NATUI_DESC_PROP)
#undef NATUI_DESC_PROP
        }};

        constexpr std::array<event_descriptor, static_cast<std::size_t>(event_id::count_)> k_events = {{
#define NATUI_DESC_EVT(cpp_id, xaml_name) event_descriptor{event_id::cpp_id, #cpp_id, xaml_name},
            NATUI_SCHEMA_EVENTS(NATUI_DESC_EVT)
#undef NATUI_DESC_EVT
        }};

        const std::array<prop_value, static_cast<std::size_t>(prop_id::count_)>& default_table() noexcept
        {
            static const std::array<prop_value, static_cast<std::size_t>(prop_id::count_)> k_defaults = {{
#define NATUI_DEF_PROP(cpp_id, xaml_name, val_kind, cpp_type, default_expr, flags) prop_value{default_expr},
                NATUI_SCHEMA_PROPERTIES(NATUI_DEF_PROP)
#undef NATUI_DEF_PROP
            }};
            return k_defaults;
        }
    } // namespace

    const control_descriptor& describe(control_kind kind) noexcept
    {
        return k_controls[static_cast<std::size_t>(kind)];
    }

    const property_descriptor& describe(prop_id id) noexcept
    {
        return k_properties[static_cast<std::size_t>(id)];
    }

    const event_descriptor& describe(event_id id) noexcept
    {
        return k_events[static_cast<std::size_t>(id)];
    }

    std::optional<control_kind> find_control_by_xaml(std::string_view xaml_name) noexcept
    {
        for (const auto& c : k_controls)
        {
            if (c.xaml_name == xaml_name)
            {
                return c.kind;
            }
        }
        return std::nullopt;
    }

    std::optional<prop_id> find_prop_by_xaml(std::string_view xaml_name) noexcept
    {
        for (const auto& p : k_properties)
        {
            if (p.xaml_name == xaml_name)
            {
                return p.id;
            }
        }
        return std::nullopt;
    }

    std::optional<prop_id> find_prop_by_cpp(std::string_view cpp_name) noexcept
    {
        for (const auto& p : k_properties)
        {
            if (p.cpp_name == cpp_name)
            {
                return p.id;
            }
        }
        return std::nullopt;
    }

    std::optional<event_id> find_event_by_xaml(std::string_view xaml_name) noexcept
    {
        for (const auto& e : k_events)
        {
            if (e.xaml_name == xaml_name)
            {
                return e.id;
            }
        }
        return std::nullopt;
    }

    const prop_value& default_prop_value(prop_id id) noexcept
    {
        return default_table()[static_cast<std::size_t>(id)];
    }

    std::span<const control_descriptor> all_controls() noexcept
    {
        return k_controls;
    }

    std::span<const property_descriptor> all_properties() noexcept
    {
        return k_properties;
    }

    std::optional<grid_length_list> try_parse_grid_definitions(std::string_view text)
    {
        text = trim_sv(text);
        if (text.empty())
        {
            return std::nullopt;
        }
        grid_length_list out;
        std::size_t pos = 0;
        while (pos <= text.size())
        {
            const std::size_t comma = text.find(',', pos);
            const std::string_view tok =
                trim_sv(comma == std::string_view::npos ? text.substr(pos) : text.substr(pos, comma - pos));
            if (tok.empty())
            {
                return std::nullopt;
            }
            if (eq_ci(tok, "Auto"))
            {
                out.push_back(grid_length::auto_len());
            }
            else if (tok.back() == '*')
            {
                if (tok.size() == 1)
                {
                    out.push_back(grid_length::star(1.0));
                }
                else
                {
                    const auto w = parse_finite_double(tok.substr(0, tok.size() - 1));
                    if (!w || *w < 0.0)
                    {
                        return std::nullopt;
                    }
                    out.push_back(grid_length::star(*w));
                }
            }
            else
            {
                const auto abs_v = parse_finite_double(tok);
                if (!abs_v || *abs_v < 0.0)
                {
                    return std::nullopt;
                }
                out.push_back(grid_length::absolute(*abs_v));
            }
            if (comma == std::string_view::npos)
            {
                break;
            }
            pos = comma + 1;
        }
        return out;
    }

    std::optional<gfx::thickness> try_parse_thickness(std::string_view text)
    {
        text = trim_sv(text);
        if (text.empty())
        {
            return std::nullopt;
        }
        std::vector<double> vals;
        std::size_t pos = 0;
        while (pos < text.size())
        {
            while (pos < text.size() &&
                   (std::isspace(static_cast<unsigned char>(text[pos])) != 0 || text[pos] == ','))
            {
                ++pos;
            }
            if (pos >= text.size())
            {
                break;
            }
            const std::size_t end = text.find_first_of(" \t\r\n,", pos);
            const auto tok = text.substr(pos, end == std::string_view::npos ? text.size() - pos : end - pos);
            const auto v = parse_finite_double(tok);
            if (!v)
            {
                return std::nullopt;
            }
            vals.push_back(*v);
            if (vals.size() > 4)
            {
                return std::nullopt;
            }
            if (end == std::string_view::npos)
            {
                break;
            }
            pos = end;
        }
        if (vals.size() == 1)
        {
            return gfx::thickness{vals[0]};
        }
        if (vals.size() == 2)
        {
            return gfx::thickness{vals[0], vals[1]};
        }
        if (vals.size() == 4)
        {
            return gfx::thickness{vals[0], vals[1], vals[2], vals[3]};
        }
        return std::nullopt;
    }

    std::optional<gfx::corner_radius> try_parse_corner_radius(std::string_view text)
    {
        const auto t = try_parse_thickness(text);
        if (!t)
        {
            return std::nullopt;
        }
        return gfx::corner_radius{t->left, t->top, t->right, t->bottom};
    }

    std::optional<layout_options> try_parse_layout_options(std::string_view text)
    {
        text = trim_sv(text);
        if (eq_ci(text, "Start"))
        {
            return layout_options::start(false);
        }
        if (eq_ci(text, "Center"))
        {
            return layout_options::center(false);
        }
        if (eq_ci(text, "End"))
        {
            return layout_options::end(false);
        }
        if (eq_ci(text, "Fill"))
        {
            return layout_options::fill(false);
        }
        if (eq_ci(text, "StartAndExpand"))
        {
            return layout_options::start(true);
        }
        if (eq_ci(text, "CenterAndExpand"))
        {
            return layout_options::center(true);
        }
        if (eq_ci(text, "EndAndExpand"))
        {
            return layout_options::end(true);
        }
        if (eq_ci(text, "FillAndExpand"))
        {
            return layout_options::fill(true);
        }
        return std::nullopt;
    }

    std::optional<text_alignment> try_parse_text_alignment(std::string_view text) noexcept
    {
        text = trim_sv(text);
        if (eq_ci(text, "Start") || eq_ci(text, "Left"))
        {
            return text_alignment::start;
        }
        if (eq_ci(text, "Center"))
        {
            return text_alignment::center;
        }
        if (eq_ci(text, "End") || eq_ci(text, "Right"))
        {
            return text_alignment::end;
        }
        if (eq_ci(text, "Justify"))
        {
            return text_alignment::justify;
        }
        return std::nullopt;
    }

    std::optional<font_attributes> try_parse_font_attributes(std::string_view text) noexcept
    {
        text = trim_sv(text);
        if (eq_ci(text, "None"))
        {
            return font_attributes::none;
        }
        if (eq_ci(text, "Bold"))
        {
            return font_attributes::bold;
        }
        if (eq_ci(text, "Italic"))
        {
            return font_attributes::italic;
        }
        if (eq_ci(text, "BoldItalic") || eq_ci(text, "Bold, Italic") || eq_ci(text, "Bold,Italic") ||
            eq_ci(text, "Italic, Bold") || eq_ci(text, "Italic,Bold"))
        {
            return font_attributes::bold_italic;
        }
        return std::nullopt;
    }

    std::optional<line_break_mode> try_parse_line_break_mode(std::string_view text) noexcept
    {
        text = trim_sv(text);
        if (eq_ci(text, "NoWrap"))
        {
            return line_break_mode::no_wrap;
        }
        if (eq_ci(text, "WordWrap"))
        {
            return line_break_mode::word_wrap;
        }
        if (eq_ci(text, "CharacterWrap"))
        {
            return line_break_mode::character_wrap;
        }
        if (eq_ci(text, "HeadTruncation"))
        {
            return line_break_mode::head_truncation;
        }
        if (eq_ci(text, "TailTruncation"))
        {
            return line_break_mode::tail_truncation;
        }
        if (eq_ci(text, "MiddleTruncation"))
        {
            return line_break_mode::middle_truncation;
        }
        return std::nullopt;
    }

    std::optional<text_decorations> try_parse_text_decorations(std::string_view text) noexcept
    {
        text = trim_sv(text);
        if (eq_ci(text, "None"))
        {
            return text_decorations::none;
        }
        if (eq_ci(text, "Underline"))
        {
            return text_decorations::underline;
        }
        if (eq_ci(text, "Strikethrough"))
        {
            return text_decorations::strikethrough;
        }
        if (eq_ci(text, "Underline, Strikethrough") || eq_ci(text, "Underline,Strikethrough") ||
            eq_ci(text, "Strikethrough, Underline") || eq_ci(text, "Strikethrough,Underline"))
        {
            return text_decorations::underline_strikethrough;
        }
        return std::nullopt;
    }

    std::optional<layout_orientation> try_parse_orientation(std::string_view text) noexcept
    {
        text = trim_sv(text);
        if (eq_ci(text, "Vertical"))
        {
            return layout_orientation::vertical;
        }
        if (eq_ci(text, "Horizontal"))
        {
            return layout_orientation::horizontal;
        }
        if (eq_ci(text, "Both"))
        {
            return layout_orientation::both;
        }
        if (eq_ci(text, "Neither"))
        {
            return layout_orientation::neither;
        }
        return std::nullopt;
    }

    std::optional<flex_direction> try_parse_flex_direction(std::string_view text) noexcept
    {
        text = trim_sv(text);
        if (eq_ci(text, "Row"))
        {
            return flex_direction::row;
        }
        if (eq_ci(text, "Column"))
        {
            return flex_direction::column;
        }
        if (eq_ci(text, "RowReverse"))
        {
            return flex_direction::row_reverse;
        }
        if (eq_ci(text, "ColumnReverse"))
        {
            return flex_direction::column_reverse;
        }
        return std::nullopt;
    }

    std::optional<flex_basis> try_parse_flex_basis(std::string_view text) noexcept
    {
        text = trim_sv(text);
        if (text.empty())
        {
            return std::nullopt;
        }
        if (eq_ci(text, "Auto"))
        {
            return flex_basis::auto_basis();
        }
        if (text.back() == '%')
        {
            std::string_view prefix = text;
            prefix.remove_suffix(1);
            const auto pct = parse_finite_double(prefix);
            if (!pct || *pct < 0.0)
            {
                return std::nullopt;
            }
            return flex_basis::relative(*pct / 100.0);
        }
        const auto px = parse_finite_double(text);
        if (!px || *px < 0.0)
        {
            return std::nullopt;
        }
        return flex_basis::absolute(*px);
    }

    std::optional<double_list> try_parse_double_list(std::string_view text)
    {
        text = trim_sv(text);
        double_list out;
        if (text.empty())
        {
            return out;
        }
        std::size_t pos = 0;
        while (pos < text.size())
        {
            while (pos < text.size() &&
                   (std::isspace(static_cast<unsigned char>(text[pos])) != 0 || text[pos] == ','))
            {
                ++pos;
            }
            if (pos >= text.size())
            {
                break;
            }
            const std::size_t end = text.find_first_of(" \t\r\n,", pos);
            const auto tok = text.substr(pos, end == std::string_view::npos ? text.size() - pos : end - pos);
            const auto v = parse_finite_double(tok);
            if (!v)
            {
                return std::nullopt;
            }
            out.push_back(*v);
            if (end == std::string_view::npos)
            {
                break;
            }
            pos = end;
        }
        return out;
    }

    std::optional<gfx::rect> try_parse_absolute_bounds(std::string_view text)
    {
        text = trim_sv(text);
        if (text.empty())
        {
            return std::nullopt;
        }
        std::vector<double> vals;
        std::size_t pos = 0;
        while (pos <= text.size())
        {
            const std::size_t comma = text.find(',', pos);
            const std::string_view tok =
                trim_sv(comma == std::string_view::npos ? text.substr(pos) : text.substr(pos, comma - pos));
            if (tok.empty())
            {
                return std::nullopt;
            }
            if (eq_ci(tok, "AutoSize"))
            {
                vals.push_back(-1.0);
            }
            else
            {
                const auto v = parse_finite_double(tok);
                if (!v)
                {
                    return std::nullopt;
                }
                vals.push_back(*v);
            }
            if (vals.size() > 4)
            {
                return std::nullopt;
            }
            if (comma == std::string_view::npos)
            {
                break;
            }
            pos = comma + 1;
        }
        if (vals.size() == 2)
        {
            return gfx::rect{vals[0], vals[1], -1.0, -1.0};
        }
        if (vals.size() == 4)
        {
            return gfx::rect{vals[0], vals[1], vals[2], vals[3]};
        }
        return std::nullopt;
    }

    std::optional<absolute_layout_flags> try_parse_absolute_flags(std::string_view text)
    {
        text = trim_sv(text);
        if (text.empty())
        {
            return std::nullopt;
        }
        auto flags = absolute_layout_flags::none();
        std::size_t pos = 0;
        while (pos <= text.size())
        {
            const std::size_t comma = text.find(',', pos);
            const std::string_view tok =
                trim_sv(comma == std::string_view::npos ? text.substr(pos) : text.substr(pos, comma - pos));
            if (eq_ci(tok, "None"))
            {
                flags = flags | absolute_layout_flags::none();
            }
            else if (eq_ci(tok, "XProportional"))
            {
                flags = flags | absolute_layout_flags::x_proportional();
            }
            else if (eq_ci(tok, "YProportional"))
            {
                flags = flags | absolute_layout_flags::y_proportional();
            }
            else if (eq_ci(tok, "PositionProportional"))
            {
                flags = flags | absolute_layout_flags::position_proportional();
            }
            else if (eq_ci(tok, "WidthProportional"))
            {
                flags = flags | absolute_layout_flags::width_proportional();
            }
            else if (eq_ci(tok, "HeightProportional"))
            {
                flags = flags | absolute_layout_flags::height_proportional();
            }
            else if (eq_ci(tok, "SizeProportional"))
            {
                flags = flags | absolute_layout_flags::size_proportional();
            }
            else if (eq_ci(tok, "All"))
            {
                flags = flags | absolute_layout_flags::all();
            }
            else
            {
                return std::nullopt;
            }
            if (comma == std::string_view::npos)
            {
                break;
            }
            pos = comma + 1;
        }
        return flags;
    }

    std::optional<gfx::point> try_parse_point(std::string_view text)
    {
        const auto dl = try_parse_double_list(text);
        if (!dl || dl->size() != 2)
        {
            return std::nullopt;
        }
        return gfx::point{(*dl)[0], (*dl)[1]};
    }

    std::optional<image_aspect> try_parse_image_aspect(std::string_view text) noexcept
    {
        text = trim_sv(text);
        if (eq_ci(text, "AspectFit"))
        {
            return image_aspect::aspect_fit;
        }
        if (eq_ci(text, "AspectFill"))
        {
            return image_aspect::aspect_fill;
        }
        if (eq_ci(text, "Fill"))
        {
            return image_aspect::fill;
        }
        if (eq_ci(text, "Center"))
        {
            return image_aspect::center;
        }
        return std::nullopt;
    }

    std::optional<editor_auto_size> try_parse_editor_auto_size(std::string_view text) noexcept
    {
        text = trim_sv(text);
        if (eq_ci(text, "Disabled"))
        {
            return editor_auto_size::disabled;
        }
        if (eq_ci(text, "TextChanges"))
        {
            return editor_auto_size::text_changes;
        }
        return std::nullopt;
    }

    std::optional<clear_button_visibility> try_parse_clear_button_visibility(std::string_view text) noexcept
    {
        text = trim_sv(text);
        if (eq_ci(text, "Never"))
        {
            return clear_button_visibility::never;
        }
        if (eq_ci(text, "WhileEditing"))
        {
            return clear_button_visibility::while_editing;
        }
        return std::nullopt;
    }

    std::optional<fill_rule> try_parse_fill_rule(std::string_view text) noexcept
    {
        text = trim_sv(text);
        if (eq_ci(text, "EvenOdd"))
        {
            return fill_rule::even_odd;
        }
        if (eq_ci(text, "NonZero"))
        {
            return fill_rule::non_zero;
        }
        return std::nullopt;
    }

    std::optional<pen_line_join> try_parse_pen_line_join(std::string_view text) noexcept
    {
        text = trim_sv(text);
        if (eq_ci(text, "Miter"))
        {
            return pen_line_join::miter;
        }
        if (eq_ci(text, "Bevel"))
        {
            return pen_line_join::bevel;
        }
        if (eq_ci(text, "Round"))
        {
            return pen_line_join::round;
        }
        return std::nullopt;
    }

    std::optional<pen_line_cap> try_parse_pen_line_cap(std::string_view text) noexcept
    {
        text = trim_sv(text);
        if (eq_ci(text, "Flat") || eq_ci(text, "Butt"))
        {
            return pen_line_cap::flat;
        }
        if (eq_ci(text, "Square"))
        {
            return pen_line_cap::square;
        }
        if (eq_ci(text, "Round"))
        {
            return pen_line_cap::round;
        }
        return std::nullopt;
    }

    std::optional<stretch_mode> try_parse_stretch_mode(std::string_view text) noexcept
    {
        text = trim_sv(text);
        if (eq_ci(text, "None"))
        {
            return stretch_mode::none;
        }
        if (eq_ci(text, "Fill"))
        {
            return stretch_mode::fill;
        }
        if (eq_ci(text, "Uniform"))
        {
            return stretch_mode::uniform;
        }
        if (eq_ci(text, "UniformToFill"))
        {
            return stretch_mode::uniform_to_fill;
        }
        return std::nullopt;
    }

    std::optional<indicator_shape> try_parse_indicator_shape(std::string_view text) noexcept
    {
        text = trim_sv(text);
        if (eq_ci(text, "Circle"))
        {
            return indicator_shape::circle;
        }
        if (eq_ci(text, "Square"))
        {
            return indicator_shape::square;
        }
        return std::nullopt;
    }

    std::optional<point_list> try_parse_point_list(std::string_view text)
    {
        std::vector<double> nums;
        std::size_t pos = 0;
        const auto is_sep = [](char c) noexcept {
            return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == ',';
        };
        while (pos < text.size())
        {
            while (pos < text.size() && is_sep(text[pos]))
            {
                ++pos;
            }
            if (pos >= text.size())
            {
                break;
            }
            const std::size_t start = pos;
            while (pos < text.size() && !is_sep(text[pos]))
            {
                ++pos;
            }
            double v = 0.0;
            if (!parse_exact_sv(text.substr(start, pos - start), v) || !std::isfinite(v))
            {
                return std::nullopt;
            }
            nums.push_back(v);
        }
        if (nums.size() % 2U != 0U)
        {
            return std::nullopt;
        }
        point_list out;
        out.reserve(nums.size() / 2U);
        for (std::size_t i = 0; i < nums.size(); i += 2U)
        {
            out.push_back(gfx::point{nums[i], nums[i + 1U]});
        }
        return out;
    }

    std::optional<items_layout_spec> try_parse_items_layout(std::string_view text)
    {
        text = trim_sv(text);
        if (eq_ci(text, "VerticalList"))
        {
            return items_layout_spec{.kind = items_layout_kind::vertical_list, .span = 1};
        }
        if (eq_ci(text, "HorizontalList"))
        {
            return items_layout_spec{.kind = items_layout_kind::horizontal_list, .span = 1};
        }
        const std::size_t comma = text.find(',');
        const std::string_view head = trim_sv(comma == std::string_view::npos ? text : text.substr(0, comma));
        std::int32_t span = 1;
        if (comma != std::string_view::npos)
        {
            const std::string_view tail = trim_sv(text.substr(comma + 1));
            if (!parse_exact_sv(tail, span) || span < 1)
            {
                return std::nullopt;
            }
        }
        if (eq_ci(head, "VerticalGrid"))
        {
            return items_layout_spec{.kind = items_layout_kind::vertical_grid, .span = span};
        }
        if (eq_ci(head, "HorizontalGrid"))
        {
            return items_layout_spec{.kind = items_layout_kind::horizontal_grid, .span = span};
        }
        return std::nullopt;
    }

    std::optional<selection_mode> try_parse_selection_mode(std::string_view text) noexcept
    {
        text = trim_sv(text);
        if (eq_ci(text, "None"))
        {
            return selection_mode::none;
        }
        if (eq_ci(text, "Single"))
        {
            return selection_mode::single;
        }
        if (eq_ci(text, "Multiple"))
        {
            return selection_mode::multiple;
        }
        return std::nullopt;
    }

    std::optional<item_sizing_strategy> try_parse_item_sizing_strategy(std::string_view text) noexcept
    {
        text = trim_sv(text);
        if (eq_ci(text, "MeasureAllItems"))
        {
            return item_sizing_strategy::measure_all_items;
        }
        if (eq_ci(text, "MeasureFirstItem"))
        {
            return item_sizing_strategy::measure_first_item;
        }
        return std::nullopt;
    }

    std::optional<items_updating_scroll_mode> try_parse_items_updating_scroll_mode(std::string_view text) noexcept
    {
        text = trim_sv(text);
        if (eq_ci(text, "KeepItemsInView"))
        {
            return items_updating_scroll_mode::keep_items_in_view;
        }
        if (eq_ci(text, "KeepScrollOffset"))
        {
            return items_updating_scroll_mode::keep_scroll_offset;
        }
        if (eq_ci(text, "KeepLastItemInView"))
        {
            return items_updating_scroll_mode::keep_last_item_in_view;
        }
        return std::nullopt;
    }

    std::optional<collection_child_role> try_parse_collection_child_role(std::string_view text) noexcept
    {
        text = trim_sv(text);
        if (eq_ci(text, "Item"))
        {
            return collection_child_role::item;
        }
        if (eq_ci(text, "Header"))
        {
            return collection_child_role::header;
        }
        if (eq_ci(text, "Footer"))
        {
            return collection_child_role::footer;
        }
        if (eq_ci(text, "GroupHeader"))
        {
            return collection_child_role::group_header;
        }
        if (eq_ci(text, "GroupFooter"))
        {
            return collection_child_role::group_footer;
        }
        if (eq_ci(text, "EmptyView"))
        {
            return collection_child_role::empty_view;
        }
        return std::nullopt;
    }
} // namespace natui::core
