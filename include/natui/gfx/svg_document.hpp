#pragma once

#include <filesystem>
#include <optional>
#include <string_view>
#include <vector>

#include "natui/gfx/color.hpp"
#include "natui/gfx/path.hpp"

namespace natui::gfx
{
    struct svg_path_item
    {
        path geom;
        color fill_color{colors::black};
        bool has_fill{true};
        bool even_odd{false};
        color stroke_color{colors::transparent};
        double stroke_width{1.0};
        bool has_stroke{false};
    };

    struct svg_document
    {
        double width{128.0};
        double height{128.0};
        double viewbox_x{0.0};
        double viewbox_y{0.0};
        double viewbox_width{128.0};
        double viewbox_height{128.0};
        std::vector<svg_path_item> items;

        [[nodiscard]] static std::optional<svg_document> try_parse(std::string_view svg_xml);
        [[nodiscard]] static std::optional<svg_document> try_load_file(const std::filesystem::path& svg_path);
    };
} // namespace natui::gfx
