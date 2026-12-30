#include "natui/gfx/path.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <limits>
#include <stdexcept>

namespace natui::gfx
{
    namespace
    {
        constexpr bool all_finite(double a, double b) noexcept
        {
            return std::isfinite(a) && std::isfinite(b);
        }

        void flatten_quad(point p0, point p1, point p2, double tol_sq, std::vector<point>& out, int depth)
        {
            if (depth >= 12)
            {
                out.push_back(p2);
                return;
            }
            const double mx = 0.5 * (p0.x + p2.x);
            const double my = 0.5 * (p0.y + p2.y);
            const double dx = p1.x - mx;
            const double dy = p1.y - my;
            if ((dx * dx + dy * dy) <= tol_sq)
            {
                out.push_back(p2);
                return;
            }
            const point q0{0.5 * (p0.x + p1.x), 0.5 * (p0.y + p1.y)};
            const point q1{0.5 * (p1.x + p2.x), 0.5 * (p1.y + p2.y)};
            const point m{0.5 * (q0.x + q1.x), 0.5 * (q0.y + q1.y)};
            flatten_quad(p0, q0, m, tol_sq, out, depth + 1);
            flatten_quad(m, q1, p2, tol_sq, out, depth + 1);
        }

        void flatten_cubic(point p0, point p1, point p2, point p3, double tol_sq, std::vector<point>& out, int depth)
        {
            if (depth >= 12)
            {
                out.push_back(p3);
                return;
            }
            const double dx1 = p1.x - (p0.x * 2.0 + p3.x) / 3.0;
            const double dy1 = p1.y - (p0.y * 2.0 + p3.y) / 3.0;
            const double dx2 = p2.x - (p0.x + p3.x * 2.0) / 3.0;
            const double dy2 = p2.y - (p0.y + p3.y * 2.0) / 3.0;
            if (std::max(dx1 * dx1 + dy1 * dy1, dx2 * dx2 + dy2 * dy2) <= tol_sq)
            {
                out.push_back(p3);
                return;
            }
            const point p01{0.5 * (p0.x + p1.x), 0.5 * (p0.y + p1.y)};
            const point p12{0.5 * (p1.x + p2.x), 0.5 * (p1.y + p2.y)};
            const point p23{0.5 * (p2.x + p3.x), 0.5 * (p2.y + p3.y)};
            const point p012{0.5 * (p01.x + p12.x), 0.5 * (p01.y + p12.y)};
            const point p123{0.5 * (p12.x + p23.x), 0.5 * (p12.y + p23.y)};
            const point m{0.5 * (p012.x + p123.x), 0.5 * (p012.y + p123.y)};
            flatten_cubic(p0, p01, p012, m, tol_sq, out, depth + 1);
            flatten_cubic(m, p123, p23, p3, tol_sq, out, depth + 1);
        }
    } // namespace

    bool path::move_to(double x, double y)
    {
        if (!all_finite(x, y) || ops_.size() >= k_max_operations)
        {
            return false;
        }
        ops_.push_back(path_op::move);
        points_.push_back({x, y});
        sub_paths_closed_.push_back(false);
        return true;
    }

    bool path::line_to(double x, double y)
    {
        if (!all_finite(x, y) || ops_.size() >= k_max_operations)
        {
            return false;
        }
        if (sub_paths_closed_.empty())
        {
            return move_to(x, y);
        }
        ops_.push_back(path_op::line);
        points_.push_back({x, y});
        return true;
    }

    bool path::quad_to(double cx, double cy, double x, double y)
    {
        if (!all_finite(cx, cy) || !all_finite(x, y) || ops_.size() >= k_max_operations)
        {
            return false;
        }
        if (sub_paths_closed_.empty())
        {
            if (!move_to(0.0, 0.0))
            {
                return false;
            }
        }
        ops_.push_back(path_op::quad);
        points_.push_back({cx, cy});
        points_.push_back({x, y});
        return true;
    }

    bool path::cubic_to(double c1x, double c1y, double c2x, double c2y, double x, double y)
    {
        if (!all_finite(c1x, c1y) || !all_finite(c2x, c2y) || !all_finite(x, y) || ops_.size() >= k_max_operations)
        {
            return false;
        }
        if (sub_paths_closed_.empty())
        {
            if (!move_to(0.0, 0.0))
            {
                return false;
            }
        }
        ops_.push_back(path_op::cubic);
        points_.push_back({c1x, c1y});
        points_.push_back({c2x, c2y});
        points_.push_back({x, y});
        return true;
    }

    bool path::add_arc(double x, double y, double width, double height, float start_angle, float end_angle, bool cw)
    {
        if (!all_finite(x, y) || !all_finite(width, height) || !std::isfinite(start_angle) ||
            !std::isfinite(end_angle) || width <= 0.0 || height <= 0.0)
        {
            return false;
        }

        // O(1) modular angle normalization (never infinite-loops on 1e11F / -inf!).
        auto norm_deg = [](double deg) {
            double r = std::fmod(deg, 360.0);
            if (r < 0.0)
            {
                r += 360.0;
            }
            return r;
        };

        const double s_deg = norm_deg(start_angle);
        const double e_deg = norm_deg(end_angle);
        double sweep = cw ? (s_deg - e_deg) : (e_deg - s_deg);
        if (sweep <= 0.0)
        {
            sweep += 360.0;
        }
        if (cw)
        {
            sweep = -sweep;
        }

        const double rx = width * 0.5;
        const double ry = height * 0.5;
        const double cx = x + rx;
        const double cy = y + ry;
        constexpr double k_deg_to_rad = std::numbers::pi / 180.0;

        const int segments = std::max(1, static_cast<int>(std::ceil(std::abs(sweep) / 45.0)));
        const double step = (sweep * k_deg_to_rad) / static_cast<double>(segments);
        const double start_rad = s_deg * k_deg_to_rad;

        const double sx = cx + rx * std::cos(start_rad);
        const double sy = cy - ry * std::sin(start_rad);
        if (!move_to(sx, sy))
        {
            return false;
        }
        for (int i = 1; i <= segments; ++i)
        {
            const double a = start_rad + step * static_cast<double>(i);
            if (!line_to(cx + rx * std::cos(a), cy - ry * std::sin(a)))
            {
                return false;
            }
        }
        return true;
    }

    void path::close()
    {
        // Guard against closing an empty path (fixes heap underflow begin() - 1!).
        if (sub_paths_closed_.empty() || sub_paths_closed_.back())
        {
            return;
        }
        sub_paths_closed_.back() = true;
        if (ops_.size() < k_max_operations)
        {
            ops_.push_back(path_op::close);
        }
    }

    void path::remove_all_segments_after(std::size_t op_index)
    {
        if (op_index + 1 >= ops_.size())
        {
            return;
        }
        ops_.resize(op_index + 1);
        std::size_t pts = 0;
        sub_paths_closed_.clear();
        for (const path_op op : ops_)
        {
            switch (op)
            {
                case path_op::move:
                    ++pts;
                    sub_paths_closed_.push_back(false);
                    break;
                case path_op::line:
                    ++pts;
                    break;
                case path_op::quad:
                    pts += 2;
                    break;
                case path_op::cubic:
                    pts += 3;
                    break;
                case path_op::close:
                    if (!sub_paths_closed_.empty())
                    {
                        sub_paths_closed_.back() = true;
                    }
                    break;
            }
        }
        if (pts < points_.size())
        {
            points_.resize(pts);
        }
    }

    std::vector<point> path::flatten(double flatness) const
    {
        std::vector<point> out;
        if (points_.empty())
        {
            return out;
        }
        const double tol = (std::isfinite(flatness) && flatness > 1e-4) ? flatness : 0.5;
        const double tol_sq = tol * tol;

        std::size_t pidx = 0;
        point current{0.0, 0.0};
        point sub_start{0.0, 0.0};

        for (const path_op op : ops_)
        {
            switch (op)
            {
                case path_op::move:
                    if (pidx >= points_.size())
                    {
                        return out;
                    }
                    current = points_[pidx++];
                    sub_start = current;
                    out.push_back(current);
                    break;
                case path_op::line:
                    if (pidx >= points_.size())
                    {
                        return out;
                    }
                    current = points_[pidx++];
                    out.push_back(current);
                    break;
                case path_op::quad:
                    if (pidx + 1 >= points_.size())
                    {
                        return out;
                    }
                    {
                        const point c = points_[pidx++];
                        const point end = points_[pidx++];
                        flatten_quad(current, c, end, tol_sq, out, 0);
                        current = end;
                    }
                    break;
                case path_op::cubic:
                    if (pidx + 2 >= points_.size())
                    {
                        return out;
                    }
                    {
                        const point c1 = points_[pidx++];
                        const point c2 = points_[pidx++];
                        const point end = points_[pidx++];
                        flatten_cubic(current, c1, c2, end, tol_sq, out, 0);
                        current = end;
                    }
                    break;
                case path_op::close:
                    if (current.x != sub_start.x || current.y != sub_start.y)
                    {
                        out.push_back(sub_start);
                    }
                    current = sub_start;
                    break;
            }
        }
        return out;
    }

    rect path::bounds() const
    {
        const auto flat = flatten(0.5);
        if (flat.empty())
        {
            return {};
        }
        double min_x = std::numeric_limits<double>::infinity();
        double min_y = std::numeric_limits<double>::infinity();
        double max_x = -std::numeric_limits<double>::infinity();
        double max_y = -std::numeric_limits<double>::infinity();
        for (const point p : flat)
        {
            min_x = std::min(min_x, p.x);
            min_y = std::min(min_y, p.y);
            max_x = std::max(max_x, p.x);
            max_y = std::max(max_y, p.y);
        }
        return {min_x, min_y, max_x - min_x, max_y - min_y};
    }

    path path::parse_svg(std::string_view svg_data)
    {
        if (auto parsed = try_parse_svg(svg_data))
        {
            return *parsed;
        }
        throw std::invalid_argument("Invalid SVG path data");
    }
} // namespace natui::gfx
