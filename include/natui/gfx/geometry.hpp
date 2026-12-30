#pragma once

#include <algorithm>
#include <array>
#include <cmath>

namespace natui::gfx
{
    struct point
    {
        double x = 0.0;
        double y = 0.0;

        friend constexpr bool operator==(point, point) noexcept = default;
    };

    struct size
    {
        double width = 0.0;
        double height = 0.0;

        [[nodiscard]] constexpr bool is_empty() const noexcept
        {
            return width <= 0.0 || height <= 0.0;
        }

        friend constexpr bool operator==(size, size) noexcept = default;
    };

    struct rect
    {
        double x = 0.0;
        double y = 0.0;
        double width = 0.0;
        double height = 0.0;

        [[nodiscard]] constexpr double left() const noexcept
        {
            return x;
        }
        [[nodiscard]] constexpr double top() const noexcept
        {
            return y;
        }
        [[nodiscard]] constexpr double right() const noexcept
        {
            return x + width;
        }
        [[nodiscard]] constexpr double bottom() const noexcept
        {
            return y + height;
        }
        [[nodiscard]] constexpr bool is_empty() const noexcept
        {
            return width <= 0.0 || height <= 0.0;
        }

        [[nodiscard]] constexpr bool contains(point p) const noexcept
        {
            return p.x >= x && p.x <= right() && p.y >= y && p.y <= bottom();
        }

        friend constexpr bool operator==(rect, rect) noexcept = default;
    };

    struct thickness
    {
        double left = 0.0;
        double top = 0.0;
        double right = 0.0;
        double bottom = 0.0;

        constexpr thickness() noexcept = default;
        constexpr explicit thickness(double uniform) noexcept
            : left(uniform), top(uniform), right(uniform), bottom(uniform)
        {
        }
        constexpr thickness(double horizontal, double vertical) noexcept
            : left(horizontal), top(vertical), right(horizontal), bottom(vertical)
        {
        }
        constexpr thickness(double l, double t, double r, double b) noexcept
            : left(l), top(t), right(r), bottom(b)
        {
        }

        [[nodiscard]] constexpr double horizontal() const noexcept
        {
            return left + right;
        }
        [[nodiscard]] constexpr double vertical() const noexcept
        {
            return top + bottom;
        }

        friend constexpr bool operator==(thickness, thickness) noexcept = default;
    };

    struct corner_radius
    {
        double top_left = 0.0;
        double top_right = 0.0;
        double bottom_left = 0.0;
        double bottom_right = 0.0;

        constexpr corner_radius() noexcept = default;
        constexpr explicit corner_radius(double uniform) noexcept
            : top_left(uniform), top_right(uniform), bottom_left(uniform), bottom_right(uniform)
        {
        }
        constexpr corner_radius(double tl, double tr, double bl, double br) noexcept
            : top_left(tl), top_right(tr), bottom_left(bl), bottom_right(br)
        {
        }

        friend constexpr bool operator==(corner_radius, corner_radius) noexcept = default;
    };

    struct matrix3x2
    {
        // Row-major 3x2 affine transform (same layout as System.Numerics.Matrix3x2)
        double m11 = 1.0;
        double m12 = 0.0;
        double m21 = 0.0;
        double m22 = 1.0;
        double m31 = 0.0;
        double m32 = 0.0;

        [[nodiscard]] static constexpr matrix3x2 identity() noexcept
        {
            return {};
        }

        [[nodiscard]] static constexpr matrix3x2 translation(double tx, double ty) noexcept
        {
            return {1.0, 0.0, 0.0, 1.0, tx, ty};
        }

        [[nodiscard]] static constexpr matrix3x2 scale(double sx, double sy) noexcept
        {
            return {sx, 0.0, 0.0, sy, 0.0, 0.0};
        }

        [[nodiscard]] constexpr point transform(point p) const noexcept
        {
            return {p.x * m11 + p.y * m21 + m31, p.x * m12 + p.y * m22 + m32};
        }

        friend constexpr bool operator==(matrix3x2, matrix3x2) noexcept = default;
    };
} // namespace natui::gfx
