#pragma once

#include <optional>
#include <variant>
#include <vector>

#include "natui/gfx/color.hpp"
#include "natui/gfx/geometry.hpp"

namespace natui::gfx
{
    struct solid_paint
    {
        color value;
        friend constexpr bool operator==(solid_paint, solid_paint) noexcept = default;
    };

    struct gradient_stop
    {
        float offset = 0.0F;
        color value;
        friend constexpr bool operator==(gradient_stop, gradient_stop) noexcept = default;
    };

    struct linear_gradient_paint
    {
        point start{0.0, 0.0};
        point end{1.0, 1.0};
        std::vector<gradient_stop> stops;
        friend bool operator==(const linear_gradient_paint&, const linear_gradient_paint&) noexcept = default;
    };

    struct radial_gradient_paint
    {
        point center{0.5, 0.5};
        double radius = 0.5;
        std::vector<gradient_stop> stops;
        friend bool operator==(const radial_gradient_paint&, const radial_gradient_paint&) noexcept = default;
    };

    using paint = std::variant<std::monostate, solid_paint, linear_gradient_paint, radial_gradient_paint>;

    [[nodiscard]] inline std::optional<color> try_solid_color(const paint& p) noexcept
    {
        if (const auto* s = std::get_if<solid_paint>(&p))
        {
            return s->value;
        }
        return std::nullopt;
    }
} // namespace natui::gfx
