#pragma once

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "natui/gfx/geometry.hpp"

namespace natui::gfx
{
    enum class path_op : std::uint8_t
    {
        move,
        line,
        quad,
        cubic,
        close
    };

    /// Fuzz-hardened 2D vector path and SVG path-data parser.
    /// Zero underflow/OOB on empty paths, curves without leading move, huge angles, or malformed SVG strings.
    class path
    {
    public:
        static constexpr std::size_t k_max_operations = 65536;

        bool move_to(double x, double y);
        bool line_to(double x, double y);
        bool quad_to(double cx, double cy, double x, double y);
        bool cubic_to(double c1x, double c1y, double c2x, double c2y, double x, double y);
        bool add_arc(double x, double y, double width, double height, float start_angle, float end_angle, bool cw);
        void close();

        void remove_all_segments_after(std::size_t op_index);
        [[nodiscard]] std::vector<point> flatten(double flatness = 0.5) const;
        [[nodiscard]] rect bounds() const;

        [[nodiscard]] std::size_t operation_count() const noexcept
        {
            return ops_.size();
        }
        [[nodiscard]] std::size_t point_count() const noexcept
        {
            return points_.size();
        }
        [[nodiscard]] std::size_t sub_path_count() const noexcept
        {
            return sub_paths_closed_.size();
        }
        [[nodiscard]] bool is_current_sub_path_closed() const noexcept
        {
            return !sub_paths_closed_.empty() && sub_paths_closed_.back();
        }
        [[nodiscard]] const std::vector<path_op>& operations() const noexcept
        {
            return ops_;
        }
        [[nodiscard]] const std::vector<point>& points() const noexcept
        {
            return points_;
        }

        [[nodiscard]] static std::optional<path> try_parse_svg(std::string_view svg_data);
        [[nodiscard]] static path parse_svg(std::string_view svg_data);

    private:
        std::vector<path_op> ops_;
        std::vector<point> points_;
        std::vector<bool> sub_paths_closed_;
    };
} // namespace natui::gfx
