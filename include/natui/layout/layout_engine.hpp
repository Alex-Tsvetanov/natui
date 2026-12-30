#pragma once

#include "natui/gfx/geometry.hpp"
#include "natui/ui/node.hpp"

namespace natui::layout
{
    /// Single-pass constraints-down / sizes-up MAUI layout engine (zero dynamic_cast, zero OS headers).
    [[nodiscard]] gfx::size measure(ui::node& root, double width_constraint, double height_constraint);
    void arrange(ui::node& root, gfx::rect bounds);
    void layout_subtree(ui::node& root, gfx::rect viewport);
} // namespace natui::layout
