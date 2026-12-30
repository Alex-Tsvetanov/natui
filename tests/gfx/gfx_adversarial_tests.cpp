#include <gtest/gtest.h>

#include <limits>

#include "natui/gfx/color.hpp"
#include "natui/gfx/paint.hpp"
#include "natui/gfx/path.hpp"

TEST(gfx_adversarial, svg_malformed_inputs_never_crash_or_hang)
{
    // Previously caused heap underflows, empty-stack pops, OOB reads, and infinite loops:
    EXPECT_TRUE(natui::gfx::path::try_parse_svg("Z").has_value());
    EXPECT_EQ(natui::gfx::path::try_parse_svg("Z")->sub_path_count(), 0U);

    EXPECT_FALSE(natui::gfx::path::try_parse_svg("A 10 20 0").has_value());
    EXPECT_FALSE(natui::gfx::path::try_parse_svg("0").has_value());
    EXPECT_FALSE(natui::gfx::path::try_parse_svg("M 0 0 Z 1").has_value());

    natui::gfx::path qpath;
    EXPECT_TRUE(qpath.quad_to(1, 2, 3, 4));
    EXPECT_FALSE(qpath.bounds().is_empty());

    natui::gfx::path cpath;
    EXPECT_TRUE(cpath.cubic_to(1, 2, 3, 4, 5, 6));
    EXPECT_FALSE(cpath.bounds().is_empty());

    natui::gfx::path arc_path;
    EXPECT_TRUE(arc_path.add_arc(0, 0, 50, 50, 1e11F, 1e11F + 90.0F, false));
    EXPECT_FALSE(arc_path.add_arc(0, 0, 50, 50, std::numeric_limits<float>::infinity(), 90.0F, false));

    // Close + remove_all_segments_after on closed subpath (previously erased end())
    auto p = natui::gfx::path::parse_svg("M 0 0 L 10 0 L 10 10 Z");
    EXPECT_TRUE(p.is_current_sub_path_closed());
    p.remove_all_segments_after(1);
    EXPECT_EQ(p.operation_count(), 2U);
    EXPECT_FALSE(p.is_current_sub_path_closed());

    // Implicit L after M
    auto poly = natui::gfx::path::parse_svg("M 0 0 10 0 10 10 Z");
    EXPECT_EQ(poly.operation_count(), 4U);
}

TEST(gfx_adversarial, color_parser_rejects_nan_and_garbage_prefixes)
{
    EXPECT_FALSE(natui::gfx::color::try_parse("rgbFOOBAR(1,2,3)").has_value());
    EXPECT_FALSE(natui::gfx::color::try_parse("hsv(nan, 0, 0)").has_value());
    EXPECT_FALSE(natui::gfx::color::try_parse("rgb(inf, 0, 0)").has_value());

    const auto c = natui::gfx::color::parse("#FF6495ED");
    EXPECT_EQ(c.to_argb(), 0xFF6495EDU);
    EXPECT_EQ(natui::gfx::color::parse("cornflowerblue").to_argb(), 0xFF6495EDU);
}

TEST(gfx_adversarial, svg_path_curves_arcs_bounds_and_flattening)
{
    const auto svg = natui::gfx::path::try_parse_svg(
        "M 10 10 L 40 10 H 60 V 30 C 70 30 80 40 80 50 S 70 70 60 70 Q 40 80 20 70 T 10 40 A 10 10 0 0 1 10 10 Z");
    ASSERT_TRUE(svg.has_value());
    EXPECT_TRUE(svg->is_current_sub_path_closed());
    EXPECT_GT(svg->operation_count(), 6U);

    const auto b = svg->bounds();
    EXPECT_FALSE(b.is_empty());
    EXPECT_TRUE(std::isfinite(b.x) && std::isfinite(b.y));
    EXPECT_GE(b.width, 40.0);
    EXPECT_GE(b.height, 40.0);

    const auto flat = svg->flatten(0.5);
    EXPECT_GT(flat.size(), 4U);
    for (const auto& pt : flat)
    {
        EXPECT_TRUE(std::isfinite(pt.x) && std::isfinite(pt.y));
    }
}

TEST(gfx_adversarial, color_hex_hsl_hsv_and_gradient_paint_roundtrip)
{
    using namespace natui::gfx;

    const auto short_red = color::try_parse("#F00");
    ASSERT_TRUE(short_red.has_value());
    EXPECT_EQ(short_red->to_argb(), 0xFFFF0000U);

    const auto argb4 = color::try_parse("#8F00");
    ASSERT_TRUE(argb4.has_value());
    EXPECT_EQ(argb4->to_argb(), 0x88FF0000U);

    const auto argb8 = color::try_parse("#80112233");
    ASSERT_TRUE(argb8.has_value());
    EXPECT_EQ(argb8->to_argb(), 0x80112233U);
    EXPECT_EQ(argb8->to_hex(true), "#80112233");

    const auto hsv_red = color::from_hsva(0.0F, 1.0F, 1.0F, 1.0F);
    ASSERT_TRUE(hsv_red.has_value());
    EXPECT_EQ(hsv_red->to_argb(), 0xFFFF0000U);

    const auto hsl_red = color::from_hsla(0.0F, 1.0F, 0.5F, 1.0F);
    ASSERT_TRUE(hsl_red.has_value());
    EXPECT_EQ(hsl_red->to_argb(), 0xFFFF0000U);

    linear_gradient_paint lg1{{0.0, 0.0}, {1.0, 1.0}, {gradient_stop{0.0F, colors::red}, gradient_stop{1.0F, colors::blue}}};
    linear_gradient_paint lg2 = lg1;
    EXPECT_EQ(paint{lg1}, paint{lg2});
    EXPECT_FALSE(try_solid_color(paint{lg1}).has_value());
    EXPECT_TRUE(try_solid_color(paint{solid_paint{colors::green}}).has_value());

    radial_gradient_paint rg1{{0.5, 0.5}, 0.5, {gradient_stop{0.0F, colors::white}, gradient_stop{1.0F, colors::black}}};
    EXPECT_NE(paint{lg1}, paint{rg1});
}
