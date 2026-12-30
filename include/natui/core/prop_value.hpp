#pragma once

#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "natui/core/command.hpp"
#include "natui/gfx/color.hpp"
#include "natui/gfx/geometry.hpp"
#include "natui/gfx/paint.hpp"

namespace natui::core
{
    class style;
    using style_handle = std::shared_ptr<style>;
    using command_ptr = std::shared_ptr<i_command>;

    enum class layout_alignment : std::uint8_t
    {
        start,
        center,
        end,
        fill
    };

    struct layout_options
    {
        layout_alignment alignment{layout_alignment::fill};
        bool expands{false};

        [[nodiscard]] static constexpr layout_options start(bool expand = false) noexcept
        {
            return {layout_alignment::start, expand};
        }
        [[nodiscard]] static constexpr layout_options center(bool expand = false) noexcept
        {
            return {layout_alignment::center, expand};
        }
        [[nodiscard]] static constexpr layout_options end(bool expand = false) noexcept
        {
            return {layout_alignment::end, expand};
        }
        [[nodiscard]] static constexpr layout_options fill(bool expand = false) noexcept
        {
            return {layout_alignment::fill, expand};
        }

        friend constexpr bool operator==(layout_options, layout_options) noexcept = default;
    };

    enum class grid_unit_type : std::uint8_t
    {
        absolute,
        star,
        auto_size
    };

    struct grid_length
    {
        double value{1.0};
        grid_unit_type unit{grid_unit_type::star};

        [[nodiscard]] static constexpr grid_length absolute(double v) noexcept
        {
            return {std::isfinite(v) && v >= 0.0 ? v : 0.0, grid_unit_type::absolute};
        }
        [[nodiscard]] static constexpr grid_length star(double v = 1.0) noexcept
        {
            return {std::isfinite(v) && v >= 0.0 ? v : 0.0, grid_unit_type::star};
        }
        [[nodiscard]] static constexpr grid_length auto_len() noexcept
        {
            return {1.0, grid_unit_type::auto_size};
        }

        friend constexpr bool operator==(grid_length, grid_length) noexcept = default;
    };

    using grid_length_list = std::vector<grid_length>;

    enum class text_alignment : std::uint8_t
    {
        start,
        center,
        end,
        justify
    };

    enum class line_break_mode : std::uint8_t
    {
        no_wrap,
        word_wrap,
        character_wrap,
        head_truncation,
        tail_truncation,
        middle_truncation
    };

    enum class text_decorations : std::uint8_t
    {
        none = 0,
        underline = 1,
        strikethrough = 2,
        underline_strikethrough = 3
    };

    [[nodiscard]] constexpr text_decorations operator|(text_decorations a, text_decorations b) noexcept
    {
        return static_cast<text_decorations>(static_cast<std::uint8_t>(a) | static_cast<std::uint8_t>(b));
    }

    enum class layout_orientation : std::uint8_t
    {
        vertical,
        horizontal,
        both,
        neither
    };

    enum class flex_direction : std::uint8_t
    {
        row,
        column,
        row_reverse,
        column_reverse
    };

    struct flex_basis
    {
        double value{0.0};
        bool is_auto{true};
        bool is_relative{false};

        [[nodiscard]] static constexpr flex_basis auto_basis() noexcept
        {
            return {0.0, true, false};
        }
        [[nodiscard]] static constexpr flex_basis absolute(double v) noexcept
        {
            return {std::isfinite(v) && v >= 0.0 ? v : 0.0, false, false};
        }
        [[nodiscard]] static constexpr flex_basis relative(double frac) noexcept
        {
            return {std::isfinite(frac) && frac >= 0.0 ? frac : 0.0, false, true};
        }

        friend constexpr bool operator==(flex_basis, flex_basis) noexcept = default;
    };

    struct absolute_layout_flags
    {
        std::uint8_t bits{0};

        [[nodiscard]] static constexpr absolute_layout_flags none() noexcept
        {
            return {0U};
        }
        [[nodiscard]] static constexpr absolute_layout_flags x_proportional() noexcept
        {
            return {1U};
        }
        [[nodiscard]] static constexpr absolute_layout_flags y_proportional() noexcept
        {
            return {2U};
        }
        [[nodiscard]] static constexpr absolute_layout_flags position_proportional() noexcept
        {
            return {3U};
        }
        [[nodiscard]] static constexpr absolute_layout_flags width_proportional() noexcept
        {
            return {4U};
        }
        [[nodiscard]] static constexpr absolute_layout_flags height_proportional() noexcept
        {
            return {8U};
        }
        [[nodiscard]] static constexpr absolute_layout_flags size_proportional() noexcept
        {
            return {12U};
        }
        [[nodiscard]] static constexpr absolute_layout_flags all() noexcept
        {
            return {15U};
        }

        [[nodiscard]] constexpr bool has(std::uint8_t mask) const noexcept
        {
            return (bits & mask) == mask;
        }
        [[nodiscard]] constexpr absolute_layout_flags operator|(absolute_layout_flags other) const noexcept
        {
            return {static_cast<std::uint8_t>(bits | other.bits)};
        }
        friend constexpr bool operator==(absolute_layout_flags, absolute_layout_flags) noexcept = default;
    };

    struct shadow_spec
    {
        gfx::paint brush;
        gfx::point offset{0.0, 0.0};
        double radius{0.0};
        double opacity{1.0};
        bool enabled{false};

        friend bool operator==(const shadow_spec&, const shadow_spec&) noexcept = default;
    };

    enum class font_attributes : std::uint8_t
    {
        none = 0,
        bold = 1,
        italic = 2,
        bold_italic = 3
    };

    [[nodiscard]] constexpr font_attributes operator|(font_attributes a, font_attributes b) noexcept
    {
        return static_cast<font_attributes>(static_cast<std::uint8_t>(a) | static_cast<std::uint8_t>(b));
    }

    struct text_span
    {
        std::string text;
        gfx::color text_color{0.0F, 0.0F, 0.0F, 0.0F};
        gfx::color background_color{0.0F, 0.0F, 0.0F, 0.0F};
        double font_size{-1.0};
        font_attributes font_attrs{font_attributes::none};
        std::string font_family;
        double character_spacing{0.0};
        text_decorations decorations{text_decorations::none};

        friend bool operator==(const text_span&, const text_span&) noexcept = default;
    };

    using formatted_text_spans = std::vector<text_span>;
    using double_list = std::vector<double>;

    enum class keyboard_kind : std::uint8_t
    {
        default_kb,
        plain,
        email,
        numeric,
        telephone,
        text,
        url
    };

    enum class image_aspect : std::uint8_t
    {
        aspect_fit,
        aspect_fill,
        fill,
        center
    };

    enum class editor_auto_size : std::uint8_t
    {
        disabled,
        text_changes
    };

    enum class clear_button_visibility : std::uint8_t
    {
        never,
        while_editing
    };

    struct image_source_spec
    {
        std::string source;
        std::string font_glyph;
        std::string font_family;
        double font_size{20.0};
        gfx::color font_color{0.0F, 0.0F, 0.0F, 0.0F};
        bool is_font{false};

        friend bool operator==(const image_source_spec&, const image_source_spec&) noexcept = default;
    };

    struct swipe_item_spec
    {
        std::string text;
        gfx::color background_color{0.0F, 0.0F, 0.0F, 0.0F};
        std::string icon_source;

        friend bool operator==(const swipe_item_spec&, const swipe_item_spec&) noexcept = default;
    };

    using string_list = std::vector<std::string>;
    using swipe_item_list = std::vector<swipe_item_spec>;
    using point_list = std::vector<gfx::point>;

    enum class fill_rule : std::uint8_t
    {
        even_odd,
        non_zero
    };

    enum class pen_line_join : std::uint8_t
    {
        miter,
        bevel,
        round
    };

    enum class pen_line_cap : std::uint8_t
    {
        flat,
        square,
        round
    };

    enum class stretch_mode : std::uint8_t
    {
        none,
        fill,
        uniform,
        uniform_to_fill
    };

    enum class indicator_shape : std::uint8_t
    {
        circle,
        square
    };

    enum class geometry_kind : std::uint8_t
    {
        none,
        rectangle,
        round_rectangle,
        ellipse,
        polygon,
        path_data,
        group
    };

    enum class items_layout_kind : std::uint8_t
    {
        vertical_list,
        horizontal_list,
        vertical_grid,
        horizontal_grid
    };

    struct items_layout_spec
    {
        items_layout_kind kind{items_layout_kind::vertical_list};
        std::int32_t span{1};
        double horizontal_spacing{0.0};
        double vertical_spacing{0.0};

        friend bool operator==(const items_layout_spec&, const items_layout_spec&) = default;
    };

    enum class selection_mode : std::uint8_t
    {
        none,
        single,
        multiple
    };

    enum class item_sizing_strategy : std::uint8_t
    {
        measure_all_items,
        measure_first_item
    };

    enum class items_updating_scroll_mode : std::uint8_t
    {
        keep_items_in_view,
        keep_scroll_offset,
        keep_last_item_in_view
    };

    enum class collection_child_role : std::uint8_t
    {
        item,
        header,
        footer,
        group_header,
        group_footer,
        empty_view
    };

    struct geometry_spec;
    struct geometry_ref
    {
        std::shared_ptr<const geometry_spec> ptr;

        [[nodiscard]] explicit operator bool() const noexcept
        {
            return static_cast<bool>(ptr);
        }
        friend bool operator==(const geometry_ref& a, const geometry_ref& b);
    };

    struct geometry_spec
    {
        geometry_kind kind{geometry_kind::none};
        gfx::rect rect{};
        gfx::point center{};
        double radius_x{0.0};
        double radius_y{0.0};
        gfx::corner_radius corner_radius{0.0};
        point_list points;
        std::string path_data;
        fill_rule rule{fill_rule::even_odd};
        std::vector<geometry_ref> children;
        double stroke_thickness{0.0};

        friend bool operator==(const geometry_spec&, const geometry_spec&) = default;
    };

    [[nodiscard]] inline bool operator==(const geometry_ref& a, const geometry_ref& b)
    {
        if (a.ptr == b.ptr)
        {
            return true;
        }
        if (!a.ptr || !b.ptr)
        {
            return false;
        }
        return *a.ptr == *b.ptr;
    }

    enum class prop_val_kind : std::uint8_t
    {
        none,
        boolean,
        integer,
        floating,
        color,
        thickness,
        corner_radius,
        paint,
        layout_options,
        grid_definitions,
        text_alignment,
        line_break_mode,
        text_decorations,
        layout_orientation,
        flex_direction,
        flex_basis,
        rect,
        absolute_flags,
        shadow,
        formatted_text,
        double_list,
        font_attributes,
        keyboard,
        image_aspect,
        editor_auto_size,
        clear_button_visibility,
        image_source,
        string_list,
        swipe_items,
        fill_rule,
        pen_line_join,
        pen_line_cap,
        stretch_mode,
        indicator_shape,
        point_list,
        geometry,
        items_layout,
        selection_mode,
        item_sizing_strategy,
        items_updating_scroll_mode,
        collection_child_role,
        text,
        command,
        style_ref
    };

    /// Typed compact variant replacing std::any in the property core.
    using prop_value =
        std::variant<std::monostate, bool, std::int32_t, double, gfx::color, gfx::thickness, gfx::corner_radius,
                     gfx::paint, layout_options, grid_length_list, text_alignment, line_break_mode, text_decorations,
                     layout_orientation, flex_direction, flex_basis, gfx::rect, absolute_layout_flags, shadow_spec,
                     formatted_text_spans, double_list, font_attributes, keyboard_kind, image_aspect, editor_auto_size,
                     clear_button_visibility, image_source_spec, string_list, swipe_item_list, fill_rule, pen_line_join,
                     pen_line_cap, stretch_mode, indicator_shape, point_list, geometry_ref, items_layout_spec,
                     selection_mode, item_sizing_strategy, items_updating_scroll_mode, collection_child_role,
                     std::string, command_ptr, style_handle>;

    /// Parses comma-separated GridLength definitions ("Auto, *, 2*, 40").
    [[nodiscard]] std::optional<grid_length_list> try_parse_grid_definitions(std::string_view text);
    [[nodiscard]] std::optional<gfx::thickness> try_parse_thickness(std::string_view text);
    [[nodiscard]] std::optional<gfx::corner_radius> try_parse_corner_radius(std::string_view text);
    [[nodiscard]] std::optional<layout_options> try_parse_layout_options(std::string_view text);
    [[nodiscard]] std::optional<text_alignment> try_parse_text_alignment(std::string_view text) noexcept;
    [[nodiscard]] std::optional<font_attributes> try_parse_font_attributes(std::string_view text) noexcept;
    [[nodiscard]] std::optional<line_break_mode> try_parse_line_break_mode(std::string_view text) noexcept;
    [[nodiscard]] std::optional<text_decorations> try_parse_text_decorations(std::string_view text) noexcept;
    [[nodiscard]] std::optional<layout_orientation> try_parse_orientation(std::string_view text) noexcept;
    [[nodiscard]] std::optional<flex_direction> try_parse_flex_direction(std::string_view text) noexcept;
    [[nodiscard]] std::optional<flex_basis> try_parse_flex_basis(std::string_view text) noexcept;
    [[nodiscard]] std::optional<gfx::rect> try_parse_absolute_bounds(std::string_view text);
    [[nodiscard]] std::optional<absolute_layout_flags> try_parse_absolute_flags(std::string_view text);
    [[nodiscard]] std::optional<double_list> try_parse_double_list(std::string_view text);
    [[nodiscard]] std::optional<gfx::point> try_parse_point(std::string_view text);
    [[nodiscard]] std::optional<image_aspect> try_parse_image_aspect(std::string_view text) noexcept;
    [[nodiscard]] std::optional<editor_auto_size> try_parse_editor_auto_size(std::string_view text) noexcept;
    [[nodiscard]] std::optional<clear_button_visibility> try_parse_clear_button_visibility(std::string_view text) noexcept;
    [[nodiscard]] std::optional<fill_rule> try_parse_fill_rule(std::string_view text) noexcept;
    [[nodiscard]] std::optional<pen_line_join> try_parse_pen_line_join(std::string_view text) noexcept;
    [[nodiscard]] std::optional<pen_line_cap> try_parse_pen_line_cap(std::string_view text) noexcept;
    [[nodiscard]] std::optional<stretch_mode> try_parse_stretch_mode(std::string_view text) noexcept;
    [[nodiscard]] std::optional<indicator_shape> try_parse_indicator_shape(std::string_view text) noexcept;
    [[nodiscard]] std::optional<point_list> try_parse_point_list(std::string_view text);
    [[nodiscard]] std::optional<items_layout_spec> try_parse_items_layout(std::string_view text);
    [[nodiscard]] std::optional<selection_mode> try_parse_selection_mode(std::string_view text) noexcept;
    [[nodiscard]] std::optional<item_sizing_strategy> try_parse_item_sizing_strategy(std::string_view text) noexcept;
    [[nodiscard]] std::optional<items_updating_scroll_mode>
    try_parse_items_updating_scroll_mode(std::string_view text) noexcept;
    [[nodiscard]] std::optional<collection_child_role> try_parse_collection_child_role(std::string_view text) noexcept;
} // namespace natui::core
