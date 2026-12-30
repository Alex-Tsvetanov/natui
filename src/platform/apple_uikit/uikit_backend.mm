#import <CoreGraphics/CoreGraphics.h>
#import <CoreImage/CoreImage.h>
#import <CoreText/CoreText.h>
#import <Foundation/Foundation.h>
#import <QuartzCore/QuartzCore.h>
#import <UIKit/UIKit.h>
#import <WebKit/WebKit.h>
#import <objc/message.h>

#if TARGET_OS_MACCATALYST
#    include <dlfcn.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <mutex>
#include <numbers>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_set>
#include <vector>

#include "natui/core/charconv_sv.hpp"
#include "natui/core/schema.hpp"
#include "natui/core/utf8.hpp"
#include "natui/gfx/color.hpp"
#include "natui/gfx/path.hpp"
#include "natui/gfx/svg_document.hpp"
#include "natui/hosting/backend.hpp"
#include "natui/layout/layout_engine.hpp"
#include "natui/os/boundaries.hpp"
#include "natui/ui/node.hpp"

namespace natui_uikit_detail
{
    [[nodiscard]] inline UIColor* to_ui_col(natui::gfx::color c)
    {
        return [UIColor colorWithRed:static_cast<CGFloat>(c.r)
                               green:static_cast<CGFloat>(c.g)
                                blue:static_cast<CGFloat>(c.b)
                               alpha:static_cast<CGFloat>(c.a)];
    }

    [[nodiscard]] inline CGLineJoin to_cg_line_join(natui::core::pen_line_join j) noexcept
    {
        switch (j)
        {
            case natui::core::pen_line_join::miter:
                return kCGLineJoinMiter;
            case natui::core::pen_line_join::bevel:
                return kCGLineJoinBevel;
            case natui::core::pen_line_join::round:
                return kCGLineJoinRound;
        }
        return kCGLineJoinMiter;
    }

    [[nodiscard]] inline CGLineCap to_cg_line_cap(natui::core::pen_line_cap c) noexcept
    {
        switch (c)
        {
            case natui::core::pen_line_cap::flat:
                return kCGLineCapButt;
            case natui::core::pen_line_cap::square:
                return kCGLineCapSquare;
            case natui::core::pen_line_cap::round:
                return kCGLineCapRound;
        }
        return kCGLineCapButt;
    }

    [[nodiscard]] inline CGFloat native_display_scale() noexcept
    {
#if TARGET_OS_MACCATALYST
        return 2.0;
#else
        return 3.0;
#endif
    }

    [[nodiscard]] inline CGPathRef create_continuous_capsule_path(CGRect rect) noexcept
    {
        const CGFloat w = rect.size.width;
        const CGFloat h = rect.size.height;
        if (w <= 0.0 || h <= 0.0)
        {
            return CGPathCreateWithRect(CGRectZero, nullptr);
        }
        const CGFloat r = h * 0.5;
        constexpr CGFloat k_pi = std::numbers::pi_v<CGFloat>;
        constexpr CGFloat k_half_pi = k_pi * 0.5;
#if !TARGET_OS_MACCATALYST
        constexpr CGFloat k_p0 = 1.828022;
        constexpr CGFloat k_c1 = 0.928152;
        constexpr CGFloat k_a = 37.095703 * (k_pi / 180.0);
        constexpr CGFloat k_sin_a = 0.60314842;
        constexpr CGFloat k_cos_a = 0.79762897;
        constexpr CGFloat k_l = 0.329287;
        constexpr CGFloat k_r_arc = 1.003625;
#else
        constexpr CGFloat k_p0 = 18.5 / 12.0;
        constexpr CGFloat k_c1 = 0.85508;
        constexpr CGFloat k_a = 42.056 * (k_pi / 180.0);
        constexpr CGFloat k_sin_a = 0.66985745;
        constexpr CGFloat k_cos_a = 0.74248973;
        constexpr CGFloat k_l = 0.34977;
        constexpr CGFloat k_r_arc = 1.0;
#endif
        if (w < (2.0 * r * 1.1) - 1e-4)
        {
            const CGFloat rr = std::min(r, w * 0.5);
            return CGPathCreateWithRoundedRect(rect, rr, rr, nullptr);
        }
        const CGFloat p0 = std::min(k_p0, w / (2.0 * r));
        const CGFloat c1 = k_c1 * (p0 / k_p0);
        const CGFloat r_arc = k_r_arc * r;
        const CGFloat p3x = r_arc * (1.0 - k_sin_a);
        const CGFloat p3y = r - (r_arc * k_cos_a);
        const CGFloat c2x = p3x + (k_l * r * k_cos_a);
        const CGFloat c2y = p3y - (k_l * r * k_sin_a);

        const CGFloat x0 = CGRectGetMinX(rect);
        const CGFloat x1 = CGRectGetMaxX(rect);
        const CGFloat y0 = CGRectGetMinY(rect);
        const CGFloat y1 = CGRectGetMaxY(rect);
        const CGFloat ym = CGRectGetMidY(rect);

        CGMutablePathRef const path = CGPathCreateMutable();
        CGPathMoveToPoint(path, nullptr, x0 + (p0 * r), y0);
        CGPathAddLineToPoint(path, nullptr, x1 - (p0 * r), y0);
        CGPathAddCurveToPoint(path, nullptr, x1 - (c1 * r), y0, x1 - c2x, y0 + c2y, x1 - p3x, y0 + p3y);
        CGPathAddArc(path, nullptr, x1 - r_arc, ym, r_arc, -(k_half_pi - k_a), k_half_pi - k_a, false);
        CGPathAddCurveToPoint(path, nullptr, x1 - c2x, y1 - c2y, x1 - (c1 * r), y1, x1 - (p0 * r), y1);
        CGPathAddLineToPoint(path, nullptr, x0 + (p0 * r), y1);
        CGPathAddCurveToPoint(path, nullptr, x0 + (c1 * r), y1, x0 + c2x, y1 - c2y, x0 + p3x, y1 - p3y);
        CGPathAddArc(path, nullptr, x0 + r_arc, ym, r_arc, k_half_pi + k_a, (k_pi + k_half_pi) - k_a, false);
        CGPathAddCurveToPoint(path, nullptr, x0 + c2x, y0 + c2y, x0 + (c1 * r), y0, x0 + (p0 * r), y0);
        CGPathCloseSubpath(path);
        return path;
    }

    [[nodiscard]] inline CGPathRef create_rounded_rect_path(CGRect rect, natui::gfx::corner_radius cr) noexcept
    {
        const CGFloat w = rect.size.width;
        const CGFloat h = rect.size.height;
        if (w <= 0.0 || h <= 0.0)
        {
            return CGPathCreateMutable();
        }
        const CGFloat max_r = std::min(w, h) * 0.5;
        const CGFloat tl = std::clamp<CGFloat>(static_cast<CGFloat>(cr.top_left), 0.0, max_r);
        const CGFloat tr = std::clamp<CGFloat>(static_cast<CGFloat>(cr.top_right), 0.0, max_r);
        const CGFloat br = std::clamp<CGFloat>(static_cast<CGFloat>(cr.bottom_right), 0.0, max_r);
        const CGFloat bl = std::clamp<CGFloat>(static_cast<CGFloat>(cr.bottom_left), 0.0, max_r);
        const CGFloat x = rect.origin.x;
        const CGFloat y = rect.origin.y;
        constexpr CGFloat k_ratio = 0.551784777779014;
        const CGFloat tl_co = tl - (tl * k_ratio);
        const CGFloat tr_co = tr - (tr * k_ratio);
        const CGFloat br_co = br - (br * k_ratio);
        const CGFloat bl_co = bl - (bl * k_ratio);

        CGMutablePathRef path = CGPathCreateMutable();
        CGPathMoveToPoint(path, nullptr, x, y + tl);
        if (tl > 0.0)
        {
            CGPathAddCurveToPoint(path, nullptr, x, y + tl_co, x + tl_co, y, x + tl, y);
        }
        CGPathAddLineToPoint(path, nullptr, x + w - tr, y);
        if (tr > 0.0)
        {
            CGPathAddCurveToPoint(path, nullptr, x + w - tr_co, y, x + w, y + tr_co, x + w, y + tr);
        }
        CGPathAddLineToPoint(path, nullptr, x + w, y + h - br);
        if (br > 0.0)
        {
            CGPathAddCurveToPoint(path, nullptr, x + w, y + h - br_co, x + w - br_co, y + h, x + w - br, y + h);
        }
        CGPathAddLineToPoint(path, nullptr, x + bl, y + h);
        if (bl > 0.0)
        {
            CGPathAddCurveToPoint(path, nullptr, x + bl_co, y + h, x, y + h - bl_co, x, y + h - bl);
        }
        CGPathCloseSubpath(path);
        return path;
    }

    inline void append_maui_ellipse(CGMutablePathRef path, CGRect rect) noexcept
    {
        constexpr CGFloat k_ratio = 0.551784777779014;
        const CGFloat rx = rect.size.width * 0.5;
        const CGFloat ry = rect.size.height * 0.5;
        const CGFloat ox = rx * k_ratio;
        const CGFloat oy = ry * k_ratio;
        const CGFloat min_x = CGRectGetMinX(rect);
        const CGFloat min_y = CGRectGetMinY(rect);
        const CGFloat max_x = CGRectGetMaxX(rect);
        const CGFloat max_y = CGRectGetMaxY(rect);
        const CGFloat mid_x = CGRectGetMidX(rect);
        const CGFloat mid_y = CGRectGetMidY(rect);

        CGPathMoveToPoint(path, nullptr, min_x, mid_y);
        CGPathAddCurveToPoint(path, nullptr, min_x, mid_y - oy, mid_x - ox, min_y, mid_x, min_y);
        CGPathAddCurveToPoint(path, nullptr, mid_x + ox, min_y, max_x, mid_y - oy, max_x, mid_y);
        CGPathAddCurveToPoint(path, nullptr, max_x, mid_y + oy, mid_x + ox, max_y, mid_x, max_y);
        CGPathAddCurveToPoint(path, nullptr, mid_x - ox, max_y, min_x, mid_y + oy, min_x, mid_y);
        CGPathCloseSubpath(path);
    }

    inline CGRect maui_transform_ellipse_rect(CGRect path_rect, CGRect view_rect) noexcept
    {
        // Mirrors Microsoft.Maui.Controls.Shapes.Ellipse.GetPath() (built from view bounds)
        // followed by Shape.TransformPathForBounds (Stretch.Fill into dirtyRect), calling
        // PathF.GetBoundsByFlattening(1.0f) on PathF.AppendEllipse's 4 float cubic segments
        // via 3rd-order forward differences.
        // Disable FMA contraction so float DeCasteljau steps match .NET JIT rounding;
        // 3rd-order forward differences amplify a 1-ULP difference across num_pts steps.
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
        constexpr float k_ratio = 0.551784777779014F;
        constexpr float flatness = 1.0F;
        const float x = static_cast<float>(path_rect.origin.x);
        const float y = static_cast<float>(path_rect.origin.y);
        const float w = static_cast<float>(path_rect.size.width);
        const float h = static_cast<float>(path_rect.size.height);
        if (w <= 0.0F || h <= 0.0F)
        {
            return view_rect;
        }
        const float min_x = x;
        const float min_y = y;
        const float max_x = min_x + w;
        const float max_y = min_y + h;
        const float mid_x = min_x + (w * 0.5F);
        const float mid_y = min_y + (h * 0.5F);
        const float ox = (w * 0.5F) * k_ratio;
        const float oy = (h * 0.5F) * k_ratio;

        struct vec2f
        {
            float x;
            float y;
        };
        const std::array<vec2f, 13> pts = {{
            {min_x, mid_y},
            {min_x, mid_y - oy},
            {mid_x - ox, min_y},
            {mid_x, min_y},
            {mid_x + ox, min_y},
            {max_x, mid_y - oy},
            {max_x, mid_y},
            {max_x, mid_y + oy},
            {mid_x + ox, max_y},
            {mid_x, max_y},
            {mid_x - ox, max_y},
            {min_x, mid_y + oy},
            {min_x, mid_y},
        }};

        float l = pts[0].x;
        float t = pts[0].y;
        float r = l;
        float b = t;
        auto include_pt = [&](vec2f p) noexcept {
            l = std::min(l, p.x);
            t = std::min(t, p.y);
            r = std::max(r, p.x);
            b = std::max(b, p.y);
        };
        auto de_casteljau = [&](std::size_t idx, float u) noexcept -> vec2f {
            const float s = 1.0F - u;
            const auto lerp = [s, u](vec2f a, vec2f c) noexcept -> vec2f {
                return {(s * a.x) + (u * c.x), (s * a.y) + (u * c.y)};
            };
            const vec2f v0 = lerp(pts[idx], pts[idx + 1]);
            const vec2f v1 = lerp(pts[idx + 1], pts[idx + 2]);
            const vec2f v2 = lerp(pts[idx + 2], pts[idx + 3]);
            return lerp(lerp(v0, v1), lerp(v1, v2));
        };

        for (std::size_t seg = 0; seg < 4; ++seg)
        {
            const std::size_t idx = seg * 3;
            double r_curve = 0.0;
            for (std::size_t i = idx + 1; i <= idx + 2; ++i)
            {
                const float dx = ((pts[i - 1].x + pts[i + 1].x) * 0.5F) - pts[i].x;
                const float dy = ((pts[i - 1].y + pts[i + 1].y) * 0.5F) - pts[i].y;
                const double len = static_cast<double>(std::sqrt((dx * dx) + (dy * dy)));
                if (len > r_curve)
                {
                    r_curve = len;
                }
            }
            if (r_curve <= 0.5 * static_cast<double>(flatness))
            {
                include_pt(pts[idx + 3]);
                continue;
            }
            int num_pts = static_cast<int>(std::sqrt(r_curve / static_cast<double>(flatness))) + 3;
            num_pts = std::min(num_pts, 1000);
            const float d = 1.0F / static_cast<float>(num_pts);
            std::array<vec2f, 4> v{};
            v[0] = pts[idx];
            for (int i = 1; i <= 3; ++i)
            {
                v[static_cast<std::size_t>(i)] = de_casteljau(idx, static_cast<float>(i) * d);
                include_pt(v[static_cast<std::size_t>(i)]);
            }
            for (int i = 1; i <= 3; ++i)
            {
                for (int k = 0; k <= 3 - i; ++k)
                {
                    const auto ku = static_cast<std::size_t>(k);
                    v[ku] = {v[ku + 1].x - v[ku].x, v[ku + 1].y - v[ku].y};
                }
            }
            for (int i = 4; i <= num_pts; ++i)
            {
                for (int k = 1; k <= 3; ++k)
                {
                    const auto ku = static_cast<std::size_t>(k);
                    v[ku] = {v[ku].x + v[ku - 1].x, v[ku].y + v[ku - 1].y};
                }
                include_pt(v[3]);
            }
        }

        const float pw = r - l;
        const float ph = b - t;
        if (pw <= 0.0F || ph <= 0.0F || !std::isfinite(pw) || !std::isfinite(ph))
        {
            return view_rect;
        }
        const float sx = static_cast<float>(view_rect.size.width / static_cast<double>(pw));
        const float sy = static_cast<float>(view_rect.size.height / static_cast<double>(ph));
        const float tx = static_cast<float>(view_rect.origin.x - (static_cast<double>(sx) * static_cast<double>(l)));
        const float ty = static_cast<float>(view_rect.origin.y - (static_cast<double>(sy) * static_cast<double>(t)));
        return CGRectMake(static_cast<CGFloat>((x * sx) + tx), static_cast<CGFloat>((y * sy) + ty),
                          static_cast<CGFloat>(w * sx), static_cast<CGFloat>(h * sy));
    }

    inline void append_maui_rounded_rect(CGMutablePathRef path, CGRect rect, CGFloat cr) noexcept
    {
        constexpr CGFloat k_ratio = 0.551784777779014;
        const CGFloat r = std::clamp<CGFloat>(cr, 0.0, std::min(rect.size.width, rect.size.height) * 0.5);
        const CGFloat ho = r * k_ratio;
        const CGFloat co = r - ho;
        const CGFloat min_x = CGRectGetMinX(rect);
        const CGFloat min_y = CGRectGetMinY(rect);
        const CGFloat max_x = CGRectGetMaxX(rect);
        const CGFloat max_y = CGRectGetMaxY(rect);

        CGPathMoveToPoint(path, nullptr, min_x, min_y + r);
        CGPathAddCurveToPoint(path, nullptr, min_x, min_y + co, min_x + co, min_y, min_x + r, min_y);
        CGPathAddLineToPoint(path, nullptr, max_x - r, min_y);
        CGPathAddCurveToPoint(path, nullptr, max_x - co, min_y, max_x, min_y + co, max_x, min_y + r);
        CGPathAddLineToPoint(path, nullptr, max_x, max_y - r);
        CGPathAddCurveToPoint(path, nullptr, max_x, max_y - co, max_x - co, max_y, max_x - r, max_y);
        CGPathAddLineToPoint(path, nullptr, min_x + r, max_y);
        CGPathAddCurveToPoint(path, nullptr, min_x + co, max_y, min_x, max_y - co, min_x, max_y - r);
        CGPathCloseSubpath(path);
    }

    inline void append_svg_path_to_cgpath(CGMutablePathRef dst, const natui::gfx::path& p,
                                          CGAffineTransform xform) noexcept
    {
        const auto& ops = p.operations();
        const auto& pts = p.points();
        std::size_t idx = 0;
        for (const auto op : ops)
        {
            switch (op)
            {
                case natui::gfx::path_op::move:
                    if (idx < pts.size())
                    {
                        CGPathMoveToPoint(dst, &xform, static_cast<CGFloat>(pts[idx].x),
                                          static_cast<CGFloat>(pts[idx].y));
                        ++idx;
                    }
                    break;
                case natui::gfx::path_op::line:
                    if (idx < pts.size())
                    {
                        CGPathAddLineToPoint(dst, &xform, static_cast<CGFloat>(pts[idx].x),
                                             static_cast<CGFloat>(pts[idx].y));
                        ++idx;
                    }
                    break;
                case natui::gfx::path_op::quad:
                    if (idx + 1 < pts.size())
                    {
                        CGPathAddQuadCurveToPoint(dst, &xform, static_cast<CGFloat>(pts[idx].x),
                                                  static_cast<CGFloat>(pts[idx].y),
                                                  static_cast<CGFloat>(pts[idx + 1].x),
                                                  static_cast<CGFloat>(pts[idx + 1].y));
                        idx += 2;
                    }
                    break;
                case natui::gfx::path_op::cubic:
                    if (idx + 2 < pts.size())
                    {
                        CGPathAddCurveToPoint(dst, &xform, static_cast<CGFloat>(pts[idx].x),
                                              static_cast<CGFloat>(pts[idx].y), static_cast<CGFloat>(pts[idx + 1].x),
                                              static_cast<CGFloat>(pts[idx + 1].y),
                                              static_cast<CGFloat>(pts[idx + 2].x),
                                              static_cast<CGFloat>(pts[idx + 2].y));
                        idx += 3;
                    }
                    break;
                case natui::gfx::path_op::close:
                    CGPathCloseSubpath(dst);
                    break;
            }
        }
    }

    inline void append_geometry_to_cgpath(CGMutablePathRef dst, const natui::core::geometry_spec& g, CGRect bounds,
                                          CGFloat stroke_inset)
    {
        switch (g.kind)
        {
            case natui::core::geometry_kind::none:
                break;
            case natui::core::geometry_kind::rectangle:
            {
                const CGRect r = (g.rect.width > 0.0 || g.rect.height > 0.0)
                                     ? CGRectMake(static_cast<CGFloat>(g.rect.x), static_cast<CGFloat>(g.rect.y),
                                                  static_cast<CGFloat>(g.rect.width),
                                                  static_cast<CGFloat>(g.rect.height))
                                     : CGRectInset(bounds, stroke_inset, stroke_inset);
                if (r.size.width > 0.0 && r.size.height > 0.0)
                {
                    CGPathAddRect(dst, nullptr, r);
                }
                break;
            }
            case natui::core::geometry_kind::round_rectangle:
            {
                const CGRect r = (g.rect.width > 0.0 || g.rect.height > 0.0)
                                     ? CGRectMake(static_cast<CGFloat>(g.rect.x), static_cast<CGFloat>(g.rect.y),
                                                  static_cast<CGFloat>(g.rect.width),
                                                  static_cast<CGFloat>(g.rect.height))
                                     : CGRectInset(bounds, stroke_inset, stroke_inset);
                const natui::gfx::corner_radius cr{
                    std::max(0.0, g.corner_radius.top_left - static_cast<double>(stroke_inset)),
                    std::max(0.0, g.corner_radius.top_right - static_cast<double>(stroke_inset)),
                    std::max(0.0, g.corner_radius.bottom_left - static_cast<double>(stroke_inset)),
                    std::max(0.0, g.corner_radius.bottom_right - static_cast<double>(stroke_inset))};
                CGPathRef const rp = create_rounded_rect_path(r, cr);
                CGPathAddPath(dst, nullptr, rp);
                CGPathRelease(rp);
                break;
            }
            case natui::core::geometry_kind::ellipse:
            {
                CGRect er = CGRectZero;
                if (g.radius_x > 0.0 || g.radius_y > 0.0)
                {
                    er = CGRectMake(static_cast<CGFloat>(g.center.x - g.radius_x),
                                    static_cast<CGFloat>(g.center.y - g.radius_y),
                                    static_cast<CGFloat>(g.radius_x * 2.0),
                                    static_cast<CGFloat>(g.radius_y * 2.0));
                }
                else
                {
                    er = CGRectInset(bounds, stroke_inset, stroke_inset);
                }
                if (er.size.width > 0.0 && er.size.height > 0.0)
                {
                    append_maui_ellipse(dst, er);
                }
                break;
            }
            case natui::core::geometry_kind::polygon:
            {
                if (!g.points.empty())
                {
                    CGPathMoveToPoint(dst, nullptr, static_cast<CGFloat>(g.points[0].x),
                                      static_cast<CGFloat>(g.points[0].y));
                    for (std::size_t i = 1; i < g.points.size(); ++i)
                    {
                        CGPathAddLineToPoint(dst, nullptr, static_cast<CGFloat>(g.points[i].x),
                                             static_cast<CGFloat>(g.points[i].y));
                    }
                    CGPathCloseSubpath(dst);
                }
                break;
            }
            case natui::core::geometry_kind::path_data:
            {
                if (const auto parsed = natui::gfx::path::try_parse_svg(g.path_data))
                {
                    append_svg_path_to_cgpath(dst, *parsed, CGAffineTransformIdentity);
                }
                break;
            }
            case natui::core::geometry_kind::group:
            {
                for (const auto& sub : g.children)
                {
                    if (sub.ptr)
                    {
                        append_geometry_to_cgpath(dst, *sub.ptr, bounds, stroke_inset);
                    }
                }
                break;
            }
        }
    }

    [[nodiscard]] inline CGPathRef build_geometry_cgpath(const natui::core::geometry_spec& g, CGRect bounds,
                                                         CGFloat stroke_inset)
    {
        CGMutablePathRef dst = CGPathCreateMutable();
        append_geometry_to_cgpath(dst, g, bounds, stroke_inset);
        return dst;
    }

    inline void draw_paint_gradient(CGContextRef ctx, const natui::gfx::paint& pt, CGRect b)
    {
        CGColorSpaceRef const cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        if (cs == nullptr)
        {
            return;
        }
        auto draw_stops = [&](const std::vector<natui::gfx::gradient_stop>& stops, bool radial,
                              natui::gfx::point p0_rel, natui::gfx::point p1_rel, double rad_ratio) {
            if (stops.empty())
            {
                return;
            }
            NSMutableArray* const cols = [NSMutableArray arrayWithCapacity:stops.size()];
            std::vector<CGFloat> locs;
            locs.reserve(stops.size());
            for (const auto& s : stops)
            {
                [cols addObject:(__bridge id)to_ui_col(s.value).CGColor];
                locs.push_back(static_cast<CGFloat>(s.offset));
            }
            CGGradientRef const grad = CGGradientCreateWithColors(cs, (__bridge CFArrayRef)cols, locs.data());
            if (grad != nullptr)
            {
                const CGGradientDrawingOptions opts =
                    kCGGradientDrawsBeforeStartLocation | kCGGradientDrawsAfterEndLocation;
                if (radial)
                {
                    const CGPoint c = CGPointMake(b.origin.x + static_cast<CGFloat>(p0_rel.x) * b.size.width,
                                                  b.origin.y + static_cast<CGFloat>(p0_rel.y) * b.size.height);
                    const CGFloat rad = static_cast<CGFloat>(rad_ratio) * std::max(b.size.width, b.size.height);
                    CGContextDrawRadialGradient(ctx, grad, c, 0.0, c, rad, opts);
                }
                else
                {
                    const CGPoint p0 = CGPointMake(b.origin.x + static_cast<CGFloat>(p0_rel.x) * b.size.width,
                                                   b.origin.y + static_cast<CGFloat>(p0_rel.y) * b.size.height);
                    const CGPoint p1 = CGPointMake(b.origin.x + static_cast<CGFloat>(p1_rel.x) * b.size.width,
                                                   b.origin.y + static_cast<CGFloat>(p1_rel.y) * b.size.height);
                    CGContextDrawLinearGradient(ctx, grad, p0, p1, opts);
                }
                CGGradientRelease(grad);
            }
        };
        if (const auto* lg = std::get_if<natui::gfx::linear_gradient_paint>(&pt))
        {
            draw_stops(lg->stops, false, lg->start, lg->end, 0.0);
        }
        else if (const auto* rg = std::get_if<natui::gfx::radial_gradient_paint>(&pt))
        {
            draw_stops(rg->stops, true, rg->center, rg->center, rg->radius);
        }
        CGColorSpaceRelease(cs);
    }

#if !TARGET_OS_MACCATALYST
    [[nodiscard]] inline std::uint8_t agx_quantize_q16(long q16) noexcept
    {
        const long clamped = std::clamp(q16, 0L, 4080L);
        const long k = clamped >> 4;
        const long rem = clamped & 15L;
        if (rem < 8L)
        {
            return static_cast<std::uint8_t>(k);
        }
        if (rem > 8L)
        {
            return static_cast<std::uint8_t>(std::min(k + 1L, 255L));
        }
        return static_cast<std::uint8_t>((k < 128L) ? (k + 1L) : k);
    }
#endif

    [[nodiscard]] CGImageRef create_bilinear_upscaled_cgimage(CGImageRef src_cg, int dst_w, int dst_h, double dx0,
                                                              double dy0, double dw, double dh,
                                                              bool clip_to_draw_rect = false,
                                                              bool soft_edge_coverage = false,
                                                              const double* opaque_bg = nullptr)
    {
        if (src_cg == nullptr || dst_w <= 0 || dst_h <= 0 || dst_w > 8192 || dst_h > 8192 || dw <= 0.0 || dh <= 0.0)
        {
            return nullptr;
        }
        const int src_w = static_cast<int>(CGImageGetWidth(src_cg));
        const int src_h = static_cast<int>(CGImageGetHeight(src_cg));
        if (src_w <= 0 || src_h <= 0 || src_w > 8192 || src_h > 8192)
        {
            return nullptr;
        }
        CGColorSpaceRef const cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        if (cs == nullptr)
        {
            return nullptr;
        }
        const std::size_t src_stride = static_cast<std::size_t>(src_w) * 4U;
        std::vector<std::uint8_t> src_buf(src_stride * static_cast<std::size_t>(src_h), 0U);
        constexpr CGBitmapInfo k_bitmap_info =
            static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedLast) | kCGBitmapByteOrder32Big;
        CGContextRef const src_ctx = CGBitmapContextCreate(src_buf.data(), static_cast<std::size_t>(src_w),
                                                           static_cast<std::size_t>(src_h), 8U, src_stride, cs,
                                                           k_bitmap_info);
        if (src_ctx == nullptr)
        {
            CGColorSpaceRelease(cs);
            return nullptr;
        }
        CGContextSetBlendMode(src_ctx, kCGBlendModeCopy);
        CGContextSetInterpolationQuality(src_ctx, kCGInterpolationNone);
        CGContextDrawImage(src_ctx,
                           CGRectMake(0.0, 0.0, static_cast<CGFloat>(src_w), static_cast<CGFloat>(src_h)), src_cg);
        CGContextRelease(src_ctx);

        const std::size_t dst_stride = static_cast<std::size_t>(dst_w) * 4U;
        std::vector<std::uint8_t> dst_buf(dst_stride * static_cast<std::size_t>(dst_h), 0U);
        std::vector<int> x0_lut(static_cast<std::size_t>(dst_w));
        std::vector<int> x1_lut(static_cast<std::size_t>(dst_w));
        std::vector<double> fx_lut(static_cast<std::size_t>(dst_w));
        std::vector<std::uint8_t> cov_x_lut(clip_to_draw_rect ? static_cast<std::size_t>(dst_w) : 0U, 1U);
        std::vector<double> soft_cov_x_lut(soft_edge_coverage ? static_cast<std::size_t>(dst_w) : 0U, 1.0);
        const double inv_dw = static_cast<double>(src_w) / dw;
        const double inv_dh = static_cast<double>(src_h) / dh;
        const double max_sx = static_cast<double>(src_w - 1);
        const double max_sy = static_cast<double>(src_h - 1);
        for (int px = 0; px < dst_w; ++px)
        {
            const double sx_raw = std::clamp(((static_cast<double>(px) + 0.5) - dx0) * inv_dw - 0.5, 0.0, max_sx);
#if !TARGET_OS_MACCATALYST
            const double sx = std::round(sx_raw * 256.0) / 256.0;
#else
            const double sx = sx_raw;
#endif
            const int ix0 = std::min(static_cast<int>(std::floor(sx)), src_w - 1);
            const int ix1 = std::min(ix0 + 1, src_w - 1);
            x0_lut[static_cast<std::size_t>(px)] = ix0;
            x1_lut[static_cast<std::size_t>(px)] = ix1;
            fx_lut[static_cast<std::size_t>(px)] = sx - static_cast<double>(ix0);
            if (clip_to_draw_rect)
            {
                const double cx = static_cast<double>(px) + 0.5;
                cov_x_lut[static_cast<std::size_t>(px)] = (cx >= dx0 - 1e-6 && cx < dx0 + dw - 1e-6) ? 1U : 0U;
            }
            if (soft_edge_coverage)
            {
                soft_cov_x_lut[static_cast<std::size_t>(px)] =
                    std::clamp(std::min(static_cast<double>(px + 1), dx0 + dw) -
                                   std::max(static_cast<double>(px), dx0),
                               0.0, 1.0);
            }
        }
        for (int py = 0; py < dst_h; ++py)
        {
            if (clip_to_draw_rect)
            {
                const double cy = static_cast<double>(py) + 0.5;
                if (!(cy >= dy0 - 1e-6 && cy < dy0 + dh - 1e-6))
                {
                    continue;
                }
            }
            const double soft_cov_y =
                soft_edge_coverage
                    ? std::clamp(std::min(static_cast<double>(py + 1), dy0 + dh) -
                                     std::max(static_cast<double>(py), dy0),
                                 0.0, 1.0)
                    : 1.0;
            if (soft_edge_coverage && soft_cov_y <= 1e-9)
            {
                continue;
            }
            const double sy_raw = std::clamp(((static_cast<double>(py) + 0.5) - dy0) * inv_dh - 0.5, 0.0, max_sy);
#if !TARGET_OS_MACCATALYST
            const double sy = std::round(sy_raw * 256.0) / 256.0;
#else
            const double sy = sy_raw;
#endif
            const int iy0 = std::min(static_cast<int>(std::floor(sy)), src_h - 1);
            const int iy1 = std::min(iy0 + 1, src_h - 1);
            const double fy = sy - static_cast<double>(iy0);
            const double inv_fy = 1.0 - fy;
            const std::uint8_t* const row0 = src_buf.data() + static_cast<std::size_t>(iy0) * src_stride;
            const std::uint8_t* const row1 = src_buf.data() + static_cast<std::size_t>(iy1) * src_stride;
            std::uint8_t* const out_row = dst_buf.data() + static_cast<std::size_t>(py) * dst_stride;
            for (int px = 0; px < dst_w; ++px)
            {
                if (clip_to_draw_rect && cov_x_lut[static_cast<std::size_t>(px)] == 0U)
                {
                    continue;
                }
                const double cov =
                    soft_edge_coverage ? (soft_cov_x_lut[static_cast<std::size_t>(px)] * soft_cov_y) : 1.0;
                if (soft_edge_coverage && cov <= 1e-9)
                {
                    continue;
                }
                const std::size_t o0 = static_cast<std::size_t>(x0_lut[static_cast<std::size_t>(px)]) * 4U;
                const std::size_t o1 = static_cast<std::size_t>(x1_lut[static_cast<std::size_t>(px)]) * 4U;
                const double fx = fx_lut[static_cast<std::size_t>(px)];
                const double inv_fx = 1.0 - fx;
                const double w00 = inv_fx * inv_fy;
                const double w10 = fx * inv_fy;
                const double w01 = inv_fx * fy;
                const double w11 = fx * fy;
                const std::size_t dst_o = static_cast<std::size_t>(px) * 4U;
#if !TARGET_OS_MACCATALYST
                if (opaque_bg != nullptr && !soft_edge_coverage)
                {
                    long q[4];
                    for (std::size_t ch = 0U; ch < 4U; ++ch)
                    {
                        const double v = (static_cast<double>(row0[o0 + ch]) * w00) +
                                         (static_cast<double>(row0[o1 + ch]) * w10) +
                                         (static_cast<double>(row1[o0 + ch]) * w01) +
                                         (static_cast<double>(row1[o1 + ch]) * w11);
                        q[ch] = std::clamp(std::lround(v * 16.0), 0L, 4080L);
                    }
                    if (q[3] == 4080L)
                    {
                        for (std::size_t ch = 0U; ch < 3U; ++ch)
                        {
                            out_row[dst_o + ch] = agx_quantize_q16(q[ch]);
                        }
                    }
                    else
                    {
                        const double inv_a = 1.0 - (static_cast<double>(q[3]) / 4080.0);
                        for (std::size_t ch = 0U; ch < 3U; ++ch)
                        {
                            const double comp = (static_cast<double>(q[ch]) / 16.0) + (opaque_bg[ch] * inv_a);
                            out_row[dst_o + ch] = static_cast<std::uint8_t>(std::clamp(std::lround(comp), 0L, 255L));
                        }
                    }
                    out_row[dst_o + 3U] = 255U;
                }
                else
                {
                    for (std::size_t ch = 0U; ch < 4U; ++ch)
                    {
                        const double v = (static_cast<double>(row0[o0 + ch]) * w00) +
                                         (static_cast<double>(row0[o1 + ch]) * w10) +
                                         (static_cast<double>(row1[o0 + ch]) * w01) +
                                         (static_cast<double>(row1[o1 + ch]) * w11);
                        const long q16 = std::clamp(std::lround(v * 16.0), 0L, 4080L);
                        if (!soft_edge_coverage || cov >= 1.0 - 1e-9)
                        {
                            out_row[dst_o + ch] = agx_quantize_q16(q16);
                        }
                        else
                        {
                            out_row[dst_o + ch] = static_cast<std::uint8_t>(
                                std::clamp(std::lround((static_cast<double>(q16) / 16.0) * cov), 0L, 255L));
                        }
                    }
                }
#else
                (void)opaque_bg;
                for (std::size_t ch = 0U; ch < 4U; ++ch)
                {
                    const double v = (static_cast<double>(row0[o0 + ch]) * w00) +
                                     (static_cast<double>(row0[o1 + ch]) * w10) +
                                     (static_cast<double>(row1[o0 + ch]) * w01) +
                                     (static_cast<double>(row1[o1 + ch]) * w11);
                    out_row[dst_o + ch] = static_cast<std::uint8_t>(std::clamp(std::lround(v * cov), 0L, 255L));
                }
#endif
            }
        }
        CGContextRef const dst_ctx = CGBitmapContextCreate(dst_buf.data(), static_cast<std::size_t>(dst_w),
                                                           static_cast<std::size_t>(dst_h), 8U, dst_stride, cs,
                                                           k_bitmap_info);
        CGImageRef out_cg = nullptr;
        if (dst_ctx != nullptr)
        {
            out_cg = CGBitmapContextCreateImage(dst_ctx);
            CGContextRelease(dst_ctx);
        }
        CGColorSpaceRelease(cs);
        return out_cg;
    }

    [[nodiscard]] CGImageRef create_bilinear_affine_cgimage(CGImageRef src_cg, int dst_w, int dst_h, double ix0,
                                                            double iy0, double sc, double a, double b, double c,
                                                            double d, double tx, double ty,
                                                            const double* opaque_bg = nullptr,
                                                            const CGRect* unsafe_px_rects = nullptr,
                                                            std::size_t unsafe_px_count = 0U)
    {
#if TARGET_OS_MACCATALYST
        (void)opaque_bg;
        (void)unsafe_px_rects;
        (void)unsafe_px_count;
#endif
        if (src_cg == nullptr || dst_w <= 0 || dst_h <= 0 || dst_w > 4096 || dst_h > 4096 || sc <= 0.0)
        {
            return nullptr;
        }
        const double det = (a * d) - (b * c);
        if (std::abs(det) < 1e-6)
        {
            return nullptr;
        }
        const int src_w = static_cast<int>(CGImageGetWidth(src_cg));
        const int src_h = static_cast<int>(CGImageGetHeight(src_cg));
        if (src_w <= 0 || src_h <= 0 || src_w > 4096 || src_h > 4096)
        {
            return nullptr;
        }
        CGColorSpaceRef const cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        if (cs == nullptr)
        {
            return nullptr;
        }
        const std::size_t src_stride = static_cast<std::size_t>(src_w) * 4U;
        std::vector<std::uint8_t> src_buf(src_stride * static_cast<std::size_t>(src_h), 0U);
        constexpr CGBitmapInfo k_bitmap_info =
            static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedLast) | kCGBitmapByteOrder32Big;
        CGContextRef const src_ctx = CGBitmapContextCreate(src_buf.data(), static_cast<std::size_t>(src_w),
                                                           static_cast<std::size_t>(src_h), 8U, src_stride, cs,
                                                           k_bitmap_info);
        if (src_ctx == nullptr)
        {
            CGColorSpaceRelease(cs);
            return nullptr;
        }
        CGContextSetBlendMode(src_ctx, kCGBlendModeCopy);
        CGContextSetInterpolationQuality(src_ctx, kCGInterpolationNone);
        CGContextDrawImage(src_ctx,
                           CGRectMake(0.0, 0.0, static_cast<CGFloat>(src_w), static_cast<CGFloat>(src_h)), src_cg);
        CGContextRelease(src_ctx);

        const std::size_t dst_stride = static_cast<std::size_t>(dst_w) * 4U;
        std::vector<std::uint8_t> dst_buf(dst_stride * static_cast<std::size_t>(dst_h), 0U);
        const double inv_det = 1.0 / det;
        const double max_sx = static_cast<double>(src_w - 1);
        const double max_sy = static_cast<double>(src_h - 1);
        const double src_w_d = static_cast<double>(src_w);
        const double src_h_d = static_cast<double>(src_h);
        for (int py = 0; py < dst_h; ++py)
        {
            const double hy = (iy0 + static_cast<double>(py) + 0.5) / sc;
            const double dy = hy - ty;
            std::uint8_t* const out_row = dst_buf.data() + (static_cast<std::size_t>(py) * dst_stride);
            for (int px = 0; px < dst_w; ++px)
            {
                const double hx = (ix0 + static_cast<double>(px) + 0.5) / sc;
                const double dx = hx - tx;
                const double lx = ((d * dx) - (c * dy)) * inv_det;
                const double ly = ((-b * dx) + (a * dy)) * inv_det;
                const double sx = (lx * sc) + 0.5;
                const double sy = (ly * sc) + 0.5;
                if (sx < -1.0 || sx > src_w_d || sy < -1.0 || sy > src_h_d)
                {
                    continue;
                }
                const double sx_c = std::clamp(sx, 0.0, max_sx);
                const double sy_c = std::clamp(sy, 0.0, max_sy);
#if !TARGET_OS_MACCATALYST
                const double sx_q = std::round(sx_c * 256.0) / 256.0;
                const double sy_q = std::round(sy_c * 256.0) / 256.0;
                const int ix = std::min(static_cast<int>(std::floor(sx_q)), src_w - 1);
                const int iy = std::min(static_cast<int>(std::floor(sy_q)), src_h - 1);
                const int ix1 = std::min(ix + 1, src_w - 1);
                const int iy1 = std::min(iy + 1, src_h - 1);
                const double fx = sx_q - static_cast<double>(ix);
                const double fy = sy_q - static_cast<double>(iy);
#else
                const int ix = static_cast<int>(std::floor(sx_c));
                const int iy = static_cast<int>(std::floor(sy_c));
                const int ix1 = std::min(ix + 1, src_w - 1);
                const int iy1 = std::min(iy + 1, src_h - 1);
                const double fx = sx_c - static_cast<double>(ix);
                const double fy = sy_c - static_cast<double>(iy);
#endif
                const double inv_fx = 1.0 - fx;
                const double inv_fy = 1.0 - fy;
                const double w00 = inv_fx * inv_fy;
                const double w10 = fx * inv_fy;
                const double w01 = inv_fx * fy;
                const double w11 = fx * fy;
                const std::uint8_t* const row0 = src_buf.data() + (static_cast<std::size_t>(iy) * src_stride);
                const std::uint8_t* const row1 = src_buf.data() + (static_cast<std::size_t>(iy1) * src_stride);
                const std::size_t o0 = static_cast<std::size_t>(ix) * 4U;
                const std::size_t o1 = static_cast<std::size_t>(ix1) * 4U;
                const std::size_t dst_o = static_cast<std::size_t>(px) * 4U;
#if !TARGET_OS_MACCATALYST
                bool in_unsafe = false;
                if (opaque_bg != nullptr && unsafe_px_rects != nullptr && unsafe_px_count > 0U)
                {
                    const double hpx = ix0 + static_cast<double>(px) + 0.5;
                    const double hpy = iy0 + static_cast<double>(py) + 0.5;
                    for (std::size_t u = 0U; u < unsafe_px_count; ++u)
                    {
                        const CGRect& r = unsafe_px_rects[u];
                        if (hpx >= static_cast<double>(r.origin.x) &&
                            hpx <= static_cast<double>(r.origin.x + r.size.width) &&
                            hpy >= static_cast<double>(r.origin.y) &&
                            hpy <= static_cast<double>(r.origin.y + r.size.height))
                        {
                            in_unsafe = true;
                            break;
                        }
                    }
                }
                if (opaque_bg != nullptr && !in_unsafe)
                {
                    const double a_v = (static_cast<double>(row0[o0 + 3U]) * w00) +
                                       (static_cast<double>(row0[o1 + 3U]) * w10) +
                                       (static_cast<double>(row1[o0 + 3U]) * w01) +
                                       (static_cast<double>(row1[o1 + 3U]) * w11);
                    if (a_v <= 0.0)
                    {
                        continue;
                    }
                    const long a_q16 = std::clamp(std::lround(a_v * 16.0), 0L, 4080L);
                    const double inv_a = 1.0 - (static_cast<double>(a_q16) / 4080.0);
                    for (std::size_t ch = 0U; ch < 3U; ++ch)
                    {
                        const double v = (static_cast<double>(row0[o0 + ch]) * w00) +
                                         (static_cast<double>(row0[o1 + ch]) * w10) +
                                         (static_cast<double>(row1[o0 + ch]) * w01) +
                                         (static_cast<double>(row1[o1 + ch]) * w11);
                        out_row[dst_o + ch] = agx_quantize_q16(
                            std::clamp(std::lround((v + (opaque_bg[ch] * inv_a)) * 16.0), 0L, 4080L));
                    }
                    out_row[dst_o + 3U] = 255U;
                    continue;
                }
#endif
                for (std::size_t ch = 0U; ch < 4U; ++ch)
                {
                    const double v = (static_cast<double>(row0[o0 + ch]) * w00) +
                                     (static_cast<double>(row0[o1 + ch]) * w10) +
                                     (static_cast<double>(row1[o0 + ch]) * w01) +
                                     (static_cast<double>(row1[o1 + ch]) * w11);
#if !TARGET_OS_MACCATALYST
                    out_row[dst_o + ch] = agx_quantize_q16(std::clamp(std::lround(v * 16.0), 0L, 4080L));
#else
                    out_row[dst_o + ch] = static_cast<std::uint8_t>(std::clamp(std::lround(v), 0L, 255L));
#endif
                }
            }
        }
        CGContextRef const dst_ctx = CGBitmapContextCreate(dst_buf.data(), static_cast<std::size_t>(dst_w),
                                                           static_cast<std::size_t>(dst_h), 8U, dst_stride, cs,
                                                           k_bitmap_info);
        CGImageRef out_cg = nullptr;
        if (dst_ctx != nullptr)
        {
            out_cg = CGBitmapContextCreateImage(dst_ctx);
            CGContextRelease(dst_ctx);
        }
        CGColorSpaceRelease(cs);
        return out_cg;
    }
} // namespace natui_uikit_detail

@interface NatuiLabel : UILabel
@property(nonatomic, assign) int verticalAlignment;
@property(nonatomic, assign) UIEdgeInsets textInsets;
#if TARGET_OS_MACCATALYST
@property(nonatomic, strong) UIColor* natuiLayerBgColor;
#endif
@end

@implementation NatuiLabel
#if TARGET_OS_MACCATALYST
- (void)setBackgroundColor:(UIColor*)color
{
    self.natuiLayerBgColor = color;
    if (color != nil && CGColorGetAlpha(color.CGColor) >= 0.99)
    {
        [super setBackgroundColor:color];
        self.layer.backgroundColor = color.CGColor;
    }
    else if (color != nil && CGColorGetAlpha(color.CGColor) > 0.001)
    {
        [super setBackgroundColor:[UIColor clearColor]];
        self.layer.backgroundColor = color.CGColor;
    }
    else
    {
        [super setBackgroundColor:color];
        self.layer.backgroundColor = nil;
    }
}

- (void)layoutSubviews
{
    [super layoutSubviews];
    self.layer.backgroundColor =
        (self.natuiLayerBgColor != nil && CGColorGetAlpha(self.natuiLayerBgColor.CGColor) > 0.001)
            ? self.natuiLayerBgColor.CGColor
            : nil;
}
#endif

- (void)drawTextInRect:(CGRect)rect
{
    CGRect target = UIEdgeInsetsInsetRect(rect, self.textInsets);
    if (self.verticalAlignment == 0 || self.verticalAlignment == 2)
    {
        const CGFloat requiredHeight =
            (self.numberOfLines == 1) ? self.font.lineHeight : [super sizeThatFits:target.size].height;
        if (requiredHeight < target.size.height)
        {
            if (self.verticalAlignment == 0)
            {
                target.size.height = requiredHeight;
            }
            else
            {
                target = CGRectMake(target.origin.x, CGRectGetMaxY(target) - requiredHeight, target.size.width,
                                    requiredHeight);
            }
        }
    }
    [super drawTextInRect:target];
}
@end

#if !TARGET_OS_MACCATALYST
inline constexpr std::size_t kTextFieldBorderSz = 50;
inline constexpr std::size_t kTextFieldBorderCap = 24;
#else
inline constexpr std::size_t kTextFieldBorderSz = 34;
inline constexpr std::size_t kTextFieldBorderCap = 16;
#endif

struct text_field_border_segment
{
    double x0;
    double y0;
    double dx;
    double dy;
    double l2;
    double nx;
    double ny;
    double aa;
};

#if !TARGET_OS_MACCATALYST
[[nodiscard]] static std::vector<text_field_border_segment>
build_tf_continuous_corner_segments(double r_eff, double off) noexcept
{
    constexpr double k_pi = std::numbers::pi_v<double>;
    constexpr double k_half_pi = k_pi * 0.5;
    constexpr double k_p0 = 1.48602;
    constexpr double k_c1x = 0.96437;
    constexpr double k_c1y = 0.014219;
    constexpr double k_a = 42.9375 * (k_pi / 180.0);
    constexpr double k_c2x = 0.62392;
    constexpr double k_c2y = -0.017043;
    const double k_p3x = 1.0 - std::sin(k_a);
    const double k_p3y = 1.0 - std::cos(k_a);
    constexpr int k_steps = 48;

    std::vector<std::pair<double, double>> pts;
    pts.reserve(static_cast<std::size_t>((k_steps * 3) + 4));
    pts.emplace_back(50.0, off);
    std::vector<std::pair<double, double>> cubic_pts;
    cubic_pts.reserve(static_cast<std::size_t>(k_steps + 1));
    for (int i = 0; i <= k_steps; ++i)
    {
        const double t = static_cast<double>(i) / static_cast<double>(k_steps);
        const double om = 1.0 - t;
        const double b0 = om * om * om;
        const double b1 = 3.0 * om * om * t;
        const double b2 = 3.0 * om * t * t;
        const double b3 = t * t * t;
        const double cx = ((b0 * k_p0) + (b1 * k_c1x) + (b2 * k_c2x) + (b3 * k_p3x)) * r_eff + off;
        const double cy = ((b1 * k_c1y) + (b2 * k_c2y) + (b3 * k_p3y)) * r_eff + off;
        cubic_pts.emplace_back(cx, cy);
        pts.emplace_back(cx, cy);
    }
    const double ang0 = k_half_pi + k_a;
    const double ang1 = k_pi - k_a;
    for (int i = 1; i <= k_steps; ++i)
    {
        const double t = static_cast<double>(i) / static_cast<double>(k_steps);
        const double ang = ang0 + ((ang1 - ang0) * t);
        pts.emplace_back(r_eff + (r_eff * std::cos(ang)) + off, r_eff - (r_eff * std::sin(ang)) + off);
    }
    for (int i = k_steps - 1; i >= 0; --i)
    {
        const auto& sp = cubic_pts[static_cast<std::size_t>(i)];
        pts.emplace_back(sp.second, sp.first);
    }
    pts.emplace_back(off, 50.0);

    std::vector<text_field_border_segment> out;
    out.reserve(pts.size());
    for (std::size_t i = 0U; i + 1U < pts.size(); ++i)
    {
        const double x0 = pts[i].first;
        const double y0 = pts[i].second;
        const double dx = pts[i + 1U].first - x0;
        const double dy = pts[i + 1U].second - y0;
        const double l2 = (dx * dx) + (dy * dy);
        if (l2 > 1e-12)
        {
            const double ln = std::sqrt(l2);
            const double aa = (std::abs(dx) + std::abs(dy)) / ln;
            const double nx = dy / ln;
            const double ny = -dx / ln;
            out.push_back(text_field_border_segment{x0, y0, dx, dy, l2, nx, ny, aa});
        }
    }
    return out;
}

[[nodiscard]] static double
eval_tf_continuous_corner_cov(const std::vector<text_field_border_segment>& segs, double px, double py) noexcept
{
    double best_d2 = 1e30;
    double best_sd = 0.0;
    double best_aa = 1.0;
    for (const text_field_border_segment& seg : segs)
    {
        const double t = std::clamp((((px - seg.x0) * seg.dx) + ((py - seg.y0) * seg.dy)) / seg.l2, 0.0, 1.0);
        const double ex = px - (seg.x0 + (t * seg.dx));
        const double ey = py - (seg.y0 + (t * seg.dy));
        const double d2 = (ex * ex) + (ey * ey);
        if (d2 < best_d2)
        {
            best_d2 = d2;
            best_sd = (ex * seg.nx) + (ey * seg.ny);
            best_aa = seg.aa;
        }
    }
    return std::clamp(0.5 + (best_sd / best_aa), 0.0, 1.0);
}

[[nodiscard]] static double eval_text_field_border_corner_cov(double px, double py) noexcept
{
    static const std::vector<text_field_border_segment> outer_segs = build_tf_continuous_corner_segments(15.0, 0.0);
    static const std::vector<text_field_border_segment> inner_segs = build_tf_continuous_corner_segments(14.0, 1.0);
    const double c_o = eval_tf_continuous_corner_cov(outer_segs, px, py);
    const double c_i = eval_tf_continuous_corner_cov(inner_segs, px, py);
    return c_o * (1.0 - c_i);
}
#else
[[nodiscard]] static const std::vector<text_field_border_segment>& text_field_border_segments() noexcept
{
    static const std::vector<text_field_border_segment> segs = []() {
        constexpr double kL = 15.0;
        constexpr double kC1 = 8.80;
        constexpr double kM = 3.42;
        constexpr double kT45 = 2.95;
        constexpr double kYOff = 0.70;
        constexpr double kEdgeMid = 15.0;
        constexpr int kCurveSteps = 64;

        std::vector<std::pair<double, double>> pts;
        pts.reserve(static_cast<std::size_t>(2 * kCurveSteps + 4));
        pts.emplace_back(kEdgeMid, kYOff);
        std::vector<std::pair<double, double>> seg1;
        seg1.reserve(static_cast<std::size_t>(kCurveSteps + 1));
        for (int i = 0; i <= kCurveSteps; ++i)
        {
            const double u = static_cast<double>(i) / static_cast<double>(kCurveSteps);
            const double om = 1.0 - u;
            const double b0 = om * om * om;
            const double b1 = 3.0 * om * om * u;
            const double b2 = 3.0 * om * u * u;
            const double b3 = u * u * u;
            const double x = b0 * kL + b1 * kC1 + b2 * (kM + kT45) + b3 * kM;
            const double y = b0 * kYOff + b1 * kYOff + b2 * (kM - kT45) + b3 * kM;
            seg1.emplace_back(x, y);
            pts.emplace_back(x, y);
        }
        for (int i = kCurveSteps - 1; i >= 0; --i)
        {
            const auto& sp = seg1[static_cast<std::size_t>(i)];
            pts.emplace_back(sp.second, sp.first);
        }
        pts.emplace_back(kYOff, kEdgeMid);

        std::vector<text_field_border_segment> out;
        out.reserve(pts.size());
        for (std::size_t i = 0; i + 1 < pts.size(); ++i)
        {
            const double x0 = pts[i].first;
            const double y0 = pts[i].second;
            const double dx = pts[i + 1].first - x0;
            const double dy = pts[i + 1].second - y0;
            const double l2 = dx * dx + dy * dy;
            if (l2 > 1e-18)
            {
                const double ln = std::sqrt(l2);
                const double aa = (std::abs(dx) + std::abs(dy)) / ln;
                const double nx = (dx < 0.0 && dy == 0.0) ? 0.0 : (dy / ln);
                const double ny = (dx < 0.0 && dy == 0.0) ? -1.0 : (-dx / ln);
                out.push_back(text_field_border_segment{x0, y0, dx, dy, l2, nx, ny, aa});
            }
        }
        return out;
    }();
    return segs;
}

[[nodiscard]] static double eval_text_field_border_corner_cov(double px, double py) noexcept
{
    constexpr double kStrokeW = 1.28;
    const auto& segs = text_field_border_segments();
    double best_d2 = 1e30;
    double best_aa = 1.0;
    for (const text_field_border_segment& seg : segs)
    {
        const double t = std::clamp(((px - seg.x0) * seg.dx + (py - seg.y0) * seg.dy) / seg.l2, 0.0, 1.0);
        const double qx = seg.x0 + t * seg.dx;
        const double qy = seg.y0 + t * seg.dy;
        const double ex = px - qx;
        const double ey = py - qy;
        const double d2 = ex * ex + ey * ey;
        if (d2 < best_d2)
        {
            best_d2 = d2;
            best_aa = seg.aa;
        }
    }
    const double dist = std::sqrt(best_d2);
    return std::clamp(0.5 * (kStrokeW + best_aa) - dist, 0.0, best_aa) / best_aa;
}
#endif

[[nodiscard]] static const std::array<std::uint8_t, kTextFieldBorderSz * kTextFieldBorderSz>&
text_field_border_alpha_lut() noexcept
{
    static const std::array<std::uint8_t, kTextFieldBorderSz * kTextFieldBorderSz> lut = []() {
        constexpr std::size_t kSz = kTextFieldBorderSz;
#if !TARGET_OS_MACCATALYST
        constexpr std::size_t kCorner = kTextFieldBorderCap;
#else
        constexpr std::size_t kCorner = 15;
#endif
        std::array<std::uint8_t, kSz * kSz> out{};
        for (std::size_t y = 0; y < kCorner; ++y)
        {
            const double py = static_cast<double>(y) + 0.5;
            for (std::size_t x = 0; x < kCorner; ++x)
            {
                const double px = static_cast<double>(x) + 0.5;
                const double cov = eval_text_field_border_corner_cov(px, py);
                const auto a = static_cast<std::uint8_t>(std::clamp(std::lround(cov * 255.0), 0L, 255L));
                out[y * kSz + x] = a;
                out[y * kSz + (kSz - 1 - x)] = a;
                out[(kSz - 1 - y) * kSz + x] = a;
                out[(kSz - 1 - y) * kSz + (kSz - 1 - x)] = a;
            }
        }
        for (std::size_t x = kCorner; x < kSz - kCorner; ++x)
        {
            out[x] = 255;
            out[(kSz - 1) * kSz + x] = 255;
        }
        for (std::size_t y = kCorner; y < kSz - kCorner; ++y)
        {
            out[y * kSz] = 255;
            out[y * kSz + (kSz - 1)] = 255;
        }
        return out;
    }();
    return lut;
}

[[nodiscard]] static CGImageRef create_text_field_border_cgimage(UIColor* color) noexcept
{
    if (color == nil)
    {
        return nullptr;
    }
    CGFloat r = 0.0;
    CGFloat g = 0.0;
    CGFloat b = 0.0;
    CGFloat a = 0.0;
    if (![color getRed:&r green:&g blue:&b alpha:&a])
    {
        CGFloat w = 0.0;
        if ([color getWhite:&w alpha:&a])
        {
            r = w;
            g = w;
            b = w;
        }
    }
    constexpr std::size_t kSz = kTextFieldBorderSz;
    const auto& lut = text_field_border_alpha_lut();
    std::array<std::uint8_t, kSz * kSz * 4UL> rgba{};
    for (std::size_t i = 0; i < kSz * kSz; ++i)
    {
        const double eff_a = (static_cast<double>(lut[i]) / 255.0) * static_cast<double>(a);
        rgba[4UL * i + 0] = static_cast<std::uint8_t>(std::lround(std::clamp(static_cast<double>(r) * eff_a, 0.0, 1.0) * 255.0));
        rgba[4UL * i + 1] = static_cast<std::uint8_t>(std::lround(std::clamp(static_cast<double>(g) * eff_a, 0.0, 1.0) * 255.0));
        rgba[4UL * i + 2] = static_cast<std::uint8_t>(std::lround(std::clamp(static_cast<double>(b) * eff_a, 0.0, 1.0) * 255.0));
        rgba[4UL * i + 3] = static_cast<std::uint8_t>(std::lround(std::clamp(eff_a, 0.0, 1.0) * 255.0));
    }
    CGColorSpaceRef const cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef const ctx = CGBitmapContextCreate(
        rgba.data(), kSz, kSz, 8, kSz * 4UL, cs,
        static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedLast) | kCGBitmapByteOrder32Big);
    CGImageRef const img = (ctx != nullptr) ? CGBitmapContextCreateImage(ctx) : nullptr;
    if (ctx != nullptr)
    {
        CGContextRelease(ctx);
    }
    if (cs != nullptr)
    {
        CGColorSpaceRelease(cs);
    }
    return img;
}

#if !TARGET_OS_MACCATALYST
[[nodiscard]] static CGImageRef create_subpixel_text_field_border_cgimage(
    UIColor* color, std::size_t img_w, std::size_t img_h, double w_px, double h_px,
    double frac_x, double frac_y) noexcept
{
    if (color == nil || img_w == 0U || img_h == 0U || img_w > 4096U || img_h > 1024U)
    {
        return nullptr;
    }
    CGFloat r = 0.0;
    CGFloat g = 0.0;
    CGFloat b = 0.0;
    CGFloat a = 0.0;
    if (![color getRed:&r green:&g blue:&b alpha:&a])
    {
        CGFloat w = 0.0;
        if ([color getWhite:&w alpha:&a])
        {
            r = w;
            g = w;
            b = w;
        }
    }
    constexpr double kCornerD = static_cast<double>(kTextFieldBorderCap);
    constexpr double kYOff = 0.5;
    constexpr double kStrokeW = 1.0;
    std::vector<std::uint8_t> rgba(img_w * img_h * 4UL, 0U);
    for (std::size_t iy = 0; iy < img_h; ++iy)
    {
        const double ly = (static_cast<double>(iy) + 0.5) - frac_y;
        const double ry = h_px - ly;
        const bool top_band = (ly < kCornerD);
        const bool bot_band = (!top_band && ry < kCornerD);
        const bool mid_y_skip = (!top_band && !bot_band);
        for (std::size_t ix = 0; ix < img_w; ++ix)
        {
            const double lx = (static_cast<double>(ix) + 0.5) - frac_x;
            const double rx = w_px - lx;
            if (mid_y_skip && lx >= 2.5 && rx >= 2.5)
            {
                continue;
            }
            double cov = 0.0;
            if (top_band && lx < kCornerD)
            {
                cov = eval_text_field_border_corner_cov(lx, ly);
            }
            else if (top_band && rx < kCornerD)
            {
                cov = eval_text_field_border_corner_cov(rx, ly);
            }
            else if (bot_band && lx < kCornerD)
            {
                cov = eval_text_field_border_corner_cov(lx, ry);
            }
            else if (bot_band && rx < kCornerD)
            {
                cov = eval_text_field_border_corner_cov(rx, ry);
            }
            else
            {
                const double c_top = std::clamp(0.5 * (kStrokeW + 1.0) - std::abs(ly - kYOff), 0.0, 1.0);
                const double c_bot = std::clamp(0.5 * (kStrokeW + 1.0) - std::abs(ry - kYOff), 0.0, 1.0);
                const double c_left = std::clamp(0.5 * (kStrokeW + 1.0) - std::abs(lx - kYOff), 0.0, 1.0);
                const double c_right = std::clamp(0.5 * (kStrokeW + 1.0) - std::abs(rx - kYOff), 0.0, 1.0);
                cov = std::max(std::max(c_top, c_bot), std::max(c_left, c_right));
            }
            if (cov <= 0.0)
            {
                continue;
            }
            const double eff_a = cov * static_cast<double>(a);
            const auto round_half_down = [](double v) noexcept -> std::uint8_t {
                return static_cast<std::uint8_t>(
                    std::clamp(static_cast<long>(std::floor(v + 0.5 - 1e-6)), 0L, 255L));
            };
            const std::size_t idx = (iy * img_w + ix) * 4UL;
            rgba[idx + 0] = round_half_down(std::clamp(static_cast<double>(r) * eff_a, 0.0, 1.0) * 255.0);
            rgba[idx + 1] = round_half_down(std::clamp(static_cast<double>(g) * eff_a, 0.0, 1.0) * 255.0);
            rgba[idx + 2] = round_half_down(std::clamp(static_cast<double>(b) * eff_a, 0.0, 1.0) * 255.0);
            rgba[idx + 3] = round_half_down(std::clamp(eff_a, 0.0, 1.0) * 255.0);
        }
    }
    CGColorSpaceRef const cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef const ctx = CGBitmapContextCreate(
        rgba.data(), img_w, img_h, 8, img_w * 4UL, cs,
        static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedLast) | kCGBitmapByteOrder32Big);
    CGImageRef const img = (ctx != nullptr) ? CGBitmapContextCreateImage(ctx) : nullptr;
    if (ctx != nullptr)
    {
        CGContextRelease(ctx);
    }
    if (cs != nullptr)
    {
        CGColorSpaceRelease(cs);
    }
    return img;
}
#endif

@interface NatuiTextField : UITextField
@property(nonatomic, strong) UIColor* natuiBorderColor;
@property(nonatomic, strong) CALayer* natuiBorderLayer;
@end

@implementation NatuiTextField
- (void)setNatuiBorderColor:(UIColor*)color
{
    _natuiBorderColor = color;
    if (color == nil)
    {
        [self.natuiBorderLayer removeFromSuperlayer];
        self.natuiBorderLayer = nil;
    }
    else
    {
        const BOOL created = (self.natuiBorderLayer == nil);
        CALayer* sl = created ? [CALayer layer] : self.natuiBorderLayer;
        sl.contentsScale = natui_uikit_detail::native_display_scale();
        sl.contentsCenter =
            CGRectMake(static_cast<CGFloat>(kTextFieldBorderCap) / static_cast<CGFloat>(kTextFieldBorderSz),
                       static_cast<CGFloat>(kTextFieldBorderCap) / static_cast<CGFloat>(kTextFieldBorderSz),
                       2.0 / static_cast<CGFloat>(kTextFieldBorderSz),
                       2.0 / static_cast<CGFloat>(kTextFieldBorderSz));
        CGImageRef const img = create_text_field_border_cgimage(color);
        sl.contents = (__bridge id)img;
        if (img != nullptr)
        {
            CGImageRelease(img);
        }
        if (created)
        {
            [self.layer addSublayer:sl];
            self.natuiBorderLayer = sl;
        }
        [self setNeedsLayout];
    }
}

- (void)layoutSubviews
{
    [super layoutSubviews];
    if (self.natuiBorderLayer != nil)
    {
        const CGRect b = self.bounds;
        if (b.size.width > 0.0 && b.size.height > 0.0)
        {
            if (self.natuiBorderLayer.contentsCenter.size.width < 0.99)
            {
                self.natuiBorderLayer.frame = b;
            }
            if (self.layer.sublayers.lastObject != self.natuiBorderLayer)
            {
                [self.layer addSublayer:self.natuiBorderLayer];
            }
        }
    }
}
@end

@interface NatuiControlTarget : NSObject
@property(nonatomic, assign) natui::ui::ui_context* context;
@property(nonatomic, assign) std::uint64_t nodeHandleRaw;
- (void)handleButtonTap:(UIButton*)sender;
- (void)handleTextEditingChanged:(UITextField*)sender;
@end

@implementation NatuiControlTarget
- (void)handleButtonTap:(UIButton*)sender
{
    (void)sender;
    natui::ui::ui_context* const ctx = self.context;
    const natui::core::node_handle h{self.nodeHandleRaw};
    if (ctx != nullptr && !h.is_null())
    {
        if (natui::ui::node* const n = ctx->resolve(h); n != nullptr)
        {
            n->send_clicked();
        }
    }
}

- (void)handleTextEditingChanged:(UITextField*)sender
{
    natui::ui::ui_context* const ctx = self.context;
    const natui::core::node_handle h{self.nodeHandleRaw};
    if (ctx != nullptr && !h.is_null() && sender != nil)
    {
        const char* const utf8 = (sender.text != nil) ? [sender.text UTF8String] : "";
        std::string txt = (utf8 != nullptr) ? std::string(utf8) : std::string{};
        if (natui::ui::node* const n = ctx->resolve(h); n != nullptr)
        {
            n->send_text_changed_from_native(std::move(txt));
        }
    }
}
@end

@interface NatuiDisplayLinkTarget : NSObject
@property(nonatomic, assign) natui::core::frame_clock* clock;
@property(nonatomic, assign) CFTimeInterval firstTimestamp;
- (void)onTick:(CADisplayLink*)link;
@end

@implementation NatuiDisplayLinkTarget
- (void)onTick:(CADisplayLink*)link
{
    if (self.clock == nullptr || link == nil)
    {
        return;
    }
    if (self.firstTimestamp <= 0.0)
    {
        self.firstTimestamp = link.timestamp;
    }
    const double delta_sec = std::max(0.0, link.timestamp - self.firstTimestamp);
    const auto ns = std::chrono::nanoseconds{static_cast<std::int64_t>(delta_sec * 1'000'000'000.0)};
    self.clock->frame.emit(ns);
}
@end

static void draw_cg_gradient(CGContextRef ctx, CGRect b, bool is_radial, CGPoint start_point, CGPoint end_point,
                             CGFloat radius_ratio, NSArray<UIColor*>* stop_colors, NSArray<NSNumber*>* stop_offsets)
{
    if (ctx == nullptr || stop_colors == nil || stop_colors.count == 0)
    {
        return;
    }
    if (b.size.width <= 0.0 || b.size.height <= 0.0)
    {
        return;
    }
    CGColorSpaceRef const cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    if (cs == nullptr)
    {
        return;
    }
    NSMutableArray* const cgColors = [NSMutableArray arrayWithCapacity:stop_colors.count];
    std::vector<CGFloat> locs;
    locs.reserve(stop_colors.count);
    for (NSUInteger i = 0; i < stop_colors.count; ++i)
    {
        [cgColors addObject:(__bridge id)stop_colors[i].CGColor];
        const CGFloat loc = (stop_offsets != nil && i < stop_offsets.count)
                                ? static_cast<CGFloat>(stop_offsets[i].doubleValue)
                                : 0.0;
        locs.push_back(loc);
    }
    CGGradientRef const grad = CGGradientCreateWithColors(cs, (__bridge CFArrayRef)cgColors, locs.data());
    if (grad != nullptr)
    {
        const CGGradientDrawingOptions opts = kCGGradientDrawsBeforeStartLocation | kCGGradientDrawsAfterEndLocation;
        if (is_radial)
        {
            const CGPoint c = CGPointMake(start_point.x * b.size.width, start_point.y * b.size.height);
            const CGFloat rad = radius_ratio * std::max(b.size.width, b.size.height);
            CGContextDrawRadialGradient(ctx, grad, c, 0.0, c, rad, opts);
        }
        else
        {
            const CGPoint p0 = CGPointMake(start_point.x * b.size.width, start_point.y * b.size.height);
            const CGPoint p1 = CGPointMake(end_point.x * b.size.width, end_point.y * b.size.height);
            CGContextDrawLinearGradient(ctx, grad, p0, p1, opts);
        }
        CGGradientRelease(grad);
    }
    CGColorSpaceRelease(cs);
}

@interface NatuiGradientLayer : CALayer
@property(nonatomic, assign) BOOL isRadial;
@property(nonatomic, assign) CGPoint startPoint;
@property(nonatomic, assign) CGPoint endPoint;
@property(nonatomic, assign) CGFloat radiusRatio;
@property(nonatomic, copy) NSArray<UIColor*>* stopColors;
@property(nonatomic, copy) NSArray<NSNumber*>* stopOffsets;
#if TARGET_OS_MACCATALYST
@property(nonatomic, assign) CGFloat glassShoulderAlpha;
#endif
@end

@implementation NatuiGradientLayer
- (void)drawInContext:(CGContextRef)ctx
{
    draw_cg_gradient(ctx, self.bounds, self.isRadial != NO, self.startPoint, self.endPoint, self.radiusRatio,
                     self.stopColors, self.stopOffsets);
#if TARGET_OS_MACCATALYST
    if (self.glassShoulderAlpha > 0.0 && self.bounds.size.height > 0.0 &&
        self.bounds.size.width > self.bounds.size.height * 2.0)
    {
        const CGFloat r = self.bounds.size.height * 0.5;
        const CGFloat w = self.bounds.size.width;
        const CGFloat h = self.bounds.size.height;
        const CGFloat cx_off = 1.08 * r;
        const CGFloat rad = 0.46 * r;
        const CGFloat a0 = self.glassShoulderAlpha;
        CGColorSpaceRef const cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        if (cs != nullptr)
        {
            NSArray* const cols = @[
                (__bridge id)[UIColor colorWithWhite:1.0 alpha:a0].CGColor,
                (__bridge id)[UIColor colorWithWhite:1.0 alpha:(a0 * 0.75)].CGColor,
                (__bridge id)[UIColor colorWithWhite:1.0 alpha:(a0 * 0.35)].CGColor,
                (__bridge id)[UIColor colorWithWhite:1.0 alpha:0.0].CGColor,
            ];
            const CGFloat locs[4] = {0.0, 0.45, 0.80, 1.0};
            CGGradientRef const g = CGGradientCreateWithColors(cs, (__bridge CFArrayRef)cols, locs);
            if (g != nullptr)
            {
                const CGPoint centers[4] = {
                    CGPointMake(cx_off, 0.0),
                    CGPointMake(w - cx_off, 0.0),
                    CGPointMake(cx_off, h),
                    CGPointMake(w - cx_off, h),
                };
                for (int i = 0; i < 4; ++i)
                {
                    CGContextDrawRadialGradient(ctx, g, centers[i], 0.0, centers[i], rad, 0U);
                }
                CGGradientRelease(g);
            }
            CGColorSpaceRelease(cs);
        }
    }
#endif
}
@end

#if !TARGET_OS_MACCATALYST
@interface NatuiSearchShadowLayer : CALayer
@property(nonatomic, assign) CGRect castRect;
@property(nonatomic, assign) CGFloat castCornerRadius;
@property(nonatomic, assign) CGFloat castShadowBlur;
@property(nonatomic, assign) CGFloat castShadowOffsetY;
@property(nonatomic, assign) CGFloat castShadowOpacity;
@end

@implementation NatuiSearchShadowLayer
- (void)drawInContext:(CGContextRef)cg
{
    if (CGRectIsEmpty(self.castRect) || self.castShadowOpacity <= 0.0)
    {
        return;
    }
    CGContextSaveGState(cg);
    constexpr CGFloat k_off = 4000.0;
    const CGFloat scale = std::max<CGFloat>(1.0, self.contentsScale);
    const CGFloat ctm_sx = std::max<CGFloat>(1e-4, std::abs(CGContextGetCTM(cg).a) / scale);
    CGContextSetShadowWithColor(cg, CGSizeMake(-k_off * ctm_sx, self.castShadowOffsetY * ctm_sx),
                                self.castShadowBlur * ctm_sx,
                                [UIColor colorWithWhite:0.0 alpha:self.castShadowOpacity].CGColor);
    CGContextTranslateCTM(cg, k_off, 0.0);
    const CGFloat r = std::clamp<CGFloat>(
        self.castCornerRadius, 0.0,
        std::min<CGFloat>(self.castRect.size.width, self.castRect.size.height) * 0.5);
    CGPathRef const p = CGPathCreateWithRoundedRect(self.castRect, r, r, nullptr);
    CGContextAddPath(cg, p);
    CGPathRelease(p);
    CGContextSetFillColorWithColor(cg, [UIColor blackColor].CGColor);
    CGContextFillPath(cg);
    CGContextRestoreGState(cg);
}
@end
#endif

@interface NatuiImageLayer : CALayer
@end

@implementation NatuiImageLayer
- (void)renderInContext:(CGContextRef)ctx
{
    id const raw = self.contents;
    if (raw != nil && CFGetTypeID((__bridge CFTypeRef)raw) == CGImageGetTypeID())
    {
        CGImageRef const img = (__bridge CGImageRef)raw;
        const CGFloat src_w = static_cast<CGFloat>(CGImageGetWidth(img));
        const CGFloat src_h = static_cast<CGFloat>(CGImageGetHeight(img));
        const CGAffineTransform ctm = CGContextGetCTM(ctx);
        const CGFloat sc_x = std::hypot(ctm.a, ctm.b);
        const CGFloat sc_y = std::hypot(ctm.c, ctm.d);
        const CGFloat dst_w = self.bounds.size.width * (sc_x > 0.0 ? sc_x : 1.0);
        const CGFloat dst_h = self.bounds.size.height * (sc_y > 0.0 ? sc_y : 1.0);
        if (src_w > 0.0 && src_h > 0.0 && dst_w > 0.0 && dst_h > 0.0)
        {
            const CGFloat rx = dst_w / src_w;
            const CGFloat ry = dst_h / src_h;
            CGFloat eff_scale = std::min(rx, ry);
            if ([self.contentsGravity isEqualToString:kCAGravityResizeAspectFill])
            {
                eff_scale = std::max(rx, ry);
            }
            else if ([self.contentsGravity isEqualToString:kCAGravityCenter])
            {
                eff_scale = 1.0;
            }
            if (eff_scale < 0.405)
            {
                CGContextSaveGState(ctx);
                CGContextSetInterpolationQuality(ctx, kCGInterpolationLow);
                [super renderInContext:ctx];
                CGContextRestoreGState(ctx);
                return;
            }
        }
    }
    [super renderInContext:ctx];
}
@end

@interface NatuiImageView : UIImageView
@end

@implementation NatuiImageView
+ (Class)layerClass
{
    return [NatuiImageLayer class];
}
@end

@interface NatuiCheckBox : UIControl
@property(nonatomic, assign) BOOL checked;
@property(nonatomic, assign) BOOL darkTheme;
@property(nonatomic, strong) UIColor* boxColor;
@property(nonatomic, strong) UIImageView* boxImageView;
- (void)updateDisplay;
@end

@implementation NatuiCheckBox
- (instancetype)initWithFrame:(CGRect)frame
{
    self = [super initWithFrame:frame];
    if (self != nil)
    {
        self.opaque = NO;
        self.backgroundColor = [UIColor clearColor];
        self.boxImageView = [[UIImageView alloc] initWithFrame:CGRectMake(0.0, 0.0, 18.0, 18.0)];
        self.boxImageView.contentMode = UIViewContentModeScaleAspectFit;
        self.boxImageView.userInteractionEnabled = NO;
        [self addSubview:self.boxImageView];
        [self updateDisplay];
    }
    return self;
}

- (void)setDarkTheme:(BOOL)darkTheme
{
    _darkTheme = darkTheme;
    [self updateDisplay];
}

- (void)tintColorDidChange
{
    [super tintColorDidChange];
    [self updateDisplay];
}

- (CGSize)sizeThatFits:(CGSize)size
{
    (void)size;
    return CGSizeMake(18.0, 18.0);
}

- (void)layoutSubviews
{
    [super layoutSubviews];
    const CGFloat side = 18.0;
    const CGFloat sc = natui_uikit_detail::native_display_scale();
    const CGFloat x = std::floor(((self.bounds.size.width - side) * 0.5) * sc + 1e-4) / sc;
    const CGFloat y = std::floor(((self.bounds.size.height - side) * 0.5) * sc + 1e-4) / sc;
    self.boxImageView.frame = CGRectMake(x, y, side, side);
    [self updateDisplay];
}

- (void)updateDisplay
{
    constexpr CGFloat kDefaultSize = 18.0;
    constexpr CGFloat kLineWidth = 2.0;
    constexpr CGFloat kPad = kLineWidth * 0.5;
    constexpr CGFloat kDiameter = kDefaultSize - kLineWidth;
    UIColor* const accent =
        self.boxColor != nil ? self.boxColor : (self.tintColor != nil ? self.tintColor : [UIColor systemBlueColor]);
    const CGFloat scale = natui_uikit_detail::native_display_scale();
    const std::size_t px_w = static_cast<std::size_t>(std::max<long>(1L, std::lround(kDefaultSize * scale)));
    const std::size_t px_h = px_w;
    CGColorSpaceRef const srgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    if (srgb != nullptr)
    {
        const std::size_t n_px = px_w * px_h;
        std::vector<std::uint16_t> buf16(n_px * 4U, 0U);
        constexpr CGBitmapInfo k_info16 =
            static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedLast) | kCGBitmapByteOrder16Host;
        CGContextRef const cg16 = CGBitmapContextCreate(buf16.data(), px_w, px_h, 16U, px_w * 8U, srgb, k_info16);
        if (cg16 != nullptr)
        {
            CGContextTranslateCTM(cg16, 0.0, static_cast<CGFloat>(px_h));
            CGContextScaleCTM(cg16, scale, -scale);
            CGContextSetShouldAntialias(cg16, true);
            UIGraphicsPushContext(cg16);
            UIColor* const resolved_accent = [accent resolvedColorWithTraitCollection:self.traitCollection];
            [resolved_accent setFill];
            [resolved_accent setStroke];
            UIBezierPath* const box_path =
                [UIBezierPath bezierPathWithOvalInRect:CGRectMake(kPad, kPad, kDiameter, kDiameter)];
            box_path.lineWidth = kLineWidth;
            [box_path stroke];
            if (self.checked != NO)
            {
                [box_path fill];
                CGContextSaveGState(cg16);
                CGContextTranslateCTM(cg16, kPad + (0.05 * kDiameter), kPad + (0.10 * kDiameter));
                CGContextScaleCTM(cg16, kDiameter, kDiameter);
                UIBezierPath* const check_path = [UIBezierPath bezierPath];
                check_path.lineWidth = 0.077;
                check_path.lineCapStyle = kCGLineCapRound;
                check_path.lineJoinStyle = kCGLineJoinRound;
                [check_path moveToPoint:CGPointMake(0.72, 0.22)];
                [check_path addLineToPoint:CGPointMake(0.33, 0.60)];
                [check_path addLineToPoint:CGPointMake(0.15, 0.42)];
                [[UIColor whiteColor] setStroke];
                [check_path strokeWithBlendMode:kCGBlendModeClear alpha:1.0];
                CGContextRestoreGState(cg16);
            }
            UIGraphicsPopContext();
            CGContextRelease(cg16);

            std::vector<std::uint8_t> buf8(n_px * 4U, 0U);
            for (std::size_t i = 0U; i < n_px * 4U; ++i)
            {
                buf8[i] =
                    static_cast<std::uint8_t>((static_cast<std::uint32_t>(buf16[i]) * 255U + 32768U) / 65535U);
            }
            constexpr CGBitmapInfo k_info8 =
                static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedLast) | kCGBitmapByteOrder32Big;
            CGContextRef const cg8 = CGBitmapContextCreate(buf8.data(), px_w, px_h, 8U, px_w * 4U, srgb, k_info8);
            if (cg8 != nullptr)
            {
                CGImageRef const out_cg = CGBitmapContextCreateImage(cg8);
                CGContextRelease(cg8);
                if (out_cg != nullptr)
                {
                    UIImage* const img = [UIImage imageWithCGImage:out_cg
                                                             scale:scale
                                                       orientation:UIImageOrientationUp];
                    CGImageRelease(out_cg);
                    CGColorSpaceRelease(srgb);
                    self.boxImageView.image = [img imageWithRenderingMode:UIImageRenderingModeAlwaysOriginal];
                    return;
                }
            }
        }
        CGColorSpaceRelease(srgb);
    }
    UIGraphicsImageRendererFormat* const fmt = [UIGraphicsImageRendererFormat defaultFormat];
    fmt.opaque = NO;
    const CGSize img_sz = CGSizeMake(kDefaultSize, kDefaultSize);

    UIImage* check_img = nil;
    if (self.checked != NO)
    {
        UIGraphicsImageRenderer* const check_ren = [[UIGraphicsImageRenderer alloc] initWithSize:img_sz format:fmt];
        check_img = [check_ren imageWithActions:^(UIGraphicsImageRendererContext* ctx) {
            CGContextRef const cg = ctx.CGContext;
            CGContextSaveGState(cg);
            CGContextTranslateCTM(cg, kPad + (0.05 * kDiameter), kPad + (0.10 * kDiameter));
            CGContextScaleCTM(cg, kDiameter, kDiameter);
            UIBezierPath* const check_path = [UIBezierPath bezierPath];
            check_path.lineWidth = 0.077;
            check_path.lineCapStyle = kCGLineCapRound;
            check_path.lineJoinStyle = kCGLineJoinRound;
            [check_path moveToPoint:CGPointMake(0.72, 0.22)];
            [check_path addLineToPoint:CGPointMake(0.33, 0.60)];
            [check_path addLineToPoint:CGPointMake(0.15, 0.42)];
            [[UIColor whiteColor] setStroke];
            [check_path stroke];
            CGContextRestoreGState(cg);
        }];
    }

    UIGraphicsImageRenderer* const box_ren = [[UIGraphicsImageRenderer alloc] initWithSize:img_sz format:fmt];
    UIImage* const box_img = [box_ren imageWithActions:^(UIGraphicsImageRendererContext* ctx) {
        (void)ctx;
        [accent setFill];
        [accent setStroke];
        UIBezierPath* const box_path =
            [UIBezierPath bezierPathWithOvalInRect:CGRectMake(kPad, kPad, kDiameter, kDiameter)];
        box_path.lineWidth = kLineWidth;
        [box_path stroke];
        if (check_img != nil)
        {
            [box_path fill];
            [check_img drawAtPoint:CGPointZero blendMode:kCGBlendModeDestinationOut alpha:1.0];
        }
    }];
    self.boxImageView.image = [box_img imageWithRenderingMode:UIImageRenderingModeAlwaysOriginal];
}
@end

@interface NatuiRadioButton : UIControl
@property(nonatomic, assign) BOOL checked;
@property(nonatomic, assign) BOOL hasCustomChildren;
@property(nonatomic, strong) UIColor* ringColor;
@property(nonatomic, strong) UILabel* textLabel;
@property(nonatomic, assign) CGFloat borderWidth;
@property(nonatomic, assign) CGFloat borderCornerRadius;
@property(nonatomic, strong) UIColor* borderStrokeColor;
@property(nonatomic, strong) UIColor* borderFillColor;
@end

@implementation NatuiRadioButton
- (instancetype)initWithFrame:(CGRect)frame
{
    self = [super initWithFrame:frame];
    if (self != nil)
    {
        self.opaque = NO;
        self.backgroundColor = [UIColor clearColor];
        self.textLabel = [[UILabel alloc] initWithFrame:CGRectZero];
        self.textLabel.font = [UIFont systemFontOfSize:14.0];
        self.textLabel.numberOfLines = 0;
        self.textLabel.lineBreakMode = NSLineBreakByWordWrapping;
        [self addSubview:self.textLabel];
    }
    return self;
}

- (void)layoutSubviews
{
    [super layoutSubviews];
    if (self.hasCustomChildren == NO && self.textLabel != nil)
    {
        const CGFloat w = self.bounds.size.width;
        const CGFloat h = self.bounds.size.height;
        const CGFloat bw = self.borderWidth;
        self.textLabel.hidden = NO;
        const CGFloat avail_w = std::max<CGFloat>(0.0, w - (bw > 0.0 ? 42.0 : 41.0) - 2.0 * bw);
        const CGSize tsz = [self.textLabel sizeThatFits:CGSizeMake(avail_w, h)];
        const CGFloat lbl_h = std::min<CGFloat>(tsz.height, h);
        const CGFloat pad_y = std::max<CGFloat>(0.0, (h - std::max<CGFloat>(21.0, lbl_h)) * 0.5);
        self.textLabel.frame = CGRectMake((bw > 0.0 ? 35.0 : 34.0) + bw, pad_y - 2.0, avail_w, lbl_h + 4.0);
    }
    else if (self.textLabel != nil)
    {
        self.textLabel.hidden = YES;
    }
}

- (CGSize)sizeThatFits:(CGSize)size
{
    const CGFloat bw = self.borderWidth;
    const CGFloat avail = std::max<CGFloat>(0.0, size.width - (bw > 0.0 ? 42.0 : 41.0) - 2.0 * bw);
    const CGSize tsz = self.textLabel != nil ? [self.textLabel sizeThatFits:CGSizeMake(avail, size.height)] : CGSizeZero;
    return CGSizeMake((bw > 0.0 ? 35.0 : 34.0) + tsz.width + 7.0 + (2.0 * bw),
                      std::max<CGFloat>(21.0, tsz.height) + (bw > 0.0 ? 16.0 : 14.0) + (2.0 * bw));
}

- (void)drawRect:(CGRect)rect
{
    if (self.hasCustomChildren != NO)
    {
        return;
    }
    CGContextRef const ctx = UIGraphicsGetCurrentContext();
    if (ctx == nullptr)
    {
        return;
    }
    const CGFloat bw = self.borderWidth;
    if (self.borderFillColor != nil || (bw > 0.0 && self.borderStrokeColor != nil))
    {
        const CGFloat w = rect.size.width;
        const CGFloat h = rect.size.height;
        const CGFloat r = std::max<CGFloat>(0.0, self.borderCornerRadius);
        if (bw > 0.0)
        {
            const CGRect box = CGRectInset(rect, 0.5, 0.5);
            if (box.size.width > 0.0 && box.size.height > 0.0 && w > 0.0 && h > 0.0)
            {
                CGPathRef const raw =
                    natui_uikit_detail::create_rounded_rect_path(rect, natui::gfx::corner_radius{r, r, r, r});
                const CGFloat sx = box.size.width / w;
                const CGFloat sy = box.size.height / h;
                const CGFloat tx = box.origin.x - (sx * rect.origin.x);
                const CGFloat ty = box.origin.y - (sy * rect.origin.y);
                CGAffineTransform tr = CGAffineTransformMake(sx, 0.0, 0.0, sy, tx, ty);
                CGPathRef const clip_path = CGPathCreateCopyByTransformingPath(raw, &tr);
                CGPathRelease(raw);
                CGContextSaveGState(ctx);
                CGContextAddPath(ctx, clip_path);
                CGContextClip(ctx);
                if (self.borderFillColor != nil)
                {
                    CGContextSetFillColorWithColor(ctx, self.borderFillColor.CGColor);
                    CGContextAddPath(ctx, clip_path);
                    CGContextDrawPath(ctx, kCGPathFill);
                }
                if (self.borderStrokeColor != nil)
                {
                    CGContextAddPath(ctx, clip_path);
                    CGContextSetStrokeColorWithColor(ctx, self.borderStrokeColor.CGColor);
                    CGContextSetLineWidth(ctx, 2.0 * bw);
                    CGContextStrokePath(ctx);
                }
                CGContextRestoreGState(ctx);
                CGPathRelease(clip_path);
            }
        }
        else
        {
            const CGRect box = CGRectInset(rect, 0.5, 0.5);
            if (box.size.width > 0.0 && box.size.height > 0.0 && w > 0.0 && h > 0.0)
            {
                CGPathRef clip_path = nullptr;
                if (r <= 0.0 && w > 1.0 && h > 1.0)
                {
                    constexpr CGFloat k_ratio = 0.551784777779014;
                    constexpr CGFloat cr = -1.0;
                    constexpr CGFloat handle_offset = cr * k_ratio;
                    constexpr CGFloat corner_offset = cr - handle_offset;
                    const CGFloat min_x = rect.origin.x;
                    const CGFloat min_y = rect.origin.y;
                    const CGFloat max_x = min_x + w;
                    const CGFloat max_y = min_y + h;
                    CGMutablePathRef const raw = CGPathCreateMutable();
                    CGPathMoveToPoint(raw, nullptr, min_x, min_y + cr);
                    CGPathAddCurveToPoint(raw, nullptr, min_x, min_y + corner_offset, min_x + corner_offset, min_y,
                                          min_x + cr, min_y);
                    CGPathAddLineToPoint(raw, nullptr, max_x - cr, min_y);
                    CGPathAddCurveToPoint(raw, nullptr, max_x - corner_offset, min_y, max_x, min_y + corner_offset,
                                          max_x, min_y + cr);
                    CGPathAddLineToPoint(raw, nullptr, max_x, max_y - cr);
                    CGPathAddCurveToPoint(raw, nullptr, max_x, max_y - corner_offset, max_x - corner_offset, max_y,
                                          max_x - cr, max_y);
                    CGPathAddLineToPoint(raw, nullptr, min_x + cr, max_y);
                    CGPathAddCurveToPoint(raw, nullptr, min_x + corner_offset, max_y, min_x, max_y - corner_offset,
                                          min_x, max_y - cr);
                    CGPathCloseSubpath(raw);
                    const CGFloat sx = (w - 1.0) / (w + 2.0);
                    const CGFloat sy = (h - 1.0) / (h + 2.0);
                    const CGFloat tx = box.origin.x - (sx * (min_x - 1.0));
                    const CGFloat ty = box.origin.y - (sy * (min_y - 1.0));
                    CGAffineTransform tr = CGAffineTransformMake(sx, 0.0, 0.0, sy, tx, ty);
                    clip_path = CGPathCreateCopyByTransformingPath(raw, &tr);
                    CGPathRelease(raw);
                }
                else
                {
                    clip_path =
                        natui_uikit_detail::create_rounded_rect_path(box, natui::gfx::corner_radius{r, r, r, r});
                }
                CGContextSaveGState(ctx);
                CGContextAddPath(ctx, clip_path);
                CGContextClip(ctx);
                if (self.borderFillColor != nil)
                {
                    CGContextSetFillColorWithColor(ctx, self.borderFillColor.CGColor);
                    CGContextAddPath(ctx, clip_path);
                    CGContextDrawPath(ctx, kCGPathFill);
                }
                CGContextRestoreGState(ctx);
                CGPathRelease(clip_path);
            }
        }
    }
    const CGFloat d = 21.0;
    const CGFloat lw = 2.0;
    const CGFloat pad_x = (bw > 0.0 ? 8.0 : 7.0) + bw;
    const CGRect outer = CGRectMake(pad_x, (rect.size.height - d) * 0.5, d, d);
    UIColor* const baseCol = self.ringColor != nil ? self.ringColor : [UIColor blackColor];
    UIColor* const col = self.enabled ? baseCol : [baseCol colorWithAlphaComponent:0.45];
    CGContextSetStrokeColorWithColor(ctx, col.CGColor);
    CGContextSetLineWidth(ctx, lw);
    CGContextStrokeEllipseInRect(ctx, CGRectInset(outer, lw * 0.5, lw * 0.5));
    if (self.checked != NO)
    {
        CGContextSetFillColorWithColor(ctx, col.CGColor);
        CGContextFillEllipseInRect(ctx, CGRectInset(outer, 5.0, 5.0));
    }
}
@end

@interface NatuiSlider : UISlider
@property(nonatomic, strong) UIColor* natuiThumbColor;
@property(nonatomic, assign) BOOL hasCustomMinTrack;
@property(nonatomic, assign) BOOL hasCustomMaxTrack;
@end

@implementation NatuiSlider
@end

@interface NatuiStepperView : UIView
@property(nonatomic, strong) UIStepper* stepper;
@property(nonatomic, assign) BOOL darkTheme;
@property(nonatomic, assign) BOOL suppressFallbackDraw;
@end

@implementation NatuiStepperView
- (instancetype)initWithFrame:(CGRect)frame
{
    self = [super initWithFrame:frame];
    if (self != nil)
    {
        self.stepper = [[UIStepper alloc] initWithFrame:CGRectZero];
#if TARGET_OS_MACCATALYST
        self.opaque = NO;
        self.stepper.alpha = 0.01;
#endif
        [self addSubview:self.stepper];
    }
    return self;
}

- (CGSize)sizeThatFits:(CGSize)size
{
    return [self.stepper sizeThatFits:size];
}

- (void)layoutSubviews
{
    [super layoutSubviews];
    const CGSize sz = [self.stepper sizeThatFits:self.bounds.size];
    const CGFloat h = self.bounds.size.height;
    self.stepper.frame = CGRectMake(0.0, (h - sz.height) * 0.5, sz.width, sz.height);
#if TARGET_OS_MACCATALYST
    [self setNeedsDisplay];
#endif
}

#if TARGET_OS_MACCATALYST
- (void)drawRect:(CGRect)rect
{
    (void)rect;
    if (self.suppressFallbackDraw != NO)
    {
        return;
    }
    CGContextRef const cg = UIGraphicsGetCurrentContext();
    if (cg == nullptr)
    {
        return;
    }
    const CGRect pill = CGRectMake(
        0.5, (self.bounds.size.height - 32.0) * 0.5, std::min<CGFloat>(self.bounds.size.width - 0.5, 93.0), 32.0);
    if (pill.size.width <= 0.0 || pill.size.height <= 0.0)
    {
        return;
    }
    const BOOL is_dark = self.darkTheme;
    UIColor* const fill_col = is_dark ? [UIColor colorWithWhite:1.0 alpha:0.05]
                                      : [UIColor colorWithWhite:0.0 alpha:0.047];
    UIColor* const div_col = is_dark ? [UIColor colorWithWhite:1.0 alpha:0.247]
                                     : [UIColor colorWithWhite:0.0 alpha:0.26];
    UIColor* const sym_on = is_dark ? [UIColor colorWithWhite:1.0 alpha:0.855]
                                    : [UIColor colorWithWhite:0.0 alpha:0.855];
    UIColor* const sym_off = is_dark ? [UIColor colorWithWhite:1.0 alpha:0.250]
                                     : [UIColor colorWithWhite:0.0 alpha:0.264];
    const BOOL dec_enabled = (self.stepper.value > self.stepper.minimumValue);
    const BOOL inc_enabled = (self.stepper.value < self.stepper.maximumValue);

    CGPathRef const pill_cg = natui_uikit_detail::create_continuous_capsule_path(pill);
    CGContextSetFillColorWithColor(cg, fill_col.CGColor);
    CGContextAddPath(cg, pill_cg);
    CGContextFillPath(cg);
    CGPathRelease(pill_cg);

    UIBezierPath* const div_bp = [UIBezierPath
        bezierPathWithRoundedRect:CGRectMake(CGRectGetMidX(pill) - 0.5, CGRectGetMinY(pill) + 4.05, 1.0, 23.9)
                     cornerRadius:0.5];
    [div_col setFill];
    [div_bp fill];

    CGContextSetLineWidth(cg, (dec_enabled != NO) ? 1.74 : 1.82);
    CGContextSetLineCap(cg, kCGLineCapRound);
    const CGFloat cy_dec = CGRectGetMidY(pill) + (dec_enabled != NO ? 0.13 : 0.05);
    const CGFloat cy_inc = CGRectGetMidY(pill) + 0.46;
    const CGFloat cx_dec = CGRectGetMinX(pill) + pill.size.width * 0.25 + (dec_enabled != NO ? -0.21 : 0.165);
    const CGFloat cx_inc = CGRectGetMinX(pill) + pill.size.width * 0.75 - 0.22;
    const CGFloat arm_dec = (dec_enabled != NO) ? 5.68 : 6.055;
    const CGFloat arm_inc = 5.68;
    CGContextSetStrokeColorWithColor(cg, (dec_enabled != NO ? sym_on : sym_off).CGColor);
    CGContextMoveToPoint(cg, cx_dec - arm_dec, cy_dec);
    CGContextAddLineToPoint(cg, cx_dec + arm_dec, cy_dec);
    CGContextStrokePath(cg);

    CGContextSetLineWidth(cg, 1.74);
    CGContextSetStrokeColorWithColor(cg, (inc_enabled != NO ? sym_on : sym_off).CGColor);
    CGContextMoveToPoint(cg, cx_inc - arm_inc, cy_inc);
    CGContextAddLineToPoint(cg, cx_inc + arm_inc, cy_inc);
    CGContextMoveToPoint(cg, cx_inc, cy_inc - arm_inc);
    CGContextAddLineToPoint(cg, cx_inc, cy_inc + arm_inc);
    CGContextStrokePath(cg);
}
#endif
@end

@interface NatuiEditor : UITextView
@property(nonatomic, strong) UILabel* placeholderLabel;
@property(nonatomic, assign) int verticalAlignment;
@end

@implementation NatuiEditor
- (instancetype)initWithFrame:(CGRect)frame textContainer:(NSTextContainer*)textContainer
{
    self = [super initWithFrame:frame textContainer:textContainer];
    if (self != nil)
    {
        self.backgroundColor = [UIColor clearColor];
        self.scrollEnabled = NO;
        self.placeholderLabel = [[UILabel alloc] initWithFrame:CGRectZero];
        self.placeholderLabel.numberOfLines = 0;
        self.placeholderLabel.font = [UIFont systemFontOfSize:14.0];
        [self addSubview:self.placeholderLabel];
    }
    return self;
}

- (void)layoutSubviews
{
    [super layoutSubviews];
    if (self.bounds.size.width > 0.0 && self.bounds.size.height > 0.0)
    {
        const UIEdgeInsets prev_insets = self.textContainerInset;
        CGFloat top_inset = 8.0;
        if (self.verticalAlignment != 0)
        {
            self.textContainerInset = UIEdgeInsetsMake(8.0, 0.0, 8.0, 0.0);
            const CGFloat content_h = [self sizeThatFits:CGSizeMake(self.bounds.size.width, CGFLOAT_MAX)].height;
            const CGFloat text_h = std::max<CGFloat>(0.0, content_h - 16.0);
            const CGFloat h = self.bounds.size.height;
            if (self.verticalAlignment == 1)
            {
                top_inset = std::max<CGFloat>(8.0, (h - text_h) * 0.5);
            }
            else if (self.verticalAlignment == 2)
            {
                top_inset = std::max<CGFloat>(8.0, h - text_h - 8.0);
            }
        }
        if (std::abs(prev_insets.top - top_inset) > 0.25)
        {
            self.textContainerInset = UIEdgeInsetsMake(top_inset, 0.0, 8.0, 0.0);
        }
        else if (self.verticalAlignment != 0 && std::abs(prev_insets.top - 8.0) > 0.25)
        {
            self.textContainerInset = prev_insets;
        }
    }
    if (self.placeholderLabel != nil)
    {
        self.placeholderLabel.hidden = (self.text != nil && self.text.length > 0) ? YES : NO;
        const CGFloat pad_x = self.textContainer.lineFragmentPadding;
        const CGFloat avail_w = std::max<CGFloat>(0.0, self.bounds.size.width - (pad_x * 2.0));
        const CGSize psz = [self.placeholderLabel sizeThatFits:CGSizeMake(avail_w, CGFLOAT_MAX)];
        self.placeholderLabel.frame = CGRectMake(pad_x, self.textContainerInset.top, avail_w, psz.height);
    }
}
@end

@interface NatuiShapeView : UIView
{
    natui::gfx::paint _fillPaint;
    natui::gfx::paint _strokePaint;
    natui::core::point_list _points;
    std::string _pathData;
}
@property(nonatomic, assign) natui::core::control_kind shapeKind;
@property(nonatomic, assign) CGFloat strokeThickness;
@property(nonatomic, copy) NSArray<NSNumber*>* strokeDashArray;
@property(nonatomic, assign) CGFloat strokeDashOffset;
@property(nonatomic, assign) CGLineJoin strokeLineJoin;
@property(nonatomic, assign) CGLineCap strokeLineCap;
@property(nonatomic, assign) natui::core::fill_rule fillRule;
@property(nonatomic, assign) natui::core::stretch_mode shapeAspect;
@property(nonatomic, assign) double pathRenderRotation;
@property(nonatomic, assign) CGFloat radiusX;
@property(nonatomic, assign) CGFloat radiusY;
@property(nonatomic, assign) CGPoint lineStart;
@property(nonatomic, assign) CGPoint lineEnd;
- (void)setFillPaint:(const natui::gfx::paint&)p;
- (void)setStrokePaint:(const natui::gfx::paint&)p;
- (void)setPointList:(const natui::core::point_list&)pts;
- (void)setSvgPathData:(std::string_view)d;
- (const natui::gfx::paint&)fillPaint;
- (const natui::gfx::paint&)strokePaint;
- (const natui::core::point_list&)pointList;
- (std::string_view)svgPathData;
@end

@implementation NatuiShapeView
- (instancetype)initWithFrame:(CGRect)frame
{
    self = [super initWithFrame:frame];
    if (self != nil)
    {
        self.opaque = NO;
        self.backgroundColor = [UIColor clearColor];
        self.strokeThickness = 1.0;
        self.strokeLineJoin = kCGLineJoinMiter;
        self.strokeLineCap = kCGLineCapButt;
        self.fillRule = natui::core::fill_rule::even_odd;
        self.shapeAspect = natui::core::stretch_mode::none;
    }
    return self;
}

- (void)setFillPaint:(const natui::gfx::paint&)p
{
    _fillPaint = p;
}

- (void)setStrokePaint:(const natui::gfx::paint&)p
{
    _strokePaint = p;
}

- (void)setPointList:(const natui::core::point_list&)pts
{
    _points = pts;
}

- (void)setSvgPathData:(std::string_view)d
{
    _pathData.assign(d);
}

- (const natui::gfx::paint&)fillPaint
{
    return _fillPaint;
}

- (const natui::gfx::paint&)strokePaint
{
    return _strokePaint;
}

- (const natui::core::point_list&)pointList
{
    return _points;
}

- (std::string_view)svgPathData
{
    return _pathData;
}

- (void)drawRect:(CGRect)rect
{
    CGContextRef const ctx = UIGraphicsGetCurrentContext();
    if (ctx == nullptr || rect.size.width <= 0.0 || rect.size.height <= 0.0)
    {
        return;
    }
    const bool has_stroke =
        !std::holds_alternative<std::monostate>(_strokePaint) && self.strokeThickness > 0.0;
    const CGFloat st_half = has_stroke ? (static_cast<CGFloat>(std::max(0.0, self.strokeThickness)) * 0.5) : 0.0;
    const CGRect shapeRect = CGRectInset(rect, st_half, st_half);

    CGMutablePathRef rawPath = CGPathCreateMutable();
    switch (self.shapeKind)
    {
        case natui::core::control_kind::ellipse:
            if (shapeRect.size.width > 0.0 && shapeRect.size.height > 0.0)
            {
                const CGRect boundsShapeRect = CGRectInset(self.bounds, st_half, st_half);
                const CGRect pathRect =
                    (boundsShapeRect.size.width > 0.0 && boundsShapeRect.size.height > 0.0) ? boundsShapeRect
                                                                                            : shapeRect;
                natui_uikit_detail::append_maui_ellipse(
                    rawPath, natui_uikit_detail::maui_transform_ellipse_rect(pathRect, shapeRect));
            }
            break;
        case natui::core::control_kind::rectangle:
            if (shapeRect.size.width > 0.0 && shapeRect.size.height > 0.0)
            {
                const CGFloat max_r = std::min(shapeRect.size.width, shapeRect.size.height) * 0.5;
                const CGFloat cr = std::clamp<CGFloat>(std::max(self.radiusX, self.radiusY), 0.0, max_r);
                if (cr > 0.0)
                {
                    natui_uikit_detail::append_maui_rounded_rect(rawPath, shapeRect, cr);
                }
                else
                {
                    CGPathAddRect(rawPath, nullptr, shapeRect);
                }
            }
            break;
        case natui::core::control_kind::line:
            CGPathMoveToPoint(rawPath, nullptr, self.lineStart.x, self.lineStart.y);
            CGPathAddLineToPoint(rawPath, nullptr, self.lineEnd.x, self.lineEnd.y);
            break;
        case natui::core::control_kind::polygon:
        case natui::core::control_kind::polyline:
            if (!_points.empty())
            {
                CGPathMoveToPoint(rawPath, nullptr, static_cast<CGFloat>(_points[0].x),
                                  static_cast<CGFloat>(_points[0].y));
                for (std::size_t i = 1; i < _points.size(); ++i)
                {
                    CGPathAddLineToPoint(rawPath, nullptr, static_cast<CGFloat>(_points[i].x),
                                         static_cast<CGFloat>(_points[i].y));
                }
                if (self.shapeKind == natui::core::control_kind::polygon)
                {
                    CGPathCloseSubpath(rawPath);
                }
            }
            break;
        case natui::core::control_kind::path_shape:
            if (const auto parsed = natui::gfx::path::try_parse_svg(_pathData))
            {
                CGAffineTransform xform = CGAffineTransformIdentity;
                const natui::gfx::rect pb = parsed->bounds();
                if (self.shapeAspect != natui::core::stretch_mode::none && pb.width > 0.0 && pb.height > 0.0 &&
                    shapeRect.size.width > 0.0 && shapeRect.size.height > 0.0)
                {
                    const CGFloat sx = shapeRect.size.width / static_cast<CGFloat>(pb.width);
                    const CGFloat sy = shapeRect.size.height / static_cast<CGFloat>(pb.height);
                    CGFloat ux = sx;
                    CGFloat uy = sy;
                    if (self.shapeAspect == natui::core::stretch_mode::uniform)
                    {
                        ux = uy = std::min(sx, sy);
                    }
                    else if (self.shapeAspect == natui::core::stretch_mode::uniform_to_fill)
                    {
                        ux = uy = std::max(sx, sy);
                    }
                    CGFloat dx = shapeRect.origin.x - static_cast<CGFloat>(pb.x) * ux;
                    CGFloat dy = shapeRect.origin.y - static_cast<CGFloat>(pb.y) * uy;
                    if (self.shapeAspect == natui::core::stretch_mode::uniform)
                    {
                        dx += (shapeRect.size.width - static_cast<CGFloat>(pb.width) * ux) * 0.5;
                        dy += (shapeRect.size.height - static_cast<CGFloat>(pb.height) * uy) * 0.5;
                    }
                    xform = CGAffineTransformMake(ux, 0.0, 0.0, uy, dx, dy);
                }
                if (std::abs(self.pathRenderRotation) > 1e-6)
                {
                    const double rad = self.pathRenderRotation * 0.017453292519943295;
                    const CGAffineTransform rot = CGAffineTransformMakeRotation(static_cast<CGFloat>(rad));
                    xform = CGAffineTransformConcat(xform, rot);
                    CGContextClipToRect(ctx, rect);
                }
                natui_uikit_detail::append_svg_path_to_cgpath(rawPath, *parsed, xform);
            }
            break;
        default:
            break;
    }

    CGPathRef path = rawPath;
    const bool clamp_none =
        (self.shapeKind == natui::core::control_kind::line || self.shapeKind == natui::core::control_kind::polygon ||
         self.shapeKind == natui::core::control_kind::polyline ||
         (self.shapeKind == natui::core::control_kind::path_shape &&
          self.shapeAspect == natui::core::stretch_mode::none));
    if (clamp_none)
    {
        const CGRect pb = CGPathGetPathBoundingBox(rawPath);
        if (!CGRectIsNull(pb) && !CGRectIsInfinite(pb))
        {
            const CGFloat vb_left = CGRectGetMinX(shapeRect);
            const CGFloat vb_top = CGRectGetMinY(shapeRect);
            const CGFloat vb_right = CGRectGetMaxX(shapeRect);
            const CGFloat vb_bottom = CGRectGetMaxY(shapeRect);
            CGFloat tx = 0.0;
            CGFloat ty = 0.0;
            if (vb_left > CGRectGetMinX(pb))
            {
                tx = vb_left - CGRectGetMinX(pb);
            }
            else if (CGRectGetMaxX(pb) > vb_right)
            {
                tx = vb_right - CGRectGetMaxX(pb);
            }
            if (vb_top > CGRectGetMinY(pb))
            {
                ty = vb_top - CGRectGetMinY(pb);
            }
            else if (CGRectGetMaxY(pb) > vb_bottom)
            {
                ty = vb_bottom - CGRectGetMaxY(pb);
            }
            if (std::abs(tx) > 1e-6 || std::abs(ty) > 1e-6)
            {
                CGAffineTransform tr = CGAffineTransformMakeTranslation(tx, ty);
                CGPathRef const moved = CGPathCreateCopyByTransformingPath(rawPath, &tr);
                if (moved != nullptr)
                {
                    CGPathRelease(rawPath);
                    path = moved;
                }
            }
        }
    }

    if (!std::holds_alternative<std::monostate>(_fillPaint))
    {
        if (const auto sc = natui::gfx::try_solid_color(_fillPaint))
        {
            if (sc->a > 0.0F)
            {
                CGContextSaveGState(ctx);
                CGContextAddPath(ctx, path);
                if (self.fillRule == natui::core::fill_rule::even_odd)
                {
                    CGContextEOClip(ctx);
                }
                else
                {
                    CGContextClip(ctx);
                }
                CGContextAddPath(ctx, path);
                CGContextSetFillColorWithColor(ctx, natui_uikit_detail::to_ui_col(*sc).CGColor);
                if (self.fillRule == natui::core::fill_rule::even_odd)
                {
                    CGContextEOFillPath(ctx);
                }
                else
                {
                    CGContextFillPath(ctx);
                }
                CGContextRestoreGState(ctx);
            }
        }
        else
        {
            CGContextSaveGState(ctx);
            CGContextAddPath(ctx, path);
            if (self.fillRule == natui::core::fill_rule::even_odd)
            {
                CGContextEOClip(ctx);
            }
            else
            {
                CGContextClip(ctx);
            }
            natui_uikit_detail::draw_paint_gradient(ctx, _fillPaint, rect);
            CGContextRestoreGState(ctx);
        }
    }

    if (has_stroke)
    {
        if (const auto sc = natui::gfx::try_solid_color(_strokePaint))
        {
            if (sc->a > 0.0F)
            {
                CGContextSaveGState(ctx);
                CGContextAddPath(ctx, path);
                CGContextSetStrokeColorWithColor(ctx, natui_uikit_detail::to_ui_col(*sc).CGColor);
                CGContextSetLineWidth(ctx, self.strokeThickness);
                CGContextSetLineJoin(ctx, self.strokeLineJoin);
                CGContextSetLineCap(ctx, self.strokeLineCap);
                if (self.strokeDashArray != nil && self.strokeDashArray.count > 0)
                {
                    const CGFloat scale_w = std::max<CGFloat>(1.0, self.strokeThickness);
                    std::vector<CGFloat> lengths;
                    lengths.reserve(self.strokeDashArray.count);
                    for (NSNumber* n in self.strokeDashArray)
                    {
                        lengths.push_back(std::max<CGFloat>(0.0, static_cast<CGFloat>(n.doubleValue)) * scale_w);
                    }
                    CGContextSetLineDash(ctx, self.strokeDashOffset * scale_w, lengths.data(), lengths.size());
                }
                CGContextStrokePath(ctx);
                CGContextRestoreGState(ctx);
            }
        }
    }

    CGPathRelease(path);
}
@end

@interface NatuiIndicatorView : UIPageControl
@property(nonatomic, assign) NSInteger count;
@property(nonatomic, assign) NSInteger position;
@property(nonatomic, assign) CGFloat indicatorSize;
@property(nonatomic, assign) NSInteger maximumVisible;
@property(nonatomic, assign) BOOL hideSingle;
@property(nonatomic, assign) BOOL isSquare;
@property(nonatomic, strong) UIColor* indicatorColor;
@property(nonatomic, strong) UIColor* selectedIndicatorColor;
- (void)syncIndicatorState;
@end

@implementation NatuiIndicatorView
- (instancetype)initWithFrame:(CGRect)frame
{
    self = [super initWithFrame:frame];
    if (self != nil)
    {
        self.opaque = NO;
        self.backgroundColor = [UIColor clearColor];
        self.clipsToBounds = NO;
        self.layer.masksToBounds = NO;
        self.indicatorSize = 6.0;
        self.maximumVisible = 1000000;
        self.hideSingle = YES;
        if (@available(iOS 14.0, macCatalyst 14.0, *))
        {
            self.allowsContinuousInteraction = NO;
            self.backgroundStyle = UIPageControlBackgroundStyleMinimal;
        }
    }
    return self;
}

- (NSInteger)visibleCount
{
    if (self.count <= 0 || (self.hideSingle != NO && self.count == 1))
    {
        return 0;
    }
    return std::min<NSInteger>(self.count, std::max<NSInteger>(1, self.maximumVisible));
}

- (void)syncIndicatorState
{
    const NSInteger vis = [self visibleCount];
    self.hidesForSinglePage = self.hideSingle;
    self.numberOfPages = vis;
    if (vis > 0)
    {
        const NSInteger clamped = std::clamp<NSInteger>(self.position, 0, vis - 1);
        self.currentPage = clamped;
    }
    else
    {
        self.currentPage = 0;
    }
    self.pageIndicatorTintColor =
        self.indicatorColor != nil ? self.indicatorColor : [UIColor colorWithWhite:211.0 / 255.0 alpha:1.0];
    self.currentPageIndicatorTintColor =
        self.selectedIndicatorColor != nil ? self.selectedIndicatorColor : [UIColor blackColor];
    [self setNeedsLayout];
}

- (void)applySquareImagesInView:(UIView*)root
{
    for (UIView* v in root.subviews)
    {
        if ([v isKindOfClass:[UIImageView class]])
        {
            UIImageView* const iv = static_cast<UIImageView*>(v);
            iv.image = [UIImage systemImageNamed:@"squareshape.fill"];
        }
        else if (v.subviews.count > 0)
        {
            [self applySquareImagesInView:v];
        }
    }
}

- (CGSize)sizeThatFits:(CGSize)size
{
    const NSInteger vis = [self visibleCount];
    if (vis <= 0)
    {
        return CGSizeZero;
    }
    return [super sizeThatFits:size];
}

- (void)layoutSubviews
{
    [super layoutSubviews];
    const CGFloat scale = std::max<CGFloat>(2.0, self.indicatorSize) / 6.0;
    const CGAffineTransform xform =
        (std::abs(scale - 1.0) > 0.001) ? CGAffineTransformMakeScale(scale, scale) : CGAffineTransformIdentity;
    for (UIView* sub in self.subviews)
    {
        sub.transform = xform;
    }
    if (self.isSquare != NO)
    {
        [self applySquareImagesInView:self];
    }
}
@end

@interface NatuiBorderLayer : CALayer
@property(nonatomic, strong) UIColor* borderFillColor;
@property(nonatomic, assign) BOOL borderFillHasGradient;
@property(nonatomic, assign) BOOL borderFillIsRadial;
@property(nonatomic, assign) CGPoint borderFillStartPoint;
@property(nonatomic, assign) CGPoint borderFillEndPoint;
@property(nonatomic, assign) CGFloat borderFillRadiusRatio;
@property(nonatomic, copy) NSArray<UIColor*>* borderFillStopColors;
@property(nonatomic, copy) NSArray<NSNumber*>* borderFillStopOffsets;
@property(nonatomic, strong) UIColor* borderStrokeColor;
@property(nonatomic, assign) CGFloat borderStrokeThickness;
@property(nonatomic, copy) NSArray<NSNumber*>* borderStrokeDash;
@property(nonatomic, assign) CGFloat borderStrokeDashPhase;
@property(nonatomic, assign) CGLineCap borderLineCap;
@property(nonatomic, assign) CGLineJoin borderLineJoin;
@property(nonatomic, assign) CGFloat borderMiterLimit;
@property(nonatomic, assign) BOOL borderUseEvenOdd;
- (void)setClipPath:(CGPathRef)path;
- (CGPathRef)clipPath;
@end

@implementation NatuiBorderLayer
{
    CGPathRef _clipPath;
}

- (instancetype)init
{
    self = [super init];
    if (self != nil)
    {
        self.opaque = NO;
        self.needsDisplayOnBoundsChange = YES;
        self.borderLineCap = kCGLineCapButt;
        self.borderLineJoin = kCGLineJoinMiter;
        self.borderMiterLimit = 10.0;
        self.borderUseEvenOdd = NO;
    }
    return self;
}

- (void)dealloc
{
    if (_clipPath != nullptr)
    {
        CGPathRelease(_clipPath);
        _clipPath = nullptr;
    }
}

- (void)setClipPath:(CGPathRef)path
{
    if (_clipPath == path)
    {
        return;
    }
    if (_clipPath != nullptr)
    {
        CGPathRelease(_clipPath);
        _clipPath = nullptr;
    }
    if (path != nullptr)
    {
        _clipPath = CGPathRetain(path);
    }
}

- (CGPathRef)clipPath
{
    return _clipPath;
}

- (void)drawInContext:(CGContextRef)ctx
{
    [super drawInContext:ctx];
    if (_clipPath == nullptr)
    {
        return;
    }
    CGContextSaveGState(ctx);
    CGContextAddPath(ctx, _clipPath);
    if (self.borderUseEvenOdd != NO)
    {
        CGContextEOClip(ctx);
    }
    else
    {
        CGContextClip(ctx);
    }
    if (self.borderFillHasGradient != NO && self.borderFillStopColors != nil && self.borderFillStopColors.count > 0U)
    {
        draw_cg_gradient(ctx, self.bounds, self.borderFillIsRadial != NO, self.borderFillStartPoint,
                         self.borderFillEndPoint, self.borderFillRadiusRatio, self.borderFillStopColors,
                         self.borderFillStopOffsets);
    }
    else if (self.borderFillColor != nil)
    {
        CGContextSetFillColorWithColor(ctx, self.borderFillColor.CGColor);
        CGContextAddPath(ctx, _clipPath);
        CGContextDrawPath(ctx, self.borderUseEvenOdd != NO ? kCGPathEOFill : kCGPathFill);
    }
    if (self.borderStrokeThickness > 0.0 && self.borderStrokeColor != nil)
    {
        if (self.borderStrokeDash != nil && self.borderStrokeDash.count > 0U)
        {
            std::vector<CGFloat> lengths;
            lengths.reserve(self.borderStrokeDash.count);
            for (NSNumber* n in self.borderStrokeDash)
            {
                lengths.push_back(static_cast<CGFloat>(n.doubleValue));
            }
            CGContextSetLineDash(ctx, self.borderStrokeDashPhase, lengths.data(), lengths.size());
        }
        CGContextSetLineWidth(ctx, 2.0 * self.borderStrokeThickness);
        CGContextSetLineCap(ctx, self.borderLineCap);
        CGContextSetLineJoin(ctx, self.borderLineJoin);
        CGContextSetMiterLimit(ctx, self.borderMiterLimit);
        CGContextAddPath(ctx, _clipPath);
        CGContextSetStrokeColorWithColor(ctx, self.borderStrokeColor.CGColor);
        CGContextDrawPath(ctx, kCGPathStroke);
    }
    CGContextRestoreGState(ctx);
}
@end

@interface NatuiBorderView : UIView
@property(nonatomic, assign) BOOL hasContentClipRect;
@property(nonatomic, assign) CGRect contentClipRect;
@property(nonatomic, assign) BOOL contentClipEvenOdd;
- (void)setContentClipPath:(CGPathRef)path;
- (void)applyContentClipMask;
@end

@implementation NatuiBorderView
{
    CGPathRef _contentClipPath;
}

- (void)dealloc
{
    if (_contentClipPath != nullptr)
    {
        CGPathRelease(_contentClipPath);
        _contentClipPath = nullptr;
    }
}

- (void)setContentClipPath:(CGPathRef)path
{
    if (_contentClipPath == path)
    {
        return;
    }
    if (_contentClipPath != nullptr)
    {
        CGPathRelease(_contentClipPath);
        _contentClipPath = nullptr;
    }
    if (path != nullptr)
    {
        _contentClipPath = CGPathRetain(path);
    }
}

- (void)applyContentClipMask
{
    NSString* const maskName = @"natui_border_content_mask";
    if (!self.hasContentClipRect && _contentClipPath == nullptr)
    {
        for (UIView* sub in self.subviews)
        {
            if (sub.layer.mask != nil && [sub.layer.mask.name isEqualToString:maskName])
            {
                sub.layer.mask = nil;
            }
        }
        return;
    }
    const CGRect clip = self.contentClipRect;
    for (UIView* sub in self.subviews)
    {
        const CGRect sf = sub.frame;
        if (CGRectIsEmpty(sf))
        {
            continue;
        }
        if (sub.layer.mask != nil && ![sub.layer.mask.name isEqualToString:maskName])
        {
            continue;
        }
        CAShapeLayer* sm = [sub.layer.mask isKindOfClass:[CAShapeLayer class]]
                               ? static_cast<CAShapeLayer*>(sub.layer.mask)
                               : [CAShapeLayer layer];
        sm.name = maskName;
        sm.frame = sub.bounds;
        sm.contentsScale = natui_uikit_detail::native_display_scale();
        sm.fillColor = [UIColor blackColor].CGColor;
        sm.strokeColor = nil;
        sm.fillRule = (self.contentClipEvenOdd != NO) ? kCAFillRuleEvenOdd : kCAFillRuleNonZero;
        if (_contentClipPath != nullptr)
        {
            CGAffineTransform tr = CGAffineTransformMakeTranslation(-sf.origin.x, -sf.origin.y);
            CGPathRef const p = CGPathCreateCopyByTransformingPath(_contentClipPath, &tr);
            sm.path = p;
            CGPathRelease(p);
        }
        else
        {
            const CGRect local_clip = CGRectOffset(clip, -sf.origin.x, -sf.origin.y);
            CGPathRef const p = CGPathCreateWithRect(local_clip, nullptr);
            sm.path = p;
            CGPathRelease(p);
        }
        sub.layer.mask = sm;
    }
}

- (void)layoutSubviews
{
    [super layoutSubviews];
    if (self.hasContentClipRect || _contentClipPath != nullptr)
    {
        [self applyContentClipMask];
    }
}
@end

@interface NatuiTableSectionView : UIView
@property(nonatomic, strong) UILabel* titleLabel;
@property(nonatomic, strong) UIView* separatorView;
@end

@implementation NatuiTableSectionView
- (instancetype)initWithFrame:(CGRect)frame
{
    self = [super initWithFrame:frame];
    if (self != nil)
    {
        self.backgroundColor = [UIColor clearColor];
        self.titleLabel = [[UILabel alloc] initWithFrame:CGRectZero];
#if TARGET_OS_MACCATALYST
        self.titleLabel.font = [UIFont systemFontOfSize:17.0 weight:UIFontWeightSemibold];
#else
        self.titleLabel.font = [UIFont boldSystemFontOfSize:17.0];
#endif
        [self addSubview:self.titleLabel];
        self.separatorView = [[UIView alloc] initWithFrame:CGRectZero];
        [self addSubview:self.separatorView];
    }
    return self;
}

- (void)layoutSubviews
{
    [super layoutSubviews];
    const CGFloat w = self.bounds.size.width;
    const bool hasTitle = (self.titleLabel.text != nil && self.titleLabel.text.length > 0);
    self.titleLabel.hidden = hasTitle ? NO : YES;
    self.separatorView.hidden = hasTitle ? NO : YES;
    if (hasTitle)
    {
#if TARGET_OS_MACCATALYST
        self.titleLabel.frame = CGRectMake(20.0, 9.0, std::max<CGFloat>(0.0, w - 40.0), 22.0);
        self.separatorView.frame = CGRectMake(0.0, 40.5, w, 1.0);
#else
        const CGFloat titleY = (self.frame.origin.y > 0.5) ? 28.0 : 27.67;
        self.titleLabel.frame = CGRectMake(20.0, titleY, std::max<CGFloat>(0.0, w - 40.0), 22.0);
        self.separatorView.frame = CGRectMake(0.0, 55.3333, w, 1.0);
#endif
    }
}
@end

@interface NatuiTableCellView : UIView
@property(nonatomic, assign) natui::core::control_kind cellKind;
@property(nonatomic, strong) UILabel* primaryLabel;
@property(nonatomic, strong) UILabel* detailLabel;
@property(nonatomic, strong) UITextField* entryField;
@property(nonatomic, strong) UISwitch* switchControl;
@property(nonatomic, strong) UIView* bottomLine;
@end

@implementation NatuiTableCellView
- (instancetype)initWithFrame:(CGRect)frame
{
    self = [super initWithFrame:frame];
    if (self != nil)
    {
        self.primaryLabel = [[UILabel alloc] initWithFrame:CGRectZero];
        self.primaryLabel.font = [UIFont systemFontOfSize:17.0];
        [self addSubview:self.primaryLabel];
        self.detailLabel = [[UILabel alloc] initWithFrame:CGRectZero];
        self.detailLabel.font = [UIFont systemFontOfSize:15.0];
        [self addSubview:self.detailLabel];
        self.entryField = [[UITextField alloc] initWithFrame:CGRectZero];
        self.entryField.font = [UIFont systemFontOfSize:17.0];
        self.entryField.borderStyle = UITextBorderStyleNone;
        [self addSubview:self.entryField];
        self.switchControl = [[UISwitch alloc] initWithFrame:CGRectMake(0.0, 0.0, 51.0, 31.0)];
        if (@available(iOS 14.0, *))
        {
            self.switchControl.preferredStyle = UISwitchStyleSliding;
        }
        [self addSubview:self.switchControl];
        self.bottomLine = [[UIView alloc] initWithFrame:CGRectZero];
        [self addSubview:self.bottomLine];
    }
    return self;
}

- (CGSize)sizeThatFits:(CGSize)size
{
    const CGFloat w = (size.width > 0.0 && size.width < CGFLOAT_MAX) ? size.width : 300.0;
    const bool hasDetail =
        (self.cellKind == natui::core::control_kind::text_cell && self.detailLabel.text != nil &&
         self.detailLabel.text.length > 0);
#if TARGET_OS_MACCATALYST
    const CGFloat singleH = (self.cellKind == natui::core::control_kind::entry_cell) ? 49.0 : 48.5;
    return CGSizeMake(std::max<CGFloat>(200.0, w), hasDetail ? 62.0 : singleH);
#else
    const CGFloat singleH = (self.cellKind == natui::core::control_kind::entry_cell) ? 52.0 : 51.5;
    return CGSizeMake(std::max<CGFloat>(200.0, w), hasDetail ? 61.0 : singleH);
#endif
}

- (void)layoutSubviews
{
    [super layoutSubviews];
    const CGFloat w = self.bounds.size.width;
    const CGFloat h = self.bounds.size.height;
    bool isLastInSection = false;
    if ([self.superview isKindOfClass:[NatuiTableSectionView class]])
    {
        UIView* lastCell = nil;
        for (UIView* sub in self.superview.subviews)
        {
            if ([sub isKindOfClass:[NatuiTableCellView class]] && !sub.hidden)
            {
                lastCell = sub;
            }
        }
        isLastInSection = (lastCell == self);
    }
    if (isLastInSection)
    {
        self.bottomLine.frame = CGRectMake(0.0, std::max<CGFloat>(0.0, h - 1.0), w, 1.0);
    }
    else
    {
        const CGFloat bottom_inset = (self.cellKind == natui::core::control_kind::switch_cell) ? 1.5 : 1.0;
        self.bottomLine.frame =
            CGRectMake(20.0, std::max<CGFloat>(0.0, h - bottom_inset), std::max<CGFloat>(0.0, w - 40.0), 1.0);
    }
    [self bringSubviewToFront:self.bottomLine];
    const bool isText = (self.cellKind == natui::core::control_kind::text_cell);
    const bool isEntry = (self.cellKind == natui::core::control_kind::entry_cell);
    const bool isSwitch = (self.cellKind == natui::core::control_kind::switch_cell);
    const bool hasDetail = isText && (self.detailLabel.text != nil && self.detailLabel.text.length > 0);
    self.primaryLabel.hidden = (isText || isEntry || isSwitch) ? NO : YES;
    self.detailLabel.hidden = hasDetail ? NO : YES;
    self.entryField.hidden = isEntry ? NO : YES;
    self.switchControl.hidden = isSwitch ? NO : YES;
    if (isText)
    {
        if (hasDetail)
        {
#if TARGET_OS_MACCATALYST
            self.primaryLabel.frame = CGRectMake(20.0, 7.59, std::max<CGFloat>(0.0, w - 40.0), 21.0);
            self.detailLabel.frame = CGRectMake(20.0, 31.5, std::max<CGFloat>(0.0, w - 40.0), 19.0);
#else
            self.primaryLabel.frame = CGRectMake(20.0, 7.67, std::max<CGFloat>(0.0, w - 40.0), 21.0);
            self.detailLabel.frame = CGRectMake(20.0, 30.67, std::max<CGFloat>(0.0, w - 40.0), 19.0);
#endif
        }
        else
        {
            self.primaryLabel.frame = CGRectMake(20.0, 0.0, std::max<CGFloat>(0.0, w - 40.0), h);
        }
    }
    else if (isEntry)
    {
        const CGFloat lw = std::max<CGFloat>(40.0, [self.primaryLabel sizeThatFits:CGSizeMake(w * 0.5, h)].width);
#if TARGET_OS_MACCATALYST
        self.primaryLabel.frame = CGRectMake(20.0, 0.59, lw, h);
#else
        self.primaryLabel.frame = CGRectMake(20.0, 0.0, lw, h);
#endif
        const CGFloat fx = std::round(std::max<CGFloat>(w * 0.3, 20.0 + lw + 10.0));
        self.entryField.frame = CGRectMake(fx, 0.0, std::max<CGFloat>(0.0, w - fx - 20.0), h);
    }
    else if (isSwitch)
    {
        [self.switchControl sizeToFit];
        CGSize swSz = self.switchControl.bounds.size;
        if (swSz.width <= 0.0 || swSz.height <= 0.0)
        {
            swSz = CGSizeMake(51.0, 31.0);
        }
        const CGFloat sx = std::max<CGFloat>(20.0, w - 20.0 - swSz.width);
#if TARGET_OS_MACCATALYST
        const CGFloat sw_y = isLastInSection ? ((h - swSz.height) * 0.5 - 0.25) : ((h - swSz.height) * 0.5 - 0.76);
        self.switchControl.frame = CGRectMake(sx, sw_y, swSz.width, swSz.height);
        [self.switchControl layoutIfNeeded];
        const CGFloat lbl_y = isLastInSection ? 0.0 : -0.50;
        self.primaryLabel.frame = CGRectMake(20.0, lbl_y, std::max<CGFloat>(0.0, sx - 28.0), h);
#else
        const CGFloat sw_y = ((isLastInSection ? h : (h - 1.0)) - swSz.height) * 0.5 - 0.25;
        self.switchControl.frame = CGRectMake(sx, sw_y, swSz.width, swSz.height);
        [self.switchControl layoutIfNeeded];
        const CGFloat labelY = isLastInSection ? 0.1667 : -0.3333;
        self.primaryLabel.frame =
            CGRectMake(20.0, labelY, std::max<CGFloat>(0.0, sx - 28.0), std::max<CGFloat>(0.0, h - 0.5));
#endif
    }
}
@end

@interface NatuiWebDelegate : NSObject <WKNavigationDelegate>
@property(nonatomic, copy) NSString* canonicalRawRoot;
@property(nonatomic, assign) BOOL isHybrid;
@property(nonatomic, assign) BOOL loadPending;
@property(nonatomic, assign) BOOL loadFinished;
@end

@implementation NatuiWebDelegate
- (BOOL)isAllowedLocalFileURL:(NSURL*)url
{
    if (url == nil || self.canonicalRawRoot == nil || self.canonicalRawRoot.length == 0 || url.path == nil ||
        url.path.length == 0)
    {
        return NO;
    }
    const char* const raw_path = url.path.UTF8String;
    const char* const root_cstr = self.canonicalRawRoot.UTF8String;
    if (raw_path == nullptr || root_cstr == nullptr)
    {
        return NO;
    }
    std::error_code ec;
    const std::filesystem::path canon = std::filesystem::weakly_canonical(std::filesystem::path(raw_path), ec);
    if (ec)
    {
        return NO;
    }
    const std::string resolved = canon.string();
    const std::string root_str(root_cstr);
    return (resolved == root_str || resolved.starts_with(root_str + "/")) ? YES : NO;
}

- (void)webView:(WKWebView*)webView
    decidePolicyForNavigationAction:(WKNavigationAction*)navigationAction
                    decisionHandler:(void (^)(WKNavigationActionPolicy))decisionHandler
{
    (void)webView;
    NSURL* const url = navigationAction.request.URL;
    if (url == nil)
    {
        self.loadPending = NO;
        decisionHandler(WKNavigationActionPolicyCancel);
        return;
    }
    NSString* const scheme = url.scheme.lowercaseString;
    if (self.isHybrid)
    {
        if ([scheme isEqualToString:@"about"] &&
            [url.absoluteString.lowercaseString isEqualToString:@"about:blank"])
        {
            decisionHandler(WKNavigationActionPolicyAllow);
            return;
        }
        if ([scheme isEqualToString:@"file"] && [self isAllowedLocalFileURL:url])
        {
            decisionHandler(WKNavigationActionPolicyAllow);
            return;
        }
        self.loadPending = NO;
        decisionHandler(WKNavigationActionPolicyCancel);
        return;
    }
    if (([scheme isEqualToString:@"http"] || [scheme isEqualToString:@"https"]) &&
        url.host != nil && url.host.length > 0)
    {
        decisionHandler(WKNavigationActionPolicyAllow);
        return;
    }
    if ([scheme isEqualToString:@"about"])
    {
        decisionHandler(WKNavigationActionPolicyAllow);
        return;
    }
    if ([scheme isEqualToString:@"file"] && [self isAllowedLocalFileURL:url])
    {
        decisionHandler(WKNavigationActionPolicyAllow);
        return;
    }
    self.loadPending = NO;
    decisionHandler(WKNavigationActionPolicyCancel);
}

- (void)webView:(WKWebView*)webView didFinishNavigation:(WKNavigation*)navigation
{
    (void)webView;
    (void)navigation;
    self.loadPending = NO;
    self.loadFinished = YES;
}

- (void)webView:(WKWebView*)webView didFailNavigation:(WKNavigation*)navigation withError:(NSError*)error
{
    (void)webView;
    (void)navigation;
    (void)error;
    self.loadPending = NO;
    self.loadFinished = YES;
}

- (void)webView:(WKWebView*)webView
    didFailProvisionalNavigation:(WKNavigation*)navigation
                       withError:(NSError*)error
{
    (void)webView;
    (void)navigation;
    (void)error;
    self.loadPending = NO;
    self.loadFinished = YES;
}
@end

namespace natui::hosting
{
    namespace
    {
        [[nodiscard]] UITraitCollection* traits_for_context(const ui::ui_context* ctx)
        {
            return [UITraitCollection
                traitCollectionWithUserInterfaceStyle:(ctx != nullptr && ctx->dark_theme) ? UIUserInterfaceStyleDark
                                                                                          : UIUserInterfaceStyleLight];
        }

        [[nodiscard]] UIColor* resolve_system_color(UIColor* color, const ui::ui_context* ctx)
        {
            return [color resolvedColorWithTraitCollection:traits_for_context(ctx)];
        }

        [[nodiscard]] UIColor* resolve_placeholder_color(const ui::ui_context* ctx)
        {
#if !TARGET_OS_MACCATALYST
            if (ctx == nullptr || !ctx->dark_theme)
            {
                // UIColor.placeholderTextColor is rgba(60/255, 60/255, 67/255, 0.30). Over white,
                // WindowServer rounds 196.5 -> (197, 197, 199) while CGContext renderInContext:
                // truncates to (196, 196, 198); alpha=0.296 matches (197, 197, 199) cleanly.
                return [UIColor colorWithRed:(62.0 / 255.0)
                                       green:(62.0 / 255.0)
                                        blue:(68.0 / 255.0)
                                       alpha:0.299];
            }
#endif
            return resolve_system_color([UIColor placeholderTextColor], ctx);
        }
        [[nodiscard]] NSString* to_ns_string_checked(std::string_view s)
        {
            if (s.empty())
            {
                return @"";
            }
            if (!core::is_valid_utf8(s) || core::contains_nul(s))
            {
                return @"";
            }
            NSString* const out = [[NSString alloc] initWithBytes:s.data()
                                                           length:s.size()
                                                         encoding:NSUTF8StringEncoding];
            return out != nil ? out : @"";
        }

        [[nodiscard]] UIColor* to_ui_color(gfx::color c)
        {
            return [UIColor colorWithRed:static_cast<CGFloat>(c.r)
                                   green:static_cast<CGFloat>(c.g)
                                    blue:static_cast<CGFloat>(c.b)
                                   alpha:static_cast<CGFloat>(c.a)];
        }

        [[nodiscard]] NSTextAlignment to_ns_text_alignment(core::text_alignment a) noexcept
        {
            switch (a)
            {
                case core::text_alignment::start:
                    return NSTextAlignmentNatural;
                case core::text_alignment::center:
                    return NSTextAlignmentCenter;
                case core::text_alignment::end:
                    return NSTextAlignmentRight;
                case core::text_alignment::justify:
                    return NSTextAlignmentJustified;
            }
            return NSTextAlignmentNatural;
        }

        [[nodiscard]] NSLineBreakMode to_ns_line_break_mode(core::line_break_mode m) noexcept
        {
            switch (m)
            {
                case core::line_break_mode::no_wrap:
                    return NSLineBreakByClipping;
                case core::line_break_mode::word_wrap:
                    return NSLineBreakByWordWrapping;
                case core::line_break_mode::character_wrap:
                    return NSLineBreakByCharWrapping;
                case core::line_break_mode::head_truncation:
                    return NSLineBreakByTruncatingHead;
                case core::line_break_mode::tail_truncation:
                    return NSLineBreakByTruncatingTail;
                case core::line_break_mode::middle_truncation:
                    return NSLineBreakByTruncatingMiddle;
            }
            return NSLineBreakByWordWrapping;
        }

        [[nodiscard]] bool starts_with_ascii_ci(std::string_view s, std::string_view prefix) noexcept
        {
            if (s.size() < prefix.size())
            {
                return false;
            }
            auto to_lower_ascii = [](unsigned char ch) noexcept -> unsigned char {
                return (ch >= 'A' && ch <= 'Z') ? static_cast<unsigned char>(ch + ('a' - 'A')) : ch;
            };
            for (std::size_t i = 0; i < prefix.size(); ++i)
            {
                if (to_lower_ascii(static_cast<unsigned char>(s[i])) !=
                    to_lower_ascii(static_cast<unsigned char>(prefix[i])))
                {
                    return false;
                }
            }
            return true;
        }

        [[nodiscard]] bool is_html_extension(const std::filesystem::path& p)
        {
            const std::string ext = p.extension().string();
            if (ext.size() != 4 && ext.size() != 5)
            {
                return false;
            }
            return starts_with_ascii_ci(ext, ".htm") &&
                   (ext.size() == 4 || ext[4] == 'l' || ext[4] == 'L');
        }

        void load_local_webview_file(WKWebView* wv,
                                     NatuiWebDelegate* del,
                                     const std::filesystem::path& raw_root,
                                     const std::filesystem::path& target)
        {
            if (wv == nil)
            {
                return;
            }
            NSString* const rawRootStr = to_ns_string_checked(raw_root.string());
            if (del != nil && rawRootStr.length > 0)
            {
                del.canonicalRawRoot = rawRootStr;
            }
            NSURL* const dirUrl = (rawRootStr.length > 0) ? [NSURL fileURLWithPath:rawRootStr isDirectory:YES] : nil;
            if (dirUrl == nil)
            {
                return;
            }
            if (is_html_extension(target))
            {
                std::error_code ec;
                const auto fsz = std::filesystem::file_size(target, ec);
                constexpr std::uintmax_t kMaxHtmlBytes = std::uintmax_t{4} * 1024U * 1024U;
                if (!ec && fsz > 0 && fsz <= kMaxHtmlBytes)
                {
                    std::ifstream ifs(target, std::ios::binary);
                    if (ifs.is_open())
                    {
                        std::string html_bytes(static_cast<std::size_t>(fsz), '\0');
                        if (ifs.read(html_bytes.data(), static_cast<std::streamsize>(fsz)))
                        {
                            NSString* const htmlStr = to_ns_string_checked(html_bytes);
                            if (htmlStr.length > 0)
                            {
                                if (del != nil)
                                {
                                    del.loadPending = YES;
                                    del.loadFinished = NO;
                                }
                                [wv loadHTMLString:htmlStr baseURL:dirUrl];
                                return;
                            }
                        }
                    }
                }
            }
            NSString* const targetStr = to_ns_string_checked(target.string());
            NSURL* const fileUrl = (targetStr.length > 0) ? [NSURL fileURLWithPath:targetStr] : nil;
            if (fileUrl != nil)
            {
                if (del != nil)
                {
                    del.loadPending = YES;
                    del.loadFinished = NO;
                }
                [wv loadFileURL:fileUrl allowingReadAccessToURL:dirUrl];
            }
        }

        [[nodiscard]] UIFont* make_ui_font(double size, core::font_attributes attr, std::string_view family);

#if TARGET_OS_MACCATALYST
        void apply_catalyst_ns_appearance(bool dark_theme) noexcept
        {
            static const bool s_appkit_loaded = []() noexcept {
                return dlopen("/System/Library/Frameworks/AppKit.framework/AppKit", RTLD_LAZY) != nullptr;
            }();
            (void)s_appkit_loaded;
            Class const ns_app_cls = NSClassFromString(@"NSApplication");
            Class const ns_appearance_cls = NSClassFromString(@"NSAppearance");
            if (ns_app_cls == nil || ns_appearance_cls == nil)
            {
                return;
            }
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunknown-warning-option"
#pragma clang diagnostic ignored "-Wcast-function-type"
#pragma clang diagnostic ignored "-Wcast-function-type-mismatch"
            id const ns_app = reinterpret_cast<id (*)(id, SEL)>(objc_msgSend)(
                ns_app_cls, NSSelectorFromString(@"sharedApplication"));
            NSString* const app_name = dark_theme ? @"NSAppearanceNameDarkAqua" : @"NSAppearanceNameAqua";
            id const appearance = reinterpret_cast<id (*)(id, SEL, id)>(objc_msgSend)(
                ns_appearance_cls, NSSelectorFromString(@"appearanceNamed:"), app_name);
            if (ns_app != nil && appearance != nil)
            {
                reinterpret_cast<void (*)(id, SEL, id)>(objc_msgSend)(
                    ns_app, NSSelectorFromString(@"setAppearance:"), appearance);
            }
            SEL const cur_sel = NSSelectorFromString(@"setCurrentDrawingAppearance:");
            if (appearance != nil && [ns_appearance_cls respondsToSelector:cur_sel])
            {
                reinterpret_cast<void (*)(id, SEL, id)>(objc_msgSend)(ns_appearance_cls, cur_sel, appearance);
            }
#pragma clang diagnostic pop
        }

        void apply_catalyst_view_ns_appearance(id view, bool dark_theme) noexcept
        {
            if (view == nil)
            {
                return;
            }
            apply_catalyst_ns_appearance(dark_theme);
            SEL const set_app_sel = NSSelectorFromString(@"setAppearance:");
            Class const ns_appearance_cls = NSClassFromString(@"NSAppearance");
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunknown-warning-option"
#pragma clang diagnostic ignored "-Wcast-function-type"
#pragma clang diagnostic ignored "-Wcast-function-type-mismatch"
            if ([view respondsToSelector:set_app_sel] && ns_appearance_cls != nil)
            {
                NSString* const app_name = dark_theme ? @"NSAppearanceNameDarkAqua" : @"NSAppearanceNameAqua";
                id const appearance = reinterpret_cast<id (*)(id, SEL, id)>(objc_msgSend)(
                    ns_appearance_cls, NSSelectorFromString(@"appearanceNamed:"), app_name);
                if (appearance != nil)
                {
                    reinterpret_cast<void (*)(id, SEL, id)>(objc_msgSend)(view, set_app_sel, appearance);
                }
            }
            SEL const eff_sel = NSSelectorFromString(@"viewDidChangeEffectiveAppearance");
            if ([view respondsToSelector:eff_sel])
            {
                reinterpret_cast<void (*)(id, SEL)>(objc_msgSend)(view, eff_sel);
            }
#pragma clang diagnostic pop
        }
#endif

        struct frozen_activity_indicators final
        {
            struct saved_layer final
            {
                CALayer* layer = nil;
                CFTimeInterval begin_time = 0.0;
                float speed = 1.0F;
                CFTimeInterval time_offset = 0.0;
            };
            struct saved_animation final
            {
                CALayer* layer = nil;
                NSString* key = nil;
                CAAnimation* anim = nil;
            };
            std::vector<saved_layer> layers;
            std::vector<saved_animation> animations;
        };

        frozen_activity_indicators freeze_activity_indicators(UIView* root)
        {
            frozen_activity_indicators saved;
            if (root == nil)
            {
                return saved;
            }
            std::vector<UIActivityIndicatorView*> indicators;
            std::vector<UIView*> stack;
            stack.push_back(root);
            while (!stack.empty())
            {
                UIView* const v = stack.back();
                stack.pop_back();
                if ([v isKindOfClass:[UIActivityIndicatorView class]])
                {
                    UIActivityIndicatorView* const ai = static_cast<UIActivityIndicatorView*>(v);
                    if (ai.isAnimating)
                    {
                        indicators.push_back(ai);
                    }
                }
                for (UIView* sub in v.subviews)
                {
                    stack.push_back(sub);
                }
            }
            if (indicators.empty())
            {
                return saved;
            }

            [CATransaction begin];
            [CATransaction setDisableActions:YES];
            for (UIActivityIndicatorView* const& ai : indicators)
            {
                CALayer* const ai_layer = ai.layer;
                std::vector<CALayer*> layer_stack;
                std::vector<CALayer*> layers;
                layer_stack.push_back(ai_layer);
                while (!layer_stack.empty())
                {
                    CALayer* const cur = layer_stack.back();
                    layer_stack.pop_back();
                    layers.push_back(cur);
                    NSArray<CALayer*>* const subs = cur.sublayers;
                    if (subs != nil)
                    {
                        for (CALayer* sub in subs)
                        {
                            layer_stack.push_back(sub);
                        }
                    }
                }

                std::vector<frozen_activity_indicators::saved_animation> ind_anims;
                CFTimeInterval min_begin = std::numeric_limits<CFTimeInterval>::infinity();
                CFTimeInterval max_dur = 0.0;
                for (CALayer* const& l : layers)
                {
                    NSArray<NSString*>* const keys = [l animationKeys];
                    if (keys == nil)
                    {
                        continue;
                    }
                    for (NSString* key in keys)
                    {
                        CAAnimation* const anim = [l animationForKey:key];
                        if (anim == nil)
                        {
                            continue;
                        }
                        ind_anims.push_back({l, key, anim});
                        if (anim.beginTime > 0.0 && anim.beginTime < min_begin)
                        {
                            min_begin = anim.beginTime;
                        }
                        if (anim.duration > max_dur)
                        {
                            max_dur = anim.duration;
                        }
                    }
                }
                if (!std::isfinite(min_begin))
                {
                    min_begin = 0.0;
                }
                if (max_dur <= 0.0)
                {
                    max_dur = 1.0;
                }

                saved.layers.push_back({ai_layer, ai_layer.beginTime, ai_layer.speed, ai_layer.timeOffset});
                ai_layer.beginTime = 0.0;
                ai_layer.speed = 0.0F;
                ai_layer.timeOffset = 1.0 + max_dur * 2.0;

                for (const auto& entry : ind_anims)
                {
                    saved.animations.push_back(entry);
                    id const raw_copy = [entry.anim copy];
                    if ([raw_copy isKindOfClass:[CAAnimation class]])
                    {
                        CAAnimation* const copy = static_cast<CAAnimation*>(raw_copy);
                        copy.beginTime = (entry.anim.beginTime > 0.0 ? (entry.anim.beginTime - min_begin) : 0.0) + 1.0;
                        [entry.layer addAnimation:copy forKey:entry.key];
                    }
                }
            }
            [CATransaction commit];
            [CATransaction flush];
            return saved;
        }

        void restore_activity_indicators(frozen_activity_indicators& saved)
        {
            if (saved.layers.empty() && saved.animations.empty())
            {
                return;
            }
            [CATransaction begin];
            [CATransaction setDisableActions:YES];
            for (const auto& entry : saved.animations)
            {
                [entry.layer addAnimation:entry.anim forKey:entry.key];
            }
            for (const auto& entry : saved.layers)
            {
                entry.layer.beginTime = entry.begin_time;
                entry.layer.speed = entry.speed;
                entry.layer.timeOffset = entry.time_offset;
            }
            [CATransaction commit];
            [CATransaction flush];
            saved.animations.clear();
            saved.layers.clear();
        }

        void register_bundled_fonts_once(const ui::ui_context* ctx)
        {
            if (ctx == nullptr || ctx->asset_root.empty())
            {
                return;
            }
            static std::mutex s_font_mu;
            static std::unordered_set<std::string> s_registered_dirs;
            const std::string fonts_dir = ctx->asset_root + "/Fonts";
            {
                const std::scoped_lock lk(s_font_mu);
                if (!s_registered_dirs.insert(fonts_dir).second)
                {
                    return;
                }
            }
            std::error_code ec;
            if (!std::filesystem::exists(fonts_dir, ec))
            {
                return;
            }
            for (const auto& entry : std::filesystem::directory_iterator(fonts_dir, ec))
            {
                if (!entry.is_regular_file(ec))
                {
                    continue;
                }
                const auto ext = entry.path().extension().string();
                if (ext == ".ttf" || ext == ".otf" || ext == ".TTF" || ext == ".OTF")
                {
                    NSString* const path_ns = to_ns_string_checked(entry.path().string());
                    NSURL* const url = [NSURL fileURLWithPath:path_ns];
                    if (url != nil)
                    {
                        (void)CTFontManagerRegisterFontsForURL((__bridge CFURLRef)url, kCTFontManagerScopeProcess,
                                                               nullptr);
                    }
                }
            }
        }

        [[nodiscard]] UIViewContentMode to_ui_content_mode(core::image_aspect a) noexcept
        {
            switch (a)
            {
                case core::image_aspect::aspect_fit:
                    return UIViewContentModeScaleAspectFit;
                case core::image_aspect::aspect_fill:
                    return UIViewContentModeScaleAspectFill;
                case core::image_aspect::fill:
                    return UIViewContentModeScaleToFill;
                case core::image_aspect::center:
                    return UIViewContentModeCenter;
            }
            return UIViewContentModeScaleAspectFit;
        }

        struct slider_capsule_segment
        {
            double x0{0.0};
            double y0{0.0};
            double dx{0.0};
            double dy{0.0};
            double l2{0.0};
            double aa{1.0};
        };

        [[nodiscard]] const std::vector<std::uint8_t>& slider_pill_thumb_alpha_lut(int pill_w, int pill_h)
        {
            static const std::vector<std::uint8_t> lut = [pill_w, pill_h]() {
                const auto w = static_cast<double>(pill_w);
                const auto h = static_cast<double>(pill_h);
                const double r = h * 0.5;
                constexpr double k_p0 = 1.48602;
                const double p0 = std::min(k_p0, w / (2.0 * r));
                constexpr double k_pi = std::numbers::pi_v<double>;
                constexpr double k_half_pi = k_pi * 0.5;
                const double scale_p0 = p0 / k_p0;
                constexpr double k_c1x = 0.96437;
                constexpr double k_c1y = 0.014219;
                const double c1x = k_c1x * scale_p0;
                const double c1y = k_c1y * scale_p0;
                constexpr double k_a = 42.9375 * (k_pi / 180.0);
                const double sin_a = std::sin(k_a);
                const double cos_a = std::cos(k_a);
                const double p3x = 1.0 - sin_a;
                const double p3y = 1.0 - cos_a;
                constexpr double k_c2x = 0.62392;
                constexpr double k_c2y = -0.017043;

                constexpr int k_steps = 128;
                std::vector<std::pair<double, double>> pts;
                pts.reserve(static_cast<std::size_t>((k_steps * 2) + 4));
                pts.emplace_back(w * 0.5, 0.0);
                for (int i = 0; i <= k_steps; ++i)
                {
                    const double t = static_cast<double>(i) / static_cast<double>(k_steps);
                    const double om = 1.0 - t;
                    const double b0 = om * om * om;
                    const double b1 = 3.0 * om * om * t;
                    const double b2 = 3.0 * om * t * t;
                    const double b3 = t * t * t;
                    const double x = ((b0 * p0) + (b1 * c1x) + (b2 * k_c2x) + (b3 * p3x)) * r;
                    const double y = ((b1 * c1y) + (b2 * k_c2y) + (b3 * p3y)) * r;
                    pts.emplace_back(x, y);
                }
                for (int i = 1; i <= k_steps; ++i)
                {
                    const double t = static_cast<double>(i) / static_cast<double>(k_steps);
                    const double ang = (k_half_pi + k_a) + ((k_half_pi - k_a) * t);
                    pts.emplace_back(r + (r * std::cos(ang)), r - (r * std::sin(ang)));
                }

                std::vector<slider_capsule_segment> segs;
                segs.reserve(pts.size());
                for (std::size_t i = 0U; i + 1U < pts.size(); ++i)
                {
                    const double x0 = pts[i].first;
                    const double y0 = pts[i].second;
                    const double dx = pts[i + 1U].first - x0;
                    const double dy = pts[i + 1U].second - y0;
                    const double l2 = (dx * dx) + (dy * dy);
                    if (l2 > 1e-6)
                    {
                        const double aa = (std::abs(dx) + std::abs(dy)) / std::sqrt(l2);
                        segs.push_back(slider_capsule_segment{x0, y0, dx, dy, l2, aa});
                    }
                }

                std::vector<std::uint8_t> out(static_cast<std::size_t>(pill_w) * static_cast<std::size_t>(pill_h),
                                              0U);
                for (int y = 0; y < pill_h; ++y)
                {
                    const double raw_py = static_cast<double>(y) + 0.5;
                    const double py = std::min(raw_py, h - raw_py);
                    for (int x = 0; x < pill_w; ++x)
                    {
                        const double raw_px = static_cast<double>(x) + 0.5;
                        const double px = std::min(raw_px, w - raw_px);
                        double best_d2 = 1e30;
                        double best_cr = 0.0;
                        double best_aa = 1.0;
                        for (const slider_capsule_segment& seg : segs)
                        {
                            const double t =
                                std::clamp((((px - seg.x0) * seg.dx) + ((py - seg.y0) * seg.dy)) / seg.l2, 0.0, 1.0);
                            const double ex = px - (seg.x0 + (t * seg.dx));
                            const double ey = py - (seg.y0 + (t * seg.dy));
                            const double d2 = (ex * ex) + (ey * ey);
                            if (d2 < best_d2)
                            {
                                best_d2 = d2;
                                best_cr = (seg.dx * (py - seg.y0)) - (seg.dy * (px - seg.x0));
                                best_aa = seg.aa;
                            }
                        }
                        const double sdf = (best_cr < 0.0) ? std::sqrt(best_d2) : -std::sqrt(best_d2);
                        const double cov = std::clamp((sdf / best_aa) + 0.5, 0.0, 1.0);
                        out[(static_cast<std::size_t>(y) * static_cast<std::size_t>(pill_w)) +
                            static_cast<std::size_t>(x)] =
                            static_cast<std::uint8_t>(std::clamp(std::lround(cov * 255.0), 0L, 255L));
                    }
                }
                return out;
            }();
            return lut;
        }

        [[nodiscard]] UIImage* make_slider_pill_thumb(UIColor* fill_color, bool is_dark, bool is_enabled)
        {
            (void)is_enabled;
            (void)is_dark;
            const CGFloat scale = natui_uikit_detail::native_display_scale();
            const int sc = static_cast<int>(std::lround(static_cast<double>(scale)));
            const int canvas_w = 37 * sc;
            const int canvas_h = 28 * sc;
            const int pill_w = 37 * sc;
            const int pill_h = 24 * sc;
            const int y_off = 2 * sc;

            UIColor* const base_fill = fill_color != nil ? fill_color : [UIColor whiteColor];
            CGFloat cr = 1.0;
            CGFloat cg = 1.0;
            CGFloat cb = 1.0;
            CGFloat ca = 1.0;
            if (![base_fill getRed:&cr green:&cg blue:&cb alpha:&ca])
            {
                CGFloat cw = 1.0;
                if ([base_fill getWhite:&cw alpha:&ca])
                {
                    cr = cw;
                    cg = cw;
                    cb = cw;
                }
            }
            const double r_d = std::clamp(static_cast<double>(cr), 0.0, 1.0);
            const double g_d = std::clamp(static_cast<double>(cg), 0.0, 1.0);
            const double b_d = std::clamp(static_cast<double>(cb), 0.0, 1.0);
            const double a_d = std::clamp(static_cast<double>(ca), 0.0, 1.0);

            const auto& lut = slider_pill_thumb_alpha_lut(pill_w, pill_h);
            const std::size_t stride = static_cast<std::size_t>(canvas_w) * 4U;
            std::vector<std::uint8_t> rgba(stride * static_cast<std::size_t>(canvas_h), 0U);
            for (int y = 0; y < pill_h; ++y)
            {
                std::uint8_t* const dst_row = rgba.data() + (static_cast<std::size_t>(y + y_off) * stride);
                const std::size_t src_row = static_cast<std::size_t>(y) * static_cast<std::size_t>(pill_w);
                for (int x = 0; x < pill_w; ++x)
                {
                    const double cov = static_cast<double>(lut[src_row + static_cast<std::size_t>(x)]) / 255.0;
                    const double eff_a = cov * a_d;
                    const std::size_t o = static_cast<std::size_t>(x) * 4U;
                    dst_row[o + 0U] = static_cast<std::uint8_t>(std::clamp(std::lround(r_d * eff_a * 255.0), 0L, 255L));
                    dst_row[o + 1U] = static_cast<std::uint8_t>(std::clamp(std::lround(g_d * eff_a * 255.0), 0L, 255L));
                    dst_row[o + 2U] = static_cast<std::uint8_t>(std::clamp(std::lround(b_d * eff_a * 255.0), 0L, 255L));
                    dst_row[o + 3U] = static_cast<std::uint8_t>(std::clamp(std::lround(eff_a * 255.0), 0L, 255L));
                }
            }

            CGColorSpaceRef const cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
            if (cs == nullptr)
            {
                return nil;
            }
            constexpr CGBitmapInfo k_bmp_info =
                static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedLast) | kCGBitmapByteOrder32Big;
            CGContextRef const ctx = CGBitmapContextCreate(rgba.data(), static_cast<std::size_t>(canvas_w),
                                                           static_cast<std::size_t>(canvas_h), 8U, stride, cs,
                                                           k_bmp_info);
            CGImageRef const cg_img = (ctx != nullptr) ? CGBitmapContextCreateImage(ctx) : nullptr;
            if (ctx != nullptr)
            {
                CGContextRelease(ctx);
            }
            CGColorSpaceRelease(cs);
            if (cg_img == nullptr)
            {
                return nil;
            }
            UIImage* const out = [UIImage imageWithCGImage:cg_img scale:scale orientation:UIImageOrientationUp];
            CGImageRelease(cg_img);
            return out;
        }

        constexpr double k_cont_corner_p0 = 1.48602;

        [[nodiscard]] std::vector<slider_capsule_segment> build_continuous_capsule_segments(double w, double h)
        {
            std::vector<slider_capsule_segment> segs;
            if (h <= 0.0 || w < h + 1e-4)
            {
                return segs;
            }
            const double r = h * 0.5;
            constexpr double k_pi = std::numbers::pi_v<double>;
            constexpr double k_half_pi = k_pi * 0.5;
            constexpr double k_c1x = 0.96437;
            constexpr double k_c1y = 0.014219;
            constexpr double k_a = 42.9375 * (k_pi / 180.0);
            constexpr double k_c2x = 0.62392;
            constexpr double k_c2y = -0.017043;

            const double p0 = std::clamp(w / (2.0 * r), 1.0, k_cont_corner_p0);
            const double t_b = std::clamp((p0 - 1.0) / (k_cont_corner_p0 - 1.0), 0.0, 1.0);
            const double b = t_b * t_b * (3.0 - (2.0 * t_b));
            const double a = k_a * b;
            const double c1x = 1.0 + ((k_c1x - 1.0) * b);
            const double c1y = k_c1y * b;
            const double c2x = 1.0 + ((k_c2x - 1.0) * b);
            const double c2y = k_c2y * b;
            const double p3x = 1.0 - std::sin(a);
            const double p3y = 1.0 - std::cos(a);

            constexpr int k_steps = 64;
            std::vector<std::pair<double, double>> pts;
            pts.reserve(static_cast<std::size_t>((k_steps * 2) + 4));
            pts.emplace_back(w * 0.5, 0.0);
            for (int i = 0; i <= k_steps; ++i)
            {
                const double t = static_cast<double>(i) / static_cast<double>(k_steps);
                const double om = 1.0 - t;
                const double b0 = om * om * om;
                const double b1 = 3.0 * om * om * t;
                const double b2 = 3.0 * om * t * t;
                const double b3 = t * t * t;
                const double px = ((b0 * p0) + (b1 * c1x) + (b2 * c2x) + (b3 * p3x)) * r;
                const double py = ((b1 * c1y) + (b2 * c2y) + (b3 * p3y)) * r;
                pts.emplace_back(px, py);
            }
            for (int i = 1; i <= k_steps; ++i)
            {
                const double t = static_cast<double>(i) / static_cast<double>(k_steps);
                const double ang = (k_half_pi + a) + ((k_half_pi - a) * t);
                pts.emplace_back(r + (r * std::cos(ang)), r - (r * std::sin(ang)));
            }

            segs.reserve(pts.size());
            for (std::size_t i = 0U; i + 1U < pts.size(); ++i)
            {
                const double sx0 = pts[i].first;
                const double sy0 = pts[i].second;
                const double dx = pts[i + 1U].first - sx0;
                const double dy = pts[i + 1U].second - sy0;
                const double l2 = (dx * dx) + (dy * dy);
                if (l2 > 1e-9)
                {
                    const double aa = (std::abs(dx) + std::abs(dy)) / std::sqrt(l2);
                    segs.push_back(slider_capsule_segment{sx0, sy0, dx, dy, l2, aa});
                }
            }
            return segs;
        }

        [[nodiscard]] double eval_capsule_fwidth_cov(double rx, double ry, double w, double h,
                                                     const std::vector<slider_capsule_segment>& segs)
        {
            if (w <= 0.0 || h <= 0.0 || rx < -1.5 || rx > w + 1.5 || ry < -1.5 || ry > h + 1.5)
            {
                return 0.0;
            }
            if (!segs.empty())
            {
                const double r = h * 0.5;
                const double p0 = std::min(k_cont_corner_p0, w / (2.0 * r));
                const double flat_x = (p0 * r) + 1.5;
                const double qx = std::min(rx, w - rx);
                const double qy = std::min(ry, h - ry);
                if (r > 2.0 && qx > flat_x && qy > 1.5)
                {
                    return 1.0;
                }
                double best_d2 = 1e30;
                double best_cr = 0.0;
                double best_aa = 1.0;
                for (const slider_capsule_segment& seg : segs)
                {
                    const double t =
                        std::clamp((((qx - seg.x0) * seg.dx) + ((qy - seg.y0) * seg.dy)) / seg.l2, 0.0, 1.0);
                    const double ex = qx - (seg.x0 + (t * seg.dx));
                    const double ey = qy - (seg.y0 + (t * seg.dy));
                    const double d2 = (ex * ex) + (ey * ey);
                    if (d2 < best_d2)
                    {
                        best_d2 = d2;
                        best_cr = (seg.dx * (qy - seg.y0)) - (seg.dy * (qx - seg.x0));
                        best_aa = seg.aa;
                    }
                }
                const double sdf = (best_cr < 0.0) ? std::sqrt(best_d2) : -std::sqrt(best_d2);
                return std::clamp((sdf / best_aa) + 0.5, 0.0, 1.0);
            }
            const double rr = std::min(w, h) * 0.5;
            const double bx = (w * 0.5) - rr;
            const double by = (h * 0.5) - rr;
            const double dx = std::abs(rx - (w * 0.5)) - bx;
            const double dy = std::abs(ry - (h * 0.5)) - by;
            double sdf = 0.0;
            double aa = 1.0;
            if (dx > 0.0 && dy > 0.0)
            {
                const double d = std::hypot(dx, dy);
                sdf = rr - d;
                aa = (d > 1e-6) ? ((dx + dy) / d) : 1.0;
            }
            else
            {
                sdf = rr - std::max(dx, dy);
            }
            return std::clamp((sdf / aa) + 0.5, 0.0, 1.0);
        }

        struct continuous_corner_axis_params
        {
            double p0{1.0};
            double a{0.0};
            double c1x{1.0};
            double c1y{0.0};
            double c2x{1.0};
            double c2y{0.0};
            double p3x{1.0};
            double p3y{0.0};
        };

        [[nodiscard]] std::vector<slider_capsule_segment> build_continuous_rect_segments(double w, double h, double r)
        {
            std::vector<slider_capsule_segment> segs;
            const double r_eff = std::min(r, std::min(w, h) * 0.5);
            if (w <= 0.0 || h <= 0.0 || r_eff <= 0.01)
            {
                return segs;
            }
            constexpr double k_pi = std::numbers::pi_v<double>;
            constexpr double k_half_pi = k_pi * 0.5;
            constexpr double k_c1x = 0.96437;
            constexpr double k_c1y = 0.014219;
            constexpr double k_a = 42.9375 * (k_pi / 180.0);
            constexpr double k_c2x = 0.62392;
            constexpr double k_c2y = -0.017043;

            const auto axis_params = [](double p0_in) -> continuous_corner_axis_params {
                const double p0 = std::clamp(p0_in, 1.0, k_cont_corner_p0);
                const double t_b = std::clamp((p0 - 1.0) / (k_cont_corner_p0 - 1.0), 0.0, 1.0);
                const double b = t_b * t_b * (3.0 - (2.0 * t_b));
                const double a = k_a * b;
                return continuous_corner_axis_params{
                    p0,
                    a,
                    1.0 + ((k_c1x - 1.0) * b),
                    k_c1y * b,
                    1.0 + ((k_c2x - 1.0) * b),
                    k_c2y * b,
                    1.0 - std::sin(a),
                    1.0 - std::cos(a),
                };
            };

            const continuous_corner_axis_params ax_p = axis_params(w / (2.0 * r_eff));
            const continuous_corner_axis_params ay_p = axis_params(h / (2.0 * r_eff));

            constexpr int k_steps = 48;
            std::vector<std::pair<double, double>> pts;
            pts.reserve(static_cast<std::size_t>((k_steps * 3) + 4));
            pts.emplace_back(w * 0.5, 0.0);
            if (ax_p.a > 1e-6)
            {
                for (int i = 0; i <= k_steps; ++i)
                {
                    const double t = static_cast<double>(i) / static_cast<double>(k_steps);
                    const double om = 1.0 - t;
                    const double b0 = om * om * om;
                    const double b1 = 3.0 * om * om * t;
                    const double b2 = 3.0 * om * t * t;
                    const double b3 = t * t * t;
                    const double px = ((b0 * ax_p.p0) + (b1 * ax_p.c1x) + (b2 * ax_p.c2x) + (b3 * ax_p.p3x)) * r_eff;
                    const double py = ((b1 * ax_p.c1y) + (b2 * ax_p.c2y) + (b3 * ax_p.p3y)) * r_eff;
                    pts.emplace_back(px, py);
                }
            }
            else
            {
                pts.emplace_back(r_eff, 0.0);
            }
            const double ang0 = k_half_pi + ax_p.a;
            const double ang1 = k_pi - ay_p.a;
            for (int i = 1; i <= k_steps; ++i)
            {
                const double t = static_cast<double>(i) / static_cast<double>(k_steps);
                const double ang = ang0 + ((ang1 - ang0) * t);
                pts.emplace_back(r_eff + (r_eff * std::cos(ang)), r_eff - (r_eff * std::sin(ang)));
            }
            if (ay_p.a > 1e-6)
            {
                for (int i = 1; i <= k_steps; ++i)
                {
                    const double t = 1.0 - (static_cast<double>(i) / static_cast<double>(k_steps));
                    const double om = 1.0 - t;
                    const double b0 = om * om * om;
                    const double b1 = 3.0 * om * om * t;
                    const double b2 = 3.0 * om * t * t;
                    const double b3 = t * t * t;
                    const double u = ((b0 * ay_p.p0) + (b1 * ay_p.c1x) + (b2 * ay_p.c2x) + (b3 * ay_p.p3x)) * r_eff;
                    const double v = ((b1 * ay_p.c1y) + (b2 * ay_p.c2y) + (b3 * ay_p.p3y)) * r_eff;
                    pts.emplace_back(v, u);
                }
            }
            pts.emplace_back(0.0, h * 0.5);

            segs.reserve(pts.size());
            for (std::size_t i = 0U; i + 1U < pts.size(); ++i)
            {
                const double sx0 = pts[i].first;
                const double sy0 = pts[i].second;
                const double dx = pts[i + 1U].first - sx0;
                const double dy = pts[i + 1U].second - sy0;
                const double l2 = (dx * dx) + (dy * dy);
                if (l2 > 1e-9)
                {
                    const double aa = (std::abs(dx) + std::abs(dy)) / std::sqrt(l2);
                    segs.push_back(slider_capsule_segment{sx0, sy0, dx, dy, l2, aa});
                }
            }
            return segs;
        }

        [[nodiscard]] double eval_continuous_rect_cov(double qx, double qy, double r_eff, double p0x, double p0y,
                                                      const std::vector<slider_capsule_segment>& segs)
        {
            if (qx < -1.5 || qy < -1.5)
            {
                return 0.0;
            }
            const double corner_x = (p0x * r_eff) + 2.0;
            const double corner_y = (p0y * r_eff) + 2.0;
            if (qx > corner_x)
            {
                return std::clamp(qy + 0.5, 0.0, 1.0);
            }
            if (qy > corner_y)
            {
                return std::clamp(qx + 0.5, 0.0, 1.0);
            }
            const double inner_cut = (0.35 * r_eff) + 2.0;
            if (qx > inner_cut && qy > inner_cut)
            {
                return 1.0;
            }
            double best_d2 = 1e30;
            double best_cr = 0.0;
            double best_aa = 1.0;
            for (const slider_capsule_segment& seg : segs)
            {
                const double t =
                    std::clamp((((qx - seg.x0) * seg.dx) + ((qy - seg.y0) * seg.dy)) / seg.l2, 0.0, 1.0);
                const double ex = qx - (seg.x0 + (t * seg.dx));
                const double ey = qy - (seg.y0 + (t * seg.dy));
                const double d2 = (ex * ex) + (ey * ey);
                if (d2 < best_d2)
                {
                    best_d2 = d2;
                    best_cr = (seg.dx * (qy - seg.y0)) - (seg.dy * (qx - seg.x0));
                    best_aa = seg.aa;
                }
            }
            const double sdf = (best_cr < 0.0) ? std::sqrt(best_d2) : -std::sqrt(best_d2);
            return std::clamp((sdf / best_aa) + 0.5, 0.0, 1.0);
        }

        void draw_continuous_capsule_fwidth(CGContextRef cg, CGRect rect, UIColor* color, CGFloat render_scale)
        {
            if (cg == nullptr || color == nil)
            {
                return;
            }
            const double sc = std::max(1.0, static_cast<double>(render_scale));
            const double x0 = static_cast<double>(rect.origin.x) * sc;
            const double y0 = static_cast<double>(rect.origin.y) * sc;
            const double w = static_cast<double>(rect.size.width) * sc;
            const double h = static_cast<double>(rect.size.height) * sc;
            if (w <= 0.0 || h <= 0.0)
            {
                return;
            }
            if (w > 2048.0 || h > 2048.0)
            {
                CGPathRef const fallback = natui_uikit_detail::create_continuous_capsule_path(rect);
                CGContextSaveGState(cg);
                CGContextSetFillColorWithColor(cg, color.CGColor);
                CGContextAddPath(cg, fallback);
                CGContextFillPath(cg);
                CGContextRestoreGState(cg);
                CGPathRelease(fallback);
                return;
            }

            CGFloat cr = 1.0;
            CGFloat cgr = 1.0;
            CGFloat cb = 1.0;
            CGFloat ca = 1.0;
            if (![color getRed:&cr green:&cgr blue:&cb alpha:&ca])
            {
                CGFloat cw = 1.0;
                if ([color getWhite:&cw alpha:&ca])
                {
                    cr = cw;
                    cgr = cw;
                    cb = cw;
                }
            }
            const double r_d = std::clamp(static_cast<double>(cr), 0.0, 1.0);
            const double g_d = std::clamp(static_cast<double>(cgr), 0.0, 1.0);
            const double b_d = std::clamp(static_cast<double>(cb), 0.0, 1.0);
            const double a_d = std::clamp(static_cast<double>(ca), 0.0, 1.0);
            if (a_d <= 0.0)
            {
                return;
            }

            const std::vector<slider_capsule_segment> segs = build_continuous_capsule_segments(w, h);

            const int ix0 = static_cast<int>(std::floor(x0)) - 1;
            const int iy0 = static_cast<int>(std::floor(y0)) - 1;
            const int ix1 = static_cast<int>(std::ceil(x0 + w)) + 1;
            const int iy1 = static_cast<int>(std::ceil(y0 + h)) + 1;
            const int buf_w = ix1 - ix0;
            const int buf_h = iy1 - iy0;
            if (buf_w <= 0 || buf_h <= 0)
            {
                return;
            }

            const std::size_t stride = static_cast<std::size_t>(buf_w) * 4U;
            std::vector<std::uint8_t> rgba(stride * static_cast<std::size_t>(buf_h), 0U);

            for (int by = 0; by < buf_h; ++by)
            {
                const double ry = (static_cast<double>(iy0 + by) + 0.5) - y0;
                if (ry < -1.5 || ry > h + 1.5)
                {
                    continue;
                }
                std::uint8_t* const dst_row = rgba.data() + (static_cast<std::size_t>(by) * stride);
                for (int bx = 0; bx < buf_w; ++bx)
                {
                    const double rx = (static_cast<double>(ix0 + bx) + 0.5) - x0;
                    if (rx < -1.5 || rx > w + 1.5)
                    {
                        continue;
                    }
                    const double cov = eval_capsule_fwidth_cov(rx, ry, w, h, segs);
                    if (cov > 0.0)
                    {
                        const double eff_a = cov * a_d;
                        const std::size_t o = static_cast<std::size_t>(bx) * 4U;
                        dst_row[o + 0U] =
                            static_cast<std::uint8_t>(std::clamp(std::lround(r_d * eff_a * 255.0), 0L, 255L));
                        dst_row[o + 1U] =
                            static_cast<std::uint8_t>(std::clamp(std::lround(g_d * eff_a * 255.0), 0L, 255L));
                        dst_row[o + 2U] =
                            static_cast<std::uint8_t>(std::clamp(std::lround(b_d * eff_a * 255.0), 0L, 255L));
                        dst_row[o + 3U] = static_cast<std::uint8_t>(std::clamp(std::lround(eff_a * 255.0), 0L, 255L));
                    }
                }
            }

            CGColorSpaceRef const cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
            if (cs == nullptr)
            {
                return;
            }
            constexpr CGBitmapInfo k_bmp_info =
                static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedLast) | kCGBitmapByteOrder32Big;
            CGContextRef const ctx = CGBitmapContextCreate(rgba.data(), static_cast<std::size_t>(buf_w),
                                                           static_cast<std::size_t>(buf_h), 8U, stride, cs,
                                                           k_bmp_info);
            CGImageRef const cg_img = (ctx != nullptr) ? CGBitmapContextCreateImage(ctx) : nullptr;
            if (ctx != nullptr)
            {
                CGContextRelease(ctx);
            }
            CGColorSpaceRelease(cs);
            if (cg_img == nullptr)
            {
                return;
            }

            const CGFloat draw_x = static_cast<CGFloat>(static_cast<double>(ix0) / sc);
            const CGFloat draw_y = static_cast<CGFloat>(static_cast<double>(iy0) / sc);
            const CGFloat draw_w = static_cast<CGFloat>(static_cast<double>(buf_w) / sc);
            const CGFloat draw_h = static_cast<CGFloat>(static_cast<double>(buf_h) / sc);
            CGContextSaveGState(cg);
            CGContextSetInterpolationQuality(cg, kCGInterpolationNone);
            CGContextTranslateCTM(cg, draw_x, draw_y + draw_h);
            CGContextScaleCTM(cg, 1.0, -1.0);
            CGContextDrawImage(cg, CGRectMake(0.0, 0.0, draw_w, draw_h), cg_img);
            CGContextRestoreGState(cg);
            CGImageRelease(cg_img);
        }

#if !TARGET_OS_MACCATALYST
        void configure_stepper_images(UIStepper* st, bool is_dark)
        {
            if (st == nil)
            {
                return;
            }
            UIGraphicsImageRendererFormat* const fmt = [UIGraphicsImageRendererFormat defaultFormat];
            fmt.opaque = NO;

            auto make_bg = [&](CGFloat alpha) -> UIImage* {
                UIColor* const fill =
                    is_dark ? [UIColor colorWithWhite:1.0 alpha:(0.07 * alpha)]
                            : [UIColor colorWithWhite:0.0 alpha:(0.067 * alpha)];
                UIGraphicsImageRenderer* const r =
                    [[UIGraphicsImageRenderer alloc] initWithSize:CGSizeMake(48.0, 32.0) format:fmt];
                UIImage* const raw = [r imageWithActions:^(UIGraphicsImageRendererContext* rctx) {
                    (void)rctx;
                    [fill setFill];
                    [[UIBezierPath bezierPathWithRoundedRect:CGRectMake(0.5, 0.0, 47.0, 32.0) cornerRadius:16.0] fill];
                }];
                return [raw resizableImageWithCapInsets:UIEdgeInsetsMake(0.0, 16.0, 0.0, 16.0)
                                           resizingMode:UIImageResizingModeStretch];
            };
            UIImage* const bg_norm = make_bg(1.0);
            UIImage* const bg_dis = make_bg(0.60);
            [st setBackgroundImage:bg_norm forState:UIControlStateNormal];
            [st setBackgroundImage:bg_norm forState:UIControlStateHighlighted];
            [st setBackgroundImage:bg_dis forState:UIControlStateDisabled];

            UIColor* const div_col =
                is_dark ? [UIColor colorWithRed:(84.0 / 255.0) green:(84.0 / 255.0) blue:(88.0 / 255.0) alpha:1.0]
                        : [UIColor colorWithRed:(198.0 / 255.0) green:(198.0 / 255.0) blue:(200.0 / 255.0) alpha:1.0];
            UIGraphicsImageRenderer* const div_r =
                [[UIGraphicsImageRenderer alloc] initWithSize:CGSizeMake(1.0, 32.0) format:fmt];
            UIImage* const div_img = [div_r imageWithActions:^(UIGraphicsImageRendererContext* rctx) {
                CGContextRef const cg = rctx.CGContext;
                CGContextSetFillColorWithColor(cg, div_col.CGColor);
                CGContextFillRect(cg, CGRectMake(0.0, 7.0, 1.0, 18.0));
            }];
            for (const UIControlState ls : {UIControlStateNormal, UIControlStateDisabled})
            {
                for (const UIControlState rs : {UIControlStateNormal, UIControlStateDisabled})
                {
                    [st setDividerImage:div_img forLeftSegmentState:ls rightSegmentState:rs];
                }
            }

            auto make_sym = [&](bool is_plus, bool is_enabled) -> UIImage* {
                UIColor* const stroke =
                    is_enabled ? (is_dark ? [UIColor whiteColor] : [UIColor blackColor])
                               : [UIColor colorWithWhite:(is_dark ? 0.45 : 0.65) alpha:1.0];
                UIGraphicsImageRenderer* const r =
                    [[UIGraphicsImageRenderer alloc] initWithSize:CGSizeMake(14.0, 14.0) format:fmt];
                UIImage* const img = [r imageWithActions:^(UIGraphicsImageRendererContext* rctx) {
                    CGContextRef const cg = rctx.CGContext;
                    CGContextSetStrokeColorWithColor(cg, stroke.CGColor);
                    CGContextSetLineWidth(cg, 1.8);
                    CGContextSetLineCap(cg, kCGLineCapRound);
                    CGContextMoveToPoint(cg, 1.15, 7.15);
                    CGContextAddLineToPoint(cg, 12.15, 7.15);
                    if (is_plus)
                    {
                        CGContextMoveToPoint(cg, 6.65, 1.65);
                        CGContextAddLineToPoint(cg, 6.65, 12.65);
                    }
                    CGContextStrokePath(cg);
                }];
                return [img imageWithRenderingMode:UIImageRenderingModeAlwaysOriginal];
            };
            [st setDecrementImage:make_sym(false, true) forState:UIControlStateNormal];
            [st setDecrementImage:make_sym(false, false) forState:UIControlStateDisabled];
            [st setIncrementImage:make_sym(true, true) forState:UIControlStateNormal];
            [st setIncrementImage:make_sym(true, false) forState:UIControlStateDisabled];
        }
#endif

        [[nodiscard]] std::uint64_t fnv1a_64(std::string_view s) noexcept
        {
            std::uint64_t h = 14695981039346656037ULL;
            for (const unsigned char ch : s)
            {
                h ^= static_cast<std::uint64_t>(ch);
                h *= 1099511628211ULL;
            }
            return h;
        }

        [[nodiscard]] UIImage* decode_ui_image_from_data(NSData* data)
        {
            if (data == nil || data.length == 0)
            {
                return nil;
            }
            return [UIImage imageWithData:data];
        }

        [[nodiscard]] UIImage* decode_ui_image_from_file(NSString* path)
        {
            if (path == nil || path.length == 0)
            {
                return nil;
            }
            return [UIImage imageWithContentsOfFile:path];
        }

        [[nodiscard]] UIImage* load_remote_image_cached(std::string_view url_sv)
        {
            if (!os::browser::validate_http_url(url_sv))
            {
                return nil;
            }
            static std::mutex uri_cache_mu;
            const std::scoped_lock lock(uri_cache_mu);

            std::error_code ec;
            const std::filesystem::path cache_dir =
                std::filesystem::path(std::string(NSTemporaryDirectory().UTF8String)) / "natui-uri-img-cache";
            std::filesystem::create_directories(cache_dir, ec);

            char hex_buf[24]{};
            std::snprintf(hex_buf, sizeof(hex_buf), "%016llx.img",
                          static_cast<unsigned long long>(fnv1a_64(url_sv)));
            const std::filesystem::path cache_file = cache_dir / hex_buf;
            NSString* const cache_ns = to_ns_string_checked(cache_file.string());

            if (std::filesystem::exists(cache_file, ec))
            {
                if (NSData* const cached = [NSData dataWithContentsOfFile:cache_ns])
                {
                    if (cached.length > 0)
                    {
                        if (UIImage* const img = decode_ui_image_from_data(cached))
                        {
                            return img;
                        }
                    }
                }
            }

            NSURL* const ns_url = [NSURL URLWithString:to_ns_string_checked(url_sv)];
            if (ns_url == nil)
            {
                return nil;
            }

            NSURLSessionConfiguration* const cfg = [NSURLSessionConfiguration ephemeralSessionConfiguration];
            cfg.timeoutIntervalForRequest = 10.0;
            cfg.timeoutIntervalForResource = 15.0;
            cfg.requestCachePolicy = NSURLRequestReloadIgnoringLocalCacheData;
            NSURLSession* const session = [NSURLSession sessionWithConfiguration:cfg];

            __block NSData* fetched_data = nil;
            __block NSInteger status_code = 0;
            dispatch_semaphore_t sem = dispatch_semaphore_create(0);
            NSURLSessionDataTask* const task = [session
                dataTaskWithURL:ns_url
              completionHandler:^(NSData* data, NSURLResponse* response, NSError* error) {
                  if (error == nil && [response isKindOfClass:[NSHTTPURLResponse class]])
                  {
                      status_code = static_cast<NSHTTPURLResponse*>(response).statusCode;
                      if (status_code >= 200 && status_code < 300 && data != nil && data.length > 0 &&
                          data.length <= (16U * 1024U * 1024U))
                      {
                          fetched_data = data;
                      }
                  }
                  dispatch_semaphore_signal(sem);
              }];
            [task resume];
            (void)dispatch_semaphore_wait(sem, dispatch_time(DISPATCH_TIME_NOW, 12LL * NSEC_PER_SEC));
            [session invalidateAndCancel];

            if (fetched_data == nil)
            {
                return nil;
            }
            if (UIImage* const img = decode_ui_image_from_data(fetched_data))
            {
                [fetched_data writeToFile:cache_ns atomically:YES];
                return img;
            }
            return nil;
        }

        [[nodiscard]] UIImage* load_svg_image(const std::filesystem::path& svg_path)
        {
            const auto doc = gfx::svg_document::try_load_file(svg_path);
            if (!doc.has_value() || doc->items.empty())
            {
                return nil;
            }

            UIGraphicsImageRendererFormat* const fmt = [UIGraphicsImageRendererFormat defaultFormat];
            fmt.opaque = NO;
            UIGraphicsImageRenderer* const r =
                [[UIGraphicsImageRenderer alloc] initWithSize:CGSizeMake(static_cast<CGFloat>(doc->width),
                                                                         static_cast<CGFloat>(doc->height))
                                                       format:fmt];
            return [r imageWithActions:^(UIGraphicsImageRendererContext* rctx) {
                CGContextRef const cg = rctx.CGContext;
                CGContextScaleCTM(cg, static_cast<CGFloat>(doc->width / doc->viewbox_width),
                                  static_cast<CGFloat>(doc->height / doc->viewbox_height));
                CGContextTranslateCTM(cg, static_cast<CGFloat>(-doc->viewbox_x),
                                      static_cast<CGFloat>(-doc->viewbox_y));
                for (const auto& it : doc->items)
                {
                    CGMutablePathRef path = CGPathCreateMutable();
                    natui_uikit_detail::append_svg_path_to_cgpath(path, it.geom, CGAffineTransformIdentity);
                    if (it.has_fill && it.fill_color.a > 0.0F)
                    {
                        CGContextAddPath(cg, path);
                        CGContextSetFillColorWithColor(cg, natui_uikit_detail::to_ui_col(it.fill_color).CGColor);
                        if (it.even_odd)
                        {
                            CGContextEOFillPath(cg);
                        }
                        else
                        {
                            CGContextFillPath(cg);
                        }
                    }
                    if (it.has_stroke && it.stroke_color.a > 0.0F && it.stroke_width > 0.0)
                    {
                        CGContextAddPath(cg, path);
                        CGContextSetStrokeColorWithColor(cg, natui_uikit_detail::to_ui_col(it.stroke_color).CGColor);
                        CGContextSetLineWidth(cg, static_cast<CGFloat>(it.stroke_width));
                        CGContextStrokePath(cg);
                    }
                    CGPathRelease(path);
                }
            }];
        }

        [[nodiscard]] UIImage* load_natui_image(const ui::ui_context* ctx, const core::image_source_spec& sp)
        {
            if (sp.is_font)
            {
                register_bundled_fonts_once(ctx);
                if (sp.font_glyph.empty())
                {
                    return nil;
                }
                const CGFloat side = static_cast<CGFloat>(std::clamp(sp.font_size, 4.0, 256.0));
                UIFont* font = nil;
                if (!sp.font_family.empty())
                {
                    NSString* const fam_ns = to_ns_string_checked(sp.font_family);
                    if ([[UIFont familyNames] containsObject:fam_ns])
                    {
                        UIFontDescriptor* const desc = [[UIFontDescriptor alloc]
                            initWithFontAttributes:@{UIFontDescriptorFamilyAttribute : fam_ns}];
                        if (desc != nil)
                        {
                            font = [UIFont fontWithDescriptor:desc size:side];
                        }
                    }
                    if (font == nil)
                    {
                        font = [UIFont fontWithName:fam_ns size:side];
                    }
                    if (font == nil)
                    {
                        std::string fam_lower = sp.font_family;
                        for (char& ch : fam_lower)
                        {
                            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                        }
                        font = [UIFont fontWithName:to_ns_string_checked(fam_lower) size:side];
                    }
                }
                if (font == nil)
                {
                    font = [UIFont systemFontOfSize:side];
                }
                UIColor* const col =
                    sp.font_color.a > 0.0F ? to_ui_color(sp.font_color) : resolve_system_color([UIColor labelColor], ctx);
                NSString* const glyph_ns = to_ns_string_checked(sp.font_glyph);
                NSDictionary* const attrs = @{
                    NSFontAttributeName : font,
                    NSForegroundColorAttributeName : col,
                };
                NSAttributedString* const att_str = [[NSAttributedString alloc] initWithString:glyph_ns
                                                                                    attributes:attrs];
                const CGSize tsz = [glyph_ns sizeWithAttributes:attrs];
                if (tsz.width <= 0.0 || tsz.height <= 0.0)
                {
                    return nil;
                }
                UIGraphicsImageRendererFormat* const fmt = [[UIGraphicsImageRendererFormat alloc] init];
                fmt.scale = natui_uikit_detail::native_display_scale();
                fmt.opaque = NO;
                UIGraphicsImageRenderer* const r = [[UIGraphicsImageRenderer alloc] initWithSize:tsz format:fmt];
                UIImage* const rendered = [r imageWithActions:^(UIGraphicsImageRendererContext* rctx) {
                    bool drew_ctline = false;
                    if (@available(iOS 26.0, macCatalyst 26.0, *))
                    {
                        CTLineRef const line = CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)att_str);
                        if (line != nullptr)
                        {
                            const CGRect bounds = CTLineGetBoundsWithOptions(line, kCTLineBoundsUseGlyphPathBounds);
                            CGContextRef const cg = rctx.CGContext;
                            if (cg != nullptr && bounds.size.width > 0.0 && bounds.size.height > 0.0)
                            {
                                CGContextSetTextMatrix(cg, CGAffineTransformIdentity);
                                CGContextTranslateCTM(cg, 0.0, tsz.height);
                                CGContextScaleCTM(cg, 1.0, -1.0);
                                CGContextSetTextPosition(cg, (tsz.width * 0.5) - CGRectGetMidX(bounds),
                                                         (tsz.height * 0.5) - CGRectGetMidY(bounds));
                                CTLineDraw(line, cg);
                                drew_ctline = true;
                            }
                            CFRelease(line);
                        }
                    }
                    if (!drew_ctline)
                    {
                        NSStringDrawingContext* const dctx = [[NSStringDrawingContext alloc] init];
                        const CGRect br = [att_str boundingRectWithSize:tsz options:0 context:dctx];
                        [att_str drawInRect:CGRectMake((tsz.width - br.size.width) * 0.5,
                                                       (tsz.height - br.size.height) * 0.5, tsz.width, tsz.height)];
                    }
                }];
                return [rendered
                    imageWithRenderingMode:(sp.font_color.a > 0.0F ? UIImageRenderingModeAlwaysOriginal
                                                                   : UIImageRenderingModeAutomatic)];
            }

            if (sp.source.empty())
            {
                return nil;
            }
            if (sp.source.starts_with("http://") || sp.source.starts_with("https://"))
            {
                return load_remote_image_cached(sp.source);
            }
            if (ctx != nullptr && !ctx->asset_root.empty())
            {
                const std::string candidate = ctx->asset_root + "/Images/" + sp.source;
                std::error_code ec;
                const std::filesystem::path p(candidate);
                if (p.extension() == ".svg")
                {
                    if (std::filesystem::is_regular_file(p, ec))
                    {
                        return load_svg_image(p);
                    }
                    return nil;
                }
                if (std::filesystem::exists(candidate, ec))
                {
                    if (UIImage* const img = decode_ui_image_from_file(to_ns_string_checked(candidate)))
                    {
                        return img;
                    }
                }
                if (!p.has_extension())
                {
                    for (const std::string_view ext : {".png", ".jpg", ".gif"})
                    {
                        const std::string with_ext = candidate + std::string(ext);
                        if (std::filesystem::exists(with_ext, ec))
                        {
                            if (UIImage* const img = decode_ui_image_from_file(to_ns_string_checked(with_ext)))
                            {
                                return img;
                            }
                        }
                    }
                }
                const std::filesystem::path svg_fallback =
                    !p.has_extension() ? std::filesystem::path(candidate + ".svg")
                                         : std::filesystem::path(p).replace_extension(".svg");
                if (std::filesystem::is_regular_file(svg_fallback, ec))
                {
                    return load_svg_image(svg_fallback);
                }
            }
            return nil;
        }

        [[nodiscard]] NSDate* try_parse_date_sv(std::string_view text)
        {
            if (text.empty())
            {
                return nil;
            }
            int month = 0;
            int day = 0;
            int year = 0;
            // Support MM/dd/yyyy or yyyy-MM-dd
            const std::size_t s1 = text.find('/');
            const std::size_t d1 = text.find('-');
            auto parse_int = [](std::string_view sv, int& out) -> bool {
                std::int32_t v = 0;
                if (!core::parse_exact_sv(sv, v))
                {
                    return false;
                }
                out = v;
                return true;
            };
            if (s1 != std::string_view::npos)
            {
                const std::size_t s2 = text.find('/', s1 + 1);
                if (s2 == std::string_view::npos || !parse_int(text.substr(0, s1), month) ||
                    !parse_int(text.substr(s1 + 1, s2 - s1 - 1), day) || !parse_int(text.substr(s2 + 1), year))
                {
                    return nil;
                }
            }
            else if (d1 != std::string_view::npos)
            {
                const std::size_t d2 = text.find('-', d1 + 1);
                if (d2 == std::string_view::npos || !parse_int(text.substr(0, d1), year) ||
                    !parse_int(text.substr(d1 + 1, d2 - d1 - 1), month) || !parse_int(text.substr(d2 + 1), day))
                {
                    return nil;
                }
            }
            else
            {
                return nil;
            }
            NSDateComponents* const comps = [[NSDateComponents alloc] init];
            comps.year = year;
            comps.month = month;
            comps.day = day;
            comps.hour = 12;
            return [[NSCalendar currentCalendar] dateFromComponents:comps];
        }

        [[nodiscard]] NSDate* try_parse_time_sv(std::string_view text)
        {
            if (text.empty())
            {
                return nil;
            }
            const std::size_t c1 = text.find(':');
            if (c1 == std::string_view::npos)
            {
                return nil;
            }
            const std::size_t c2 = text.find(':', c1 + 1);
            std::int32_t h = 0;
            std::int32_t m = 0;
            std::int32_t s = 0;
            if (!core::parse_exact_sv(text.substr(0, c1), h))
            {
                return nil;
            }
            if (c2 != std::string_view::npos)
            {
                if (!core::parse_exact_sv(text.substr(c1 + 1, c2 - c1 - 1), m) ||
                    !core::parse_exact_sv(text.substr(c2 + 1), s))
                {
                    return nil;
                }
            }
            else if (!core::parse_exact_sv(text.substr(c1 + 1), m))
            {
                return nil;
            }
            NSDateComponents* const comps =
                [[NSCalendar currentCalendar] components:(NSCalendarUnitYear | NSCalendarUnitMonth | NSCalendarUnitDay)
                                                fromDate:[NSDate date]];
            comps.hour = h;
            comps.minute = m;
            comps.second = s;
            return [[NSCalendar currentCalendar] dateFromComponents:comps];
        }

#if !TARGET_OS_MACCATALYST
        [[nodiscard]] NSString* format_maui_date(NSDate* date, std::string_view fmt)
        {
            if (date == nil)
            {
                return @"";
            }
            NSDateFormatter* const df = [[NSDateFormatter alloc] init];
            df.locale = [NSLocale currentLocale];
            if (fmt.empty() || fmt == "d")
            {
                df.dateStyle = NSDateFormatterShortStyle;
                df.timeStyle = NSDateFormatterNoStyle;
                NSString* const shortFmt = df.dateFormat;
                if (shortFmt != nil && ![shortFmt containsString:@"yyyy"] && [shortFmt containsString:@"yy"])
                {
                    df.dateFormat = [shortFmt stringByReplacingOccurrencesOfString:@"yy" withString:@"yyyy"];
                }
            }
            else if (fmt == "D")
            {
                df.dateStyle = NSDateFormatterFullStyle;
                df.timeStyle = NSDateFormatterNoStyle;
            }
            else
            {
                df.dateFormat = to_ns_string_checked(fmt);
            }
            NSString* const s = [df stringFromDate:date];
            return s != nil ? s : @"";
        }

        [[nodiscard]] NSString* format_maui_time(NSDate* date, std::string_view fmt)
        {
            if (date == nil)
            {
                return @"";
            }
            NSDateFormatter* const df = [[NSDateFormatter alloc] init];
            df.locale = [NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
            if (fmt.empty() || fmt == "t")
            {
                df.dateFormat = @"h:mm\u202Fa";
            }
            else if (fmt == "T")
            {
                df.dateFormat = @"h:mm:ss\u202Fa";
            }
            else
            {
                std::string fstr(fmt);
                for (std::size_t pos = fstr.find("tt"); pos != std::string::npos; pos = fstr.find("tt", pos))
                {
                    fstr.replace(pos, 2, "a");
                    pos += 1;
                }
                df.dateFormat = to_ns_string_checked(fstr);
            }
            NSString* const s = [df stringFromDate:date];
            return s != nil ? s : @"";
        }
#endif

        void configure_uikit_text_field_default(UITextField* tf, const ui::ui_context* ctx)
        {
            if (tf == nil)
            {
                return;
            }
            const bool is_dark = (ctx != nullptr && ctx->dark_theme);
            tf.clipsToBounds = YES;
            tf.overrideUserInterfaceStyle = is_dark ? UIUserInterfaceStyleDark : UIUserInterfaceStyleLight;
#if TARGET_OS_MACCATALYST
            tf.borderStyle = UITextBorderStyleNone;
            tf.backgroundColor = is_dark ? [UIColor blackColor] : [UIColor whiteColor];
            tf.layer.cornerRadius = 5.0;
            tf.layer.cornerCurve = kCACornerCurveContinuous;
            tf.layer.borderWidth = 0.0;
            tf.layer.borderColor = nil;
            tf.layer.masksToBounds = NO;
            if ([tf isKindOfClass:[NatuiTextField class]])
            {
                static_cast<NatuiTextField*>(tf).natuiBorderColor =
                    [UIColor colorWithWhite:(is_dark ? 1.0 : 0.0) alpha:(is_dark ? 0.20 : 0.199)];
            }
            if (tf.leftView == nil)
            {
                tf.leftView = [[UIView alloc] initWithFrame:CGRectMake(0.0, 0.0, 7.0, 1.0)];
                tf.leftViewMode = UITextFieldViewModeAlways;
            }
            if (tf.rightView == nil)
            {
                tf.rightView = [[UIView alloc] initWithFrame:CGRectMake(0.0, 0.0, 7.0, 1.0)];
                tf.rightViewMode = UITextFieldViewModeAlways;
            }
#else
            tf.borderStyle = UITextBorderStyleNone;
            tf.backgroundColor = is_dark ? [UIColor blackColor] : [UIColor whiteColor];
            tf.layer.cornerRadius = 5.0;
            tf.layer.cornerCurve = kCACornerCurveContinuous;
            tf.layer.borderWidth = 0.0;
            tf.layer.borderColor = nil;
            tf.layer.masksToBounds = NO;
            if ([tf isKindOfClass:[NatuiTextField class]])
            {
                static_cast<NatuiTextField*>(tf).natuiBorderColor =
                    is_dark ? [UIColor colorWithWhite:1.0 alpha:0.20] : [UIColor colorWithWhite:0.0 alpha:0.20];
            }
            if (tf.leftView == nil)
            {
                tf.leftView = [[UIView alloc] initWithFrame:CGRectMake(0.0, 0.0, 7.0, 1.0)];
                tf.leftViewMode = UITextFieldViewModeAlways;
            }
            if (tf.rightView == nil)
            {
                tf.rightView = [[UIView alloc] initWithFrame:CGRectMake(0.0, 0.0, 7.0, 1.0)];
                tf.rightViewMode = UITextFieldViewModeAlways;
            }
#endif
        }

        [[nodiscard]] UIFont* make_ui_font(double size, core::font_attributes attr, std::string_view family)
        {
            const CGFloat sz = static_cast<CGFloat>(std::max(1.0, size));
            UIFont* base = nil;
            if (!family.empty())
            {
                base = [UIFont fontWithName:to_ns_string_checked(family) size:sz];
            }
            if (base == nil)
            {
                base = [UIFont systemFontOfSize:sz];
            }
            UIFontDescriptorSymbolicTraits traits = 0;
            const auto raw = static_cast<std::uint8_t>(attr);
            if ((raw & static_cast<std::uint8_t>(core::font_attributes::bold)) != 0U)
            {
                traits |= UIFontDescriptorTraitBold;
            }
            if ((raw & static_cast<std::uint8_t>(core::font_attributes::italic)) != 0U)
            {
                traits |= UIFontDescriptorTraitItalic;
            }
            if (traits != 0U && base != nil && base.fontDescriptor != nil)
            {
                if (UIFontDescriptor* const d = [base.fontDescriptor fontDescriptorWithSymbolicTraits:traits])
                {
                    if (UIFont* const styled = [UIFont fontWithDescriptor:d size:sz])
                    {
                        return styled;
                    }
                }
                if (traits == UIFontDescriptorTraitBold)
                {
                    return [UIFont boldSystemFontOfSize:sz];
                }
                if (traits == UIFontDescriptorTraitItalic)
                {
                    return [UIFont italicSystemFontOfSize:sz];
                }
            }
            return base;
        }

        [[nodiscard]] CGPathRef create_rounded_rect_path(CGRect rect, gfx::corner_radius cr) noexcept
        {
            return natui_uikit_detail::create_rounded_rect_path(rect, cr);
        }

        class uikit_peer final : public ui::native_peer
        {
        public:
            explicit uikit_peer(core::control_kind kind) : kind_(kind) {}

            ~uikit_peer() override
            {
                uikit_peer::unmount();
            }

            void mount(ui::node& owner, core::node_handle handle) override
            {
                handle_ = handle;
                context_ = owner.context();
#if TARGET_OS_MACCATALYST
                apply_catalyst_ns_appearance(context_ != nullptr && context_->dark_theme);
#endif

                target_ = [[NatuiControlTarget alloc] init];
                target_.context = context_;
                target_.nodeHandleRaw = handle.raw;

                switch (kind_)
                {
                    case core::control_kind::label:
                    {
                        NatuiLabel* const lbl = [[NatuiLabel alloc] initWithFrame:CGRectZero];
                        lbl.numberOfLines = 0;
                        lbl.lineBreakMode = NSLineBreakByWordWrapping;
                        lbl.verticalAlignment = 0;
                        lbl.font = make_ui_font(14.0, core::font_attributes::none, {});
                        lbl.textColor = resolve_system_color([UIColor labelColor], context_);
                        view_ = lbl;
                        break;
                    }
                    case core::control_kind::button:
                    {
                        UIButton* const btn = [UIButton buttonWithType:UIButtonTypeSystem];
                        UIColor* const def_tint = resolve_system_color([UIColor systemBlueColor], context_);
                        btn.tintColor = def_tint;
                        btn.tintAdjustmentMode = UIViewTintAdjustmentModeNormal;
                        [btn setTitleColor:nil forState:UIControlStateNormal];
#if !TARGET_OS_MACCATALYST
                        [btn setTitleColor:nil forState:UIControlStateDisabled];
#else
                        const bool is_dark_btn = (context_ != nullptr && context_->dark_theme);
                        [btn setTitleColor:(is_dark_btn ? [UIColor colorWithRed:(142.0 / 255.0)
                                                                          green:(142.0 / 255.0)
                                                                           blue:(142.0 / 255.0)
                                                                          alpha:0.348]
                                                        : [UIColor colorWithRed:(135.0 / 255.0)
                                                                          green:(135.0 / 255.0)
                                                                           blue:(135.0 / 255.0)
                                                                          alpha:0.449])
                                  forState:UIControlStateDisabled];
#endif
                        if (btn.titleLabel != nil)
                        {
                            btn.titleLabel.font = make_ui_font(14.0, core::font_attributes::none, {});
                            btn.titleLabel.lineBreakMode = NSLineBreakByClipping;
                        }
                        apply_button_content_edge_insets(btn, owner);
                        [btn addTarget:target_
                                      action:@selector(handleButtonTap:)
                            forControlEvents:UIControlEventTouchUpInside];
                        view_ = btn;
                        break;
                    }
                    case core::control_kind::image_button:
                    {
                        UIButton* const btn = [UIButton buttonWithType:UIButtonTypeCustom];
                        btn.imageView.contentMode = UIViewContentModeScaleAspectFit;
                        btn.imageView.clipsToBounds = YES;
                        btn.contentHorizontalAlignment = UIControlContentHorizontalAlignmentFill;
                        btn.contentVerticalAlignment = UIControlContentVerticalAlignmentFill;
                        btn.clipsToBounds = YES;
                        apply_button_content_edge_insets(btn, owner);
                        [btn addTarget:target_
                                      action:@selector(handleButtonTap:)
                            forControlEvents:UIControlEventTouchUpInside];
                        view_ = btn;
                        break;
                    }
                    case core::control_kind::entry:
                    case core::control_kind::picker:
                    {
                        UITextField* const tf = [[NatuiTextField alloc] initWithFrame:CGRectZero];
                        configure_uikit_text_field_default(tf, context_);
                        tf.font = make_ui_font(14.0, core::font_attributes::none, {});
                        tf.textColor = resolve_system_color([UIColor labelColor], context_);
                        if (kind_ == core::control_kind::entry)
                        {
                            [tf addTarget:target_
                                          action:@selector(handleTextEditingChanged:)
                                forControlEvents:UIControlEventEditingChanged];
                        }
                        else
                        {
                            tf.userInteractionEnabled = NO;
                        }
                        view_ = tf;
                        break;
                    }
                    case core::control_kind::slider:
                    {
                        const bool is_dark = (context_ != nullptr && context_->dark_theme);
                        NatuiSlider* const sl = [[NatuiSlider alloc] initWithFrame:CGRectZero];
                        sl.minimumValue = 0.0F;
                        sl.maximumValue = 1.0F;
                        sl.value = 0.0F;
#if TARGET_OS_MACCATALYST
                        if (@available(macCatalyst 15.0, *))
                        {
                            sl.preferredBehavioralStyle = UIBehavioralStylePad;
                        }
#endif
                        UIColor* const def_min_track = resolve_system_color([UIColor systemBlueColor], context_);
                        sl.tintColor = def_min_track;
                        sl.tintAdjustmentMode = UIViewTintAdjustmentModeNormal;
                        sl.minimumTrackTintColor = def_min_track;
                        if (is_dark)
                        {
#if TARGET_OS_MACCATALYST
                            sl.maximumTrackTintColor = [UIColor colorWithWhite:1.0 alpha:0.102];
#else
                            sl.maximumTrackTintColor = [UIColor colorWithWhite:1.0 alpha:(25.0 / 255.0)];
#endif
                        }
                        else
                        {
#if TARGET_OS_MACCATALYST
                            sl.maximumTrackTintColor = [UIColor colorWithWhite:0.0 alpha:0.102];
#else
                            sl.maximumTrackTintColor = [UIColor colorWithWhite:0.0 alpha:(25.0 / 255.0)];
#endif
                        }
                        [sl setThumbImage:make_slider_pill_thumb(nil, is_dark, true) forState:UIControlStateNormal];
                        [sl setThumbImage:make_slider_pill_thumb(nil, is_dark, false) forState:UIControlStateDisabled];
                        view_ = sl;
                        break;
                    }
                    case core::control_kind::switch_control:
                    {
                        UISwitch* const sw = [[UISwitch alloc] initWithFrame:CGRectZero];
                        const UIUserInterfaceStyle sw_style =
                            (context_ != nullptr && context_->dark_theme) ? UIUserInterfaceStyleDark
                                                                          : UIUserInterfaceStyleLight;
                        sw.overrideUserInterfaceStyle = sw_style;
                        if (@available(iOS 17.0, macCatalyst 17.0, *))
                        {
                            sw.traitOverrides.userInterfaceStyle = sw_style;
                        }
                        if (@available(iOS 14.0, *))
                        {
                            sw.preferredStyle = UISwitchStyleSliding;
                        }
                        view_ = sw;
                        break;
                    }
                    case core::control_kind::check_box:
                    {
                        NatuiCheckBox* const cb = [[NatuiCheckBox alloc] initWithFrame:CGRectZero];
                        cb.darkTheme = (context_ != nullptr && context_->dark_theme) ? YES : NO;
                        view_ = cb;
                        break;
                    }
                    case core::control_kind::radio_button:
                    {
                        NatuiRadioButton* const rb = [[NatuiRadioButton alloc] initWithFrame:CGRectZero];
                        rb.ringColor = (context_ != nullptr && context_->dark_theme) ? [UIColor whiteColor]
                                                                                     : [UIColor blackColor];
                        rb.textLabel.textColor = resolve_system_color([UIColor labelColor], context_);
                        rb.hasCustomChildren = !owner.children().empty() ? YES : NO;
                        view_ = rb;
                        break;
                    }
                    case core::control_kind::stepper:
                    {
                        const bool is_dark = (context_ != nullptr && context_->dark_theme);
                        NatuiStepperView* const sv = [[NatuiStepperView alloc] initWithFrame:CGRectZero];
                        sv.darkTheme = is_dark ? YES : NO;
                        UIStepper* const st = sv.stepper;
                        st.minimumValue = 0.0;
                        st.maximumValue = 100.0;
                        st.stepValue = 1.0;
                        st.value = 0.0;
#if !TARGET_OS_MACCATALYST
                        configure_stepper_images(st, is_dark);
#endif
                        view_ = sv;
                        break;
                    }
                    case core::control_kind::progress_bar:
                    {
                        UIProgressView* const pv =
                            [[UIProgressView alloc] initWithProgressViewStyle:UIProgressViewStyleDefault];
                        pv.progress = 0.0F;
                        pv.tintColor = resolve_system_color([UIColor systemBlueColor], context_);
                        pv.tintAdjustmentMode = UIViewTintAdjustmentModeNormal;
                        pv.trackTintColor = resolve_system_color([UIColor systemFillColor], context_);
                        view_ = pv;
                        break;
                    }
                    case core::control_kind::activity_indicator:
                    {
                        UIActivityIndicatorView* const ai = [[UIActivityIndicatorView alloc]
                            initWithActivityIndicatorStyle:UIActivityIndicatorViewStyleMedium];
                        ai.hidesWhenStopped = YES;
                        const bool is_dark = (context_ != nullptr && context_->dark_theme);
                        ai.overrideUserInterfaceStyle =
                            is_dark ? UIUserInterfaceStyleDark : UIUserInterfaceStyleLight;
                        if (@available(iOS 17.0, *))
                        {
                            ai.traitOverrides.userInterfaceStyle = ai.overrideUserInterfaceStyle;
                        }
                        ai.color = resolve_system_color([UIColor secondaryLabelColor], context_);
                        view_ = ai;
                        break;
                    }
                    case core::control_kind::editor:
                    {
                        NatuiEditor* const ed = [[NatuiEditor alloc] initWithFrame:CGRectZero];
                        ed.font = make_ui_font(14.0, core::font_attributes::none, {});
                        ed.textColor = resolve_system_color([UIColor labelColor], context_);
                        ed.placeholderLabel.textColor = resolve_placeholder_color(context_);
                        view_ = ed;
                        break;
                    }
                    case core::control_kind::search_bar:
                    {
                        const bool is_dark = (context_ != nullptr && context_->dark_theme);
                        UISearchBar* const sb = [[UISearchBar alloc] initWithFrame:CGRectZero];
                        sb.overrideUserInterfaceStyle =
                            is_dark ? UIUserInterfaceStyleDark : UIUserInterfaceStyleLight;
                        sb.searchTextField.overrideUserInterfaceStyle =
                            is_dark ? UIUserInterfaceStyleDark : UIUserInterfaceStyleLight;
#if TARGET_OS_MACCATALYST
                        if (is_dark)
                        {
                            sb.barStyle = UIBarStyleBlack;
                            sb.searchBarStyle = UISearchBarStyleDefault;
                            sb.searchTextField.backgroundColor = [UIColor colorWithWhite:(50.0 / 255.0) alpha:1.0];
                            sb.searchTextField.layer.cornerRadius = 14.0;
                            sb.searchTextField.layer.cornerCurve = kCACornerCurveContinuous;
                            sb.searchTextField.layer.borderWidth = 0.0;
                            sb.searchTextField.layer.borderColor = nil;
                            sb.searchTextField.layer.masksToBounds = YES;
                            if (sb.searchTextField.leftView != nil)
                            {
                                sb.searchTextField.leftView.tintColor =
                                    resolve_system_color([UIColor labelColor], context_);
                            }
                        }
                        else
                        {
                            sb.barStyle = UIBarStyleDefault;
                            sb.searchBarStyle = UISearchBarStyleDefault;
                            sb.searchTextField.backgroundColor = [UIColor colorWithWhite:0.941 alpha:1.0];
                            sb.searchTextField.layer.cornerRadius = 14.0;
                            sb.searchTextField.layer.cornerCurve = kCACornerCurveContinuous;
                            sb.searchTextField.layer.borderWidth = 0.0;
                            sb.searchTextField.layer.masksToBounds = YES;
                        }
#else
                        sb.barStyle = UIBarStyleDefault;
                        sb.searchBarStyle = UISearchBarStyleDefault;
                        if (is_dark)
                        {
                            sb.searchTextField.backgroundColor = [UIColor colorWithWhite:0.075 alpha:1.0];
                            sb.searchTextField.layer.cornerRadius = 18.0;
                            sb.searchTextField.layer.cornerCurve = kCACornerCurveCircular;
                            sb.searchTextField.layer.borderWidth = 1.0;
                            sb.searchTextField.layer.borderColor = [UIColor colorWithWhite:0.155 alpha:1.0].CGColor;
                            sb.searchTextField.layer.masksToBounds = YES;
                            if (sb.searchTextField.leftView != nil)
                            {
                                sb.searchTextField.leftView.tintColor =
                                    resolve_system_color([UIColor labelColor], context_);
                            }
                        }
#endif
                        sb.searchTextField.font = make_ui_font(14.0, core::font_attributes::none, {});
                        sb.searchTextField.textColor = resolve_system_color([UIColor labelColor], context_);
                        view_ = sb;
                        break;
                    }
                    case core::control_kind::date_picker:
                    {
#if TARGET_OS_MACCATALYST
                        const bool is_dark = (context_ != nullptr && context_->dark_theme);
                        apply_catalyst_ns_appearance(is_dark);
                        UIDatePicker* const dp = [[UIDatePicker alloc] initWithFrame:CGRectZero];
                        dp.overrideUserInterfaceStyle = is_dark ? UIUserInterfaceStyleDark : UIUserInterfaceStyleLight;
                        if (@available(macCatalyst 17.0, *))
                        {
                            dp.traitOverrides.userInterfaceStyle = dp.overrideUserInterfaceStyle;
                        }
                        dp.datePickerMode = UIDatePickerModeDate;
                        dp.preferredDatePickerStyle = UIDatePickerStyleCompact;
                        apply_catalyst_view_ns_appearance(dp, is_dark);
                        view_ = dp;
#else
                        UITextField* const tf = [[NatuiTextField alloc] initWithFrame:CGRectZero];
                        configure_uikit_text_field_default(tf, context_);
                        tf.font = make_ui_font(14.0, core::font_attributes::none, {});
                        tf.textColor = resolve_system_color([UIColor labelColor], context_);
                        tf.text = format_maui_date([NSDate date], "");
                        tf.userInteractionEnabled = NO;
                        view_ = tf;
#endif
                        break;
                    }
                    case core::control_kind::time_picker:
                    {
#if TARGET_OS_MACCATALYST
                        const bool is_dark = (context_ != nullptr && context_->dark_theme);
                        apply_catalyst_ns_appearance(is_dark);
                        UIDatePicker* const dp = [[UIDatePicker alloc] initWithFrame:CGRectZero];
                        dp.overrideUserInterfaceStyle = is_dark ? UIUserInterfaceStyleDark : UIUserInterfaceStyleLight;
                        if (@available(macCatalyst 17.0, *))
                        {
                            dp.traitOverrides.userInterfaceStyle = dp.overrideUserInterfaceStyle;
                        }
                        dp.datePickerMode = UIDatePickerModeTime;
                        dp.preferredDatePickerStyle = UIDatePickerStyleCompact;
                        apply_catalyst_view_ns_appearance(dp, is_dark);
                        view_ = dp;
#else
                        UITextField* const tf = [[NatuiTextField alloc] initWithFrame:CGRectZero];
                        configure_uikit_text_field_default(tf, context_);
                        tf.font = make_ui_font(14.0, core::font_attributes::none, {});
                        tf.textColor = resolve_system_color([UIColor labelColor], context_);
                        tf.text = format_maui_time(try_parse_time_sv("00:00:00"), "");
                        tf.userInteractionEnabled = NO;
                        view_ = tf;
#endif
                        break;
                    }
                    case core::control_kind::image:
                    {
                        UIImageView* const iv = [[NatuiImageView alloc] initWithFrame:CGRectZero];
                        iv.contentMode = UIViewContentModeScaleAspectFit;
                        iv.clipsToBounds = YES;
                        view_ = iv;
                        break;
                    }
                    case core::control_kind::scroll_view:
                    {
                        UIScrollView* const sv = [[UIScrollView alloc] initWithFrame:CGRectZero];
                        sv.contentInsetAdjustmentBehavior = UIScrollViewContentInsetAdjustmentNever;
                        sv.clipsToBounds = YES;
                        sv.showsVerticalScrollIndicator = YES;
                        sv.showsHorizontalScrollIndicator = YES;
                        view_ = sv;
                        break;
                    }
                    case core::control_kind::content_page:
                    {
                        UIView* const v = [[UIView alloc] initWithFrame:CGRectZero];
                        v.backgroundColor = resolve_system_color([UIColor systemBackgroundColor], context_);
                        view_ = v;
                        break;
                    }
                    case core::control_kind::frame:
                    {
                        has_shadow_ = true;
                        UIView* const v = [[UIView alloc] initWithFrame:CGRectZero];
                        v.backgroundColor = resolve_system_color([UIColor systemBackgroundColor], context_);
                        v.layer.cornerRadius = 5.0;
                        v.layer.cornerCurve = kCACornerCurveContinuous;
                        v.layer.shadowColor = UIColor.blackColor.CGColor;
                        v.layer.shadowOffset = CGSizeZero;
                        v.layer.shadowRadius = 2.5;
                        v.layer.shadowOpacity = 0.8F;
                        view_ = v;
                        break;
                    }
                    case core::control_kind::ellipse:
                    case core::control_kind::rectangle:
                    case core::control_kind::line:
                    case core::control_kind::polygon:
                    case core::control_kind::polyline:
                    case core::control_kind::path_shape:
                    {
                        NatuiShapeView* const sv = [[NatuiShapeView alloc] initWithFrame:CGRectZero];
                        sv.shapeKind = kind_;
                        view_ = sv;
                        break;
                    }
                    case core::control_kind::indicator_view:
                    {
                        NatuiIndicatorView* const ind = [[NatuiIndicatorView alloc] initWithFrame:CGRectZero];
                        view_ = ind;
                        break;
                    }
                    case core::control_kind::web_view:
                    case core::control_kind::hybrid_web_view:
                    {
#if TARGET_OS_MACCATALYST
                        apply_catalyst_ns_appearance(context_ != nullptr && context_->dark_theme);
#endif
                        WKWebViewConfiguration* const cfg = [[WKWebViewConfiguration alloc] init];
                        WKWebView* const wv = [[WKWebView alloc] initWithFrame:CGRectZero configuration:cfg];
                        wv.scrollView.contentInsetAdjustmentBehavior = UIScrollViewContentInsetAdjustmentNever;
                        const bool is_dark = (context_ != nullptr && context_->dark_theme);
                        wv.overrideUserInterfaceStyle =
                            is_dark ? UIUserInterfaceStyleDark : UIUserInterfaceStyleLight;
                        if (@available(iOS 17.0, macCatalyst 17.0, *))
                        {
                            wv.traitOverrides.userInterfaceStyle =
                                is_dark ? UIUserInterfaceStyleDark : UIUserInterfaceStyleLight;
                        }
                        if (@available(iOS 15.0, macCatalyst 15.0, *))
                        {
                            wv.underPageBackgroundColor = [UIColor whiteColor];
                        }
#if TARGET_OS_MACCATALYST
                        apply_catalyst_view_ns_appearance(wv, is_dark);
#endif
                        webDelegate_ = [[NatuiWebDelegate alloc] init];
                        webDelegate_.isHybrid = (kind_ == core::control_kind::hybrid_web_view) ? YES : NO;
                        webDelegate_.loadPending = NO;
                        webDelegate_.loadFinished = NO;
                        if (context_ != nullptr && !context_->asset_root.empty())
                        {
                            std::error_code ec;
                            const auto canon = std::filesystem::weakly_canonical(context_->asset_root + "/Raw", ec);
                            if (!ec)
                            {
                                webDelegate_.canonicalRawRoot = to_ns_string_checked(canon.string());
                            }
                        }
                        wv.navigationDelegate = webDelegate_;
                        view_ = wv;
                        break;
                    }
                    case core::control_kind::table_view:
                    {
                        UIScrollView* const sv = [[UIScrollView alloc] initWithFrame:CGRectZero];
                        sv.contentInsetAdjustmentBehavior = UIScrollViewContentInsetAdjustmentNever;
                        sv.clipsToBounds = YES;
                        sv.backgroundColor = resolve_system_color([UIColor systemGroupedBackgroundColor], context_);
                        view_ = sv;
                        break;
                    }
                    case core::control_kind::collection_view:
                    case core::control_kind::carousel_view:
                    {
                        UIScrollView* const sv = [[UIScrollView alloc] initWithFrame:CGRectZero];
                        sv.contentInsetAdjustmentBehavior = UIScrollViewContentInsetAdjustmentNever;
                        sv.clipsToBounds = YES;
                        sv.backgroundColor = [UIColor clearColor];
                        if (kind_ == core::control_kind::carousel_view)
                        {
                            sv.pagingEnabled = YES;
                        }
                        view_ = sv;
                        break;
                    }
                    case core::control_kind::table_section:
                    {
                        NatuiTableSectionView* const sec = [[NatuiTableSectionView alloc] initWithFrame:CGRectZero];
                        sec.titleLabel.textColor = resolve_system_color([UIColor secondaryLabelColor], context_);
                        sec.separatorView.backgroundColor = resolve_system_color([UIColor separatorColor], context_);
                        view_ = sec;
                        break;
                    }
                    case core::control_kind::text_cell:
                    case core::control_kind::entry_cell:
                    case core::control_kind::switch_cell:
                    case core::control_kind::view_cell:
                    {
                        NatuiTableCellView* const cell = [[NatuiTableCellView alloc] initWithFrame:CGRectZero];
                        cell.cellKind = kind_;
                        cell.backgroundColor = [UIColor clearColor];
                        cell.primaryLabel.textColor = resolve_system_color([UIColor labelColor], context_);
                        cell.detailLabel.textColor = resolve_system_color([UIColor secondaryLabelColor], context_);
                        cell.entryField.textColor = resolve_system_color([UIColor labelColor], context_);
                        cell.bottomLine.backgroundColor = resolve_system_color([UIColor separatorColor], context_);
                        const UIUserInterfaceStyle sw_style =
                            (context_ != nullptr && context_->dark_theme) ? UIUserInterfaceStyleDark
                                                                          : UIUserInterfaceStyleLight;
                        cell.switchControl.overrideUserInterfaceStyle = sw_style;
                        if (@available(iOS 17.0, macCatalyst 17.0, *))
                        {
                            cell.switchControl.traitOverrides.userInterfaceStyle = sw_style;
                        }
                        view_ = cell;
                        break;
                    }
                    case core::control_kind::border:
                    {
                        view_ = [[NatuiBorderView alloc] initWithFrame:CGRectZero];
                        break;
                    }
                    default:
                    {
                        UIView* const v = [[UIView alloc] initWithFrame:CGRectZero];
                        view_ = v;
                        break;
                    }
                }
                if (view_ != nil)
                {
                    view_.overrideUserInterfaceStyle = (context_ != nullptr && context_->dark_theme)
                                                           ? UIUserInterfaceStyleDark
                                                           : UIUserInterfaceStyleLight;
                }
            }

            void unmount() noexcept override
            {
                if (target_ != nil)
                {
                    target_.context = nullptr;
                    target_.nodeHandleRaw = 0;
                }
                if (UIButton* const btn = [view_ isKindOfClass:[UIButton class]] ? static_cast<UIButton*>(view_) : nil)
                {
                    if (target_ != nil)
                    {
                        [btn removeTarget:target_ action:nullptr forControlEvents:UIControlEventAllEvents];
                    }
                }
                if (UITextField* const tf =
                        [view_ isKindOfClass:[UITextField class]] ? static_cast<UITextField*>(view_) : nil)
                {
                    if (target_ != nil)
                    {
                        [tf removeTarget:target_ action:nullptr forControlEvents:UIControlEventAllEvents];
                    }
                }
                target_ = nil;
                if (WKWebView* const wv = [view_ isKindOfClass:[WKWebView class]] ? static_cast<WKWebView*>(view_) : nil)
                {
                    wv.navigationDelegate = nil;
                }
                webDelegate_ = nil;
                last_web_source_.clear();
                if (gradient_layer_ != nil)
                {
                    [gradient_layer_ removeFromSuperlayer];
                    gradient_layer_ = nil;
                }
                if (maui_border_layer_ != nil)
                {
                    [maui_border_layer_ setClipPath:nullptr];
                    [maui_border_layer_ removeFromSuperlayer];
                    maui_border_layer_ = nil;
                }
#if !TARGET_OS_MACCATALYST
                if (solid_border_bg_layer_ != nil)
                {
                    [solid_border_bg_layer_ removeFromSuperlayer];
                    solid_border_bg_layer_ = nil;
                }
#endif
                if (border_layer_ != nil)
                {
                    border_layer_.mask = nil;
                    [border_layer_ removeFromSuperlayer];
                    border_layer_ = nil;
                }
                if (border_clip_mask_ != nil)
                {
                    border_clip_mask_ = nil;
                }
                if (clip_image_view_ != nil)
                {
                    clip_image_view_.layer.mask = nil;
                    [clip_image_view_ removeFromSuperview];
                    clip_image_view_ = nil;
                }
                if (mask_layer_ != nil)
                {
                    mask_layer_ = nil;
                }
                border_bg_color_ = nil;
                if (view_ != nil)
                {
                    if ([view_ isKindOfClass:[NatuiBorderView class]])
                    {
                        NatuiBorderView* const bv = static_cast<NatuiBorderView*>(view_);
                        bv.hasContentClipRect = NO;
                        [bv setContentClipPath:nullptr];
                        [bv applyContentClipMask];
                    }
                    if (poly_subview_masked_)
                    {
                        for (UIView* sub in view_.subviews)
                        {
                            sub.layer.mask = nil;
                        }
                        poly_subview_masked_ = false;
                    }
                    view_.layer.mask = nil;
                    [view_ removeFromSuperview];
                    view_ = nil;
                }
                context_ = nullptr;
                handle_ = {};
            }

            void flush_properties(ui::node& owner, const core::prop_dirty_mask& dirty_mask) override
            {
                if (view_ == nil)
                {
                    return;
                }

                if (dirty_mask.test(core::prop_id::is_visible))
                {
                    view_.hidden = owner.is_visible() ? NO : YES;
                }
                if (dirty_mask.test(core::prop_id::opacity))
                {
                    view_.alpha = static_cast<CGFloat>(std::clamp(owner.opacity(), 0.0, 1.0));
                }
                if (dirty_mask.test(core::prop_id::z_index))
                {
                    view_.layer.zPosition = static_cast<CGFloat>(owner.get<std::int32_t>(core::prop_id::z_index));
                }
                if (dirty_mask.test(core::prop_id::rotation) || dirty_mask.test(core::prop_id::scale))
                {
                    const double rot_deg = owner.get<double>(core::prop_id::rotation);
                    const double sc = owner.get<double>(core::prop_id::scale);
                    CGAffineTransform xform = CGAffineTransformIdentity;
                    if (std::abs(rot_deg) > 1e-6)
                    {
                        xform = CGAffineTransformRotate(xform, static_cast<CGFloat>(rot_deg * M_PI / 180.0));
                    }
                    if (std::abs(sc - 1.0) > 1e-6)
                    {
                        xform = CGAffineTransformScale(xform, static_cast<CGFloat>(sc), static_cast<CGFloat>(sc));
                    }
                    view_.transform = xform;
                }

                // Background / Color / Gradient Paint
                if (dirty_mask.test(core::prop_id::background_color) || dirty_mask.test(core::prop_id::background) ||
                    dirty_mask.test(core::prop_id::color) || dirty_mask.test(core::prop_id::is_selected))
                {
                    apply_background_and_paint(owner);
                }

                if (dirty_mask.test(core::prop_id::corner_radius))
                {
                    corner_radius_ = owner.get<gfx::corner_radius>(core::prop_id::corner_radius);
                    has_corner_radius_ = owner.is_prop_set(core::prop_id::corner_radius);
                    if (kind_ == core::control_kind::radio_button && owner.children().empty() &&
                        [view_ isKindOfClass:[NatuiRadioButton class]])
                    {
                        NatuiRadioButton* const rb = static_cast<NatuiRadioButton*>(view_);
                        rb.borderCornerRadius = static_cast<CGFloat>(
                            std::max({corner_radius_.top_left, corner_radius_.top_right, corner_radius_.bottom_left,
                                      corner_radius_.bottom_right}));
                        view_.layer.cornerRadius = 0.0;
                        [rb setNeedsDisplay];
                    }
                }
                else if (kind_ == core::control_kind::frame && !has_corner_radius_)
                {
                    corner_radius_ = gfx::corner_radius{5.0};
                    has_corner_radius_ = true;
                }

                if (dirty_mask.test(core::prop_id::shadow) || dirty_mask.test(core::prop_id::has_shadow))
                {
                    const auto& sh = owner.get<core::shadow_spec>(core::prop_id::shadow);
                    if (sh.enabled)
                    {
                        has_shadow_ = true;
                        const auto sc = gfx::try_solid_color(sh.brush).value_or(gfx::colors::black);
                        view_.layer.shadowColor = to_ui_color(sc).CGColor;
                        view_.layer.shadowOffset =
                            CGSizeMake(static_cast<CGFloat>(sh.offset.x), static_cast<CGFloat>(sh.offset.y));
                        view_.layer.shadowRadius = static_cast<CGFloat>(std::max(0.0, sh.radius) * 0.5);
                        view_.layer.shadowOpacity = static_cast<float>(std::clamp(sh.opacity, 0.0, 1.0));
                    }
                    else if (kind_ == core::control_kind::frame)
                    {
                        const bool hs = owner.get<bool>(core::prop_id::has_shadow);
                        has_shadow_ = hs;
                        view_.layer.shadowColor = UIColor.blackColor.CGColor;
                        view_.layer.shadowOffset = CGSizeZero;
                        view_.layer.shadowRadius = 2.5;
                        view_.layer.shadowOpacity = hs ? 0.8F : 0.0F;
                    }
                    else
                    {
                        has_shadow_ = false;
                        view_.layer.shadowOpacity = 0.0F;
                    }
                }

                if (dirty_mask.test(core::prop_id::border_color) || dirty_mask.test(core::prop_id::border_width))
                {
                    const auto bc = owner.get<gfx::color>(core::prop_id::border_color);
                    const double bw = owner.get<double>(core::prop_id::border_width);
                    if (kind_ == core::control_kind::radio_button && owner.children().empty() &&
                        [view_ isKindOfClass:[NatuiRadioButton class]])
                    {
                        NatuiRadioButton* const rb = static_cast<NatuiRadioButton*>(view_);
                        const double effective_bw = std::max(0.0, bw);
                        rb.borderWidth = (bc.a > 0.0F && effective_bw > 0.0) ? static_cast<CGFloat>(effective_bw) : 0.0;
                        rb.borderStrokeColor = (bc.a > 0.0F && effective_bw > 0.0) ? to_ui_color(bc) : nil;
                        view_.layer.borderWidth = 0.0;
                        view_.layer.borderColor = nullptr;
                        [rb setNeedsDisplay];
                    }
                    else if (kind_ != core::control_kind::border)
                    {
                        const bool is_btn_like =
                            (kind_ == core::control_kind::button || kind_ == core::control_kind::image_button ||
                             kind_ == core::control_kind::radio_button);
                        const double effective_bw =
                            is_btn_like
                                ? std::max(0.0, bw)
                                : ((owner.is_prop_set(core::prop_id::border_width) || bw > 0.0) ? std::max(0.0, bw)
                                                                                                 : 1.0);
                        if (bc.a > 0.0F && effective_bw > 0.0)
                        {
                            view_.layer.borderColor = to_ui_color(bc).CGColor;
                            view_.layer.borderWidth = static_cast<CGFloat>(effective_bw);
                        }
                        else if (kind_ == core::control_kind::frame || is_btn_like)
                        {
                            view_.layer.borderWidth = 0.0;
                        }
                    }
                }

                if (dirty_mask.test(core::prop_id::clip))
                {
                    clip_geom_ = owner.get<core::geometry_ref>(core::prop_id::clip);
                }

                if (kind_ == core::control_kind::border &&
                    (dirty_mask.test(core::prop_id::stroke) || dirty_mask.test(core::prop_id::stroke_thickness) ||
                     dirty_mask.test(core::prop_id::stroke_dash_array) ||
                     dirty_mask.test(core::prop_id::stroke_dash_offset) ||
                     dirty_mask.test(core::prop_id::stroke_line_join) ||
                     dirty_mask.test(core::prop_id::stroke_line_cap) ||
                     dirty_mask.test(core::prop_id::stroke_shape) ||
                     dirty_mask.test(core::prop_id::corner_radius)))
                {
                    update_border_stroke(owner);
                }

                if (dirty_mask.test(core::prop_id::is_enabled) || dirty_mask.test(core::prop_id::input_transparent))
                {
                    const bool en = owner.is_effectively_enabled();
                    const bool it = owner.get<bool>(core::prop_id::input_transparent);
                    view_.userInteractionEnabled = (en && !it) ? YES : NO;
                    if ([view_ isKindOfClass:[UIControl class]])
                    {
                        static_cast<UIControl*>(view_).enabled = en ? YES : NO;
#if !TARGET_OS_MACCATALYST
                        if ((kind_ == core::control_kind::date_picker || kind_ == core::control_kind::time_picker) &&
                            [view_ isKindOfClass:[UITextField class]])
                        {
                            const bool is_dark_tf = (context_ != nullptr && context_->dark_theme);
                            const bool has_custom_bg =
                                (owner.is_prop_set(core::prop_id::background) &&
                                 !std::holds_alternative<std::monostate>(
                                     owner.get<gfx::paint>(core::prop_id::background))) ||
                                (owner.is_prop_set(core::prop_id::background_color) &&
                                 owner.get<gfx::color>(core::prop_id::background_color).a > 0.0F);
                            if (!has_custom_bg)
                            {
                                UITextField* const tf = static_cast<UITextField*>(view_);
                                tf.backgroundColor = is_dark_tf
                                    ? (en ? [UIColor blackColor] : [UIColor colorWithWhite:5.0 / 255.0 alpha:1.0])
                                    : (en ? [UIColor whiteColor] : [UIColor colorWithWhite:250.0 / 255.0 alpha:1.0]);
                                if ([tf isKindOfClass:[NatuiTextField class]])
                                {
                                    static_cast<NatuiTextField*>(tf).natuiBorderColor = is_dark_tf
                                        ? (en ? [UIColor colorWithWhite:0.20 alpha:1.0]
                                              : [UIColor colorWithWhite:1.0 alpha:0.172])
                                        : [UIColor colorWithWhite:0.0 alpha:(en ? 0.20 : 0.172)];
                                }
                            }
                        }
#endif
                        if ([view_ isKindOfClass:[NatuiCheckBox class]])
                        {
                            [static_cast<NatuiCheckBox*>(view_) updateDisplay];
                        }
                        else if ([view_ isKindOfClass:[NatuiRadioButton class]])
                        {
                            [view_ setNeedsDisplay];
                        }
                    }
                    else if (NatuiStepperView* const sv = [view_ isKindOfClass:[NatuiStepperView class]]
                                                              ? static_cast<NatuiStepperView*>(view_)
                                                              : nil)
                    {
                        sv.stepper.enabled = en ? YES : NO;
#if TARGET_OS_MACCATALYST
                        [sv setNeedsDisplay];
#endif
                    }
                }
                if (dirty_mask.test(core::prop_id::automation_id))
                {
                    const std::string_view aid = owner.automation_id();
                    view_.accessibilityIdentifier = aid.empty() ? nil : to_ns_string_checked(aid);
                }

                const bool text_dirty =
                    dirty_mask.test(core::prop_id::text) || dirty_mask.test(core::prop_id::formatted_text) ||
                    dirty_mask.test(core::prop_id::character_spacing) ||
                    dirty_mask.test(core::prop_id::text_decorations_prop);
                const bool color_dirty = dirty_mask.test(core::prop_id::text_color);
                const bool font_dirty = dirty_mask.test(core::prop_id::font_size) ||
                                        dirty_mask.test(core::prop_id::font_attributes) ||
                                        dirty_mask.test(core::prop_id::font_family) ||
                                        dirty_mask.test(core::prop_id::child_role);
                const bool align_dirty = dirty_mask.test(core::prop_id::horizontal_text_alignment) ||
                                         dirty_mask.test(core::prop_id::vertical_text_alignment);
                const bool wrap_dirty = dirty_mask.test(core::prop_id::line_break_mode_prop) ||
                                        dirty_mask.test(core::prop_id::max_lines);

                const auto role = owner.get<core::collection_child_role>(core::prop_id::child_role);
                const bool default_col_hf =
                    (kind_ == core::control_kind::label) &&
                    (role == core::collection_child_role::header || role == core::collection_child_role::footer) &&
                    !owner.is_prop_set(core::prop_id::font_size) &&
                    !owner.is_prop_set(core::prop_id::font_attributes);
                const double font_size_val =
                    default_col_hf ? 17.0 : owner.get<double>(core::prop_id::font_size);
#if TARGET_OS_MACCATALYST
                UIFont* const font =
                    default_col_hf
                        ? [UIFont systemFontOfSize:static_cast<CGFloat>(font_size_val) weight:UIFontWeightSemibold]
                        : make_ui_font(font_size_val,
                                       owner.get<core::font_attributes>(core::prop_id::font_attributes),
                                       owner.get<std::string>(core::prop_id::font_family));
#else
                const auto fattr = default_col_hf ? core::font_attributes::bold
                                                  : owner.get<core::font_attributes>(core::prop_id::font_attributes);
                const auto& ffamily = owner.get<std::string>(core::prop_id::font_family);
                UIFont* const font = make_ui_font(font_size_val, fattr, ffamily);
#endif

                if (NatuiLabel* const lbl =
                        [view_ isKindOfClass:[NatuiLabel class]] ? static_cast<NatuiLabel*>(view_) : nil)
                {
                    if (align_dirty)
                    {
                        lbl.textAlignment =
                            to_ns_text_alignment(owner.get<core::text_alignment>(core::prop_id::horizontal_text_alignment));
                        if (owner.is_prop_set(core::prop_id::vertical_text_alignment))
                        {
                            const auto va = owner.get<core::text_alignment>(core::prop_id::vertical_text_alignment);
                            lbl.verticalAlignment = (va == core::text_alignment::start)
                                                        ? 0
                                                        : (va == core::text_alignment::end ? 2 : 1);
                        }
                        else
                        {
                            lbl.verticalAlignment = 0;
                        }
                    }
                    if (wrap_dirty)
                    {
                        const auto lbm = owner.get<core::line_break_mode>(core::prop_id::line_break_mode_prop);
                        lbl.lineBreakMode = to_ns_line_break_mode(lbm);
                        const auto ml = owner.get<std::int32_t>(core::prop_id::max_lines);
                        lbl.numberOfLines =
                            (ml > 0) ? static_cast<NSInteger>(ml)
                                     : ((lbm == core::line_break_mode::word_wrap ||
                                         lbm == core::line_break_mode::character_wrap)
                                            ? 0
                                            : 1);
                    }
                    if (font_dirty)
                    {
                        lbl.font = font;
                    }
                    UIColor* const effective_tc = [&]() {
                        const auto tc = owner.get<gfx::color>(core::prop_id::text_color);
                        return tc.a > 0.0F ? to_ui_color(tc) : resolve_system_color([UIColor labelColor], context_);
                    }();
                    if (color_dirty)
                    {
                        lbl.textColor = effective_tc;
                    }
                    if (text_dirty || color_dirty || font_dirty || align_dirty || wrap_dirty)
                    {
                        apply_label_text(owner, lbl, font, effective_tc);
                    }
                    if (dirty_mask.test(core::prop_id::padding))
                    {
                        const auto pad = owner.padding();
                        lbl.textInsets = UIEdgeInsetsMake(
                            static_cast<CGFloat>(std::max(0.0, pad.top)),
                            static_cast<CGFloat>(std::max(0.0, pad.left)),
                            static_cast<CGFloat>(std::max(0.0, pad.bottom)),
                            static_cast<CGFloat>(std::max(0.0, pad.right)));
                        [lbl setNeedsDisplay];
                    }
                }
                else if (UIButton* const btn =
                             [view_ isKindOfClass:[UIButton class]] ? static_cast<UIButton*>(view_) : nil)
                {
                    if (dirty_mask.test(core::prop_id::padding) || dirty_mask.test(core::prop_id::border_width) ||
                        dirty_mask.test(core::prop_id::border_color))
                    {
                        apply_button_content_edge_insets(btn, owner);
                    }
                    if (dirty_mask.test(core::prop_id::line_break_mode_prop) && btn.titleLabel != nil)
                    {
                        const auto lbm = owner.is_prop_set(core::prop_id::line_break_mode_prop)
                                             ? owner.get<core::line_break_mode>(core::prop_id::line_break_mode_prop)
                                             : core::line_break_mode::no_wrap;
                        btn.titleLabel.lineBreakMode = to_ns_line_break_mode(lbm);
                        btn.titleLabel.numberOfLines = (lbm == core::line_break_mode::word_wrap ||
                                                        lbm == core::line_break_mode::character_wrap)
                                                           ? 0
                                                           : 1;
                    }
                    if (color_dirty && kind_ != core::control_kind::image_button)
                    {
                        const auto tc = owner.get<gfx::color>(core::prop_id::text_color);
                        if (tc.a > 0.0F)
                        {
                            UIColor* const col = to_ui_color(tc);
                            [btn setTitleColor:col forState:UIControlStateNormal];
                            [btn setTitleColor:col forState:UIControlStateHighlighted];
                            [btn setTitleColor:[col colorWithAlphaComponent:0.35] forState:UIControlStateDisabled];
                            btn.tintColor = col;
                        }
                    }
                    if (font_dirty && btn.titleLabel != nil)
                    {
                        btn.titleLabel.font = font;
                    }
                    if ((text_dirty || color_dirty || font_dirty) && kind_ != core::control_kind::image_button)
                    {
                        const double kern = owner.get<double>(core::prop_id::character_spacing);
                        if (std::abs(kern) > 1e-6)
                        {
                            const auto tc = owner.get<gfx::color>(core::prop_id::text_color);
                            UIColor* const col =
                                tc.a > 0.0F ? to_ui_color(tc)
                                            : (btn.tintColor != nil ? btn.tintColor : [UIColor systemBlueColor]);
                            NSDictionary* const attrs = @{
                                NSFontAttributeName : font != nil ? font : [UIFont systemFontOfSize:14.0],
                                NSForegroundColorAttributeName : col,
                                NSKernAttributeName : @(kern),
                            };
                            NSAttributedString* const attr =
                                [[NSAttributedString alloc] initWithString:to_ns_string_checked(owner.text())
                                                                attributes:attrs];
                            [btn setAttributedTitle:attr forState:UIControlStateNormal];
                        }
                        else
                        {
                            [btn setAttributedTitle:nil forState:UIControlStateNormal];
                            [btn setTitle:to_ns_string_checked(owner.text()) forState:UIControlStateNormal];
                        }
                    }
                    if (dirty_mask.test(core::prop_id::source) || dirty_mask.test(core::prop_id::image_source_prop))
                    {
                        const auto& sp = (kind_ == core::control_kind::image_button)
                                             ? owner.get<core::image_source_spec>(core::prop_id::source)
                                             : owner.get<core::image_source_spec>(core::prop_id::image_source_prop);
                        UIImage* const img = load_natui_image(context_, sp);
                        UIImage* const orig =
                            (img != nil) ? [img imageWithRenderingMode:UIImageRenderingModeAlwaysOriginal] : nil;
                        [btn setImage:orig forState:UIControlStateNormal];
                        apply_button_content_edge_insets(btn, owner);
                        [btn layoutIfNeeded];
                    }
                    if (dirty_mask.test(core::prop_id::aspect) && btn.imageView != nil)
                    {
                        btn.imageView.contentMode =
                            to_ui_content_mode(owner.get<core::image_aspect>(core::prop_id::aspect));
                    }
                }
                else if (UITextField* const tf =
                             [view_ isKindOfClass:[UITextField class]] ? static_cast<UITextField*>(view_) : nil)
                {
                    if (kind_ == core::control_kind::picker)
                    {
                        if (dirty_mask.test(core::prop_id::items) || dirty_mask.test(core::prop_id::selected_index) ||
                            dirty_mask.test(core::prop_id::title) || dirty_mask.test(core::prop_id::title_color) ||
                            color_dirty || font_dirty)
                        {
                            const auto& items = owner.get<core::string_list>(core::prop_id::items);
                            const auto sidx = owner.get<std::int32_t>(core::prop_id::selected_index);
                            if (sidx >= 0 && static_cast<std::size_t>(sidx) < items.size())
                            {
                                tf.text = to_ns_string_checked(items[static_cast<std::size_t>(sidx)]);
                            }
                            else
                            {
                                tf.text = @"";
                            }
                            const auto& ttl = owner.get<std::string>(core::prop_id::title);
                            if (ttl.empty())
                            {
                                tf.attributedPlaceholder = nil;
                            }
                            else
                            {
                                const auto tc = owner.get<gfx::color>(core::prop_id::title_color);
                                UIColor* const ph_col =
                                    tc.a > 0.0F ? to_ui_color(tc)
                                                : resolve_placeholder_color(context_);
                                tf.attributedPlaceholder = [[NSAttributedString alloc]
                                    initWithString:to_ns_string_checked(ttl)
                                        attributes:@{
                                            NSForegroundColorAttributeName : ph_col,
                                            NSFontAttributeName : font != nil ? font : [UIFont systemFontOfSize:14.0],
                                        }];
                            }
                            const auto tx_c = owner.get<gfx::color>(core::prop_id::text_color);
                            tf.textColor =
                                tx_c.a > 0.0F ? to_ui_color(tx_c) : resolve_system_color([UIColor labelColor], context_);
                            tf.font = font;
                        }
                    }
#if !TARGET_OS_MACCATALYST
                    else if (kind_ == core::control_kind::date_picker || kind_ == core::control_kind::time_picker)
                    {
                        const bool date_dirty =
                            dirty_mask.test(core::prop_id::date_text) || dirty_mask.test(core::prop_id::minimum_date) ||
                            dirty_mask.test(core::prop_id::maximum_date) || dirty_mask.test(core::prop_id::time_text) ||
                            dirty_mask.test(core::prop_id::format);
                        if (date_dirty || color_dirty || font_dirty || align_dirty ||
                            dirty_mask.test(core::prop_id::character_spacing) || tf.text.length == 0)
                        {
                            NSString* formatted = @"";
                            const auto& fmt_sv = owner.get<std::string>(core::prop_id::format);
                            if (kind_ == core::control_kind::date_picker)
                            {
                                NSDate* const min_d =
                                    try_parse_date_sv(owner.get<std::string>(core::prop_id::minimum_date));
                                NSDate* const max_d =
                                    try_parse_date_sv(owner.get<std::string>(core::prop_id::maximum_date));
                                NSDate* target_d = try_parse_date_sv(owner.get<std::string>(core::prop_id::date_text));
                                if (target_d == nil)
                                {
                                    target_d = [NSDate date];
                                }
                                if (min_d != nil && [target_d compare:min_d] == NSOrderedAscending)
                                {
                                    target_d = min_d;
                                }
                                if (max_d != nil && [target_d compare:max_d] == NSOrderedDescending)
                                {
                                    target_d = max_d;
                                }
                                formatted = format_maui_date(target_d, fmt_sv);
                            }
                            else
                            {
                                NSDate* target_t = try_parse_time_sv(owner.get<std::string>(core::prop_id::time_text));
                                if (target_t == nil)
                                {
                                    target_t = try_parse_time_sv("00:00:00");
                                }
                                formatted = format_maui_time(target_t, fmt_sv);
                            }

                            const auto tc = owner.get<gfx::color>(core::prop_id::text_color);
                            UIColor* const tcol =
                                tc.a > 0.0F ? to_ui_color(tc) : resolve_system_color([UIColor labelColor], context_);
                            const NSTextAlignment ha = to_ns_text_alignment(
                                owner.get<core::text_alignment>(core::prop_id::horizontal_text_alignment));
                            tf.textAlignment = ha;
                            const double kern = owner.get<double>(core::prop_id::character_spacing);
                            if (std::abs(kern) > 1e-6 && formatted.length > 0)
                            {
                                tf.attributedText = [[NSAttributedString alloc]
                                    initWithString:formatted
                                        attributes:@{
                                            NSFontAttributeName : font != nil ? font : [UIFont systemFontOfSize:14.0],
                                            NSForegroundColorAttributeName : tcol,
                                            NSKernAttributeName : @(kern),
                                        }];
                            }
                            else
                            {
                                tf.attributedText = nil;
                                tf.text = formatted;
                                tf.font = font != nil ? font : [UIFont systemFontOfSize:14.0];
                                tf.textColor = tcol;
                            }
                        }
                    }
#endif
                    else
                    {
                        if (text_dirty)
                        {
                            NSString* const desired = to_ns_string_checked(owner.text());
                            if (tf.text == nil || ![tf.text isEqualToString:desired])
                            {
                                tf.text = desired;
                            }
                        }
                        if (dirty_mask.test(core::prop_id::placeholder) ||
                            dirty_mask.test(core::prop_id::placeholder_color) || color_dirty || font_dirty)
                        {
                            const auto& ph = owner.get<std::string>(core::prop_id::placeholder);
                            if (ph.empty())
                            {
                                tf.attributedPlaceholder = nil;
                                tf.placeholder = nil;
                            }
                            else
                            {
                                const auto pc = owner.get<gfx::color>(core::prop_id::placeholder_color);
                                UIColor* const ph_col =
                                    owner.is_prop_set(core::prop_id::placeholder_color)
                                        ? to_ui_color(pc)
                                        : resolve_placeholder_color(context_);
                                tf.attributedPlaceholder = [[NSAttributedString alloc]
                                    initWithString:to_ns_string_checked(ph)
                                        attributes:@{
                                            NSForegroundColorAttributeName : ph_col,
                                            NSFontAttributeName : font != nil ? font : [UIFont systemFontOfSize:14.0],
                                        }];
                            }
                        }
                        if (dirty_mask.test(core::prop_id::is_password))
                        {
                            tf.secureTextEntry = owner.get<bool>(core::prop_id::is_password) ? YES : NO;
                        }
                        if (color_dirty)
                        {
                            const auto tc = owner.get<gfx::color>(core::prop_id::text_color);
                            tf.textColor =
                                tc.a > 0.0F ? to_ui_color(tc) : resolve_system_color([UIColor labelColor], context_);
                        }
                        if (font_dirty)
                        {
                            tf.font = font;
                        }
                        if (align_dirty)
                        {
                            tf.textAlignment = to_ns_text_alignment(
                                owner.get<core::text_alignment>(core::prop_id::horizontal_text_alignment));
                        }
                    }
                }
                else if (UISlider* const sl =
                             [view_ isKindOfClass:[UISlider class]] ? static_cast<UISlider*>(view_) : nil)
                {
                    if (dirty_mask.test(core::prop_id::minimum) || dirty_mask.test(core::prop_id::maximum) ||
                        dirty_mask.test(core::prop_id::value))
                    {
                        const double mn = owner.get<double>(core::prop_id::minimum);
                        const double mx = std::max(mn, owner.get<double>(core::prop_id::maximum));
                        sl.minimumValue = static_cast<float>(mn);
                        sl.maximumValue = static_cast<float>(mx);
                        sl.value = static_cast<float>(std::clamp(owner.get<double>(core::prop_id::value), mn, mx));
                    }
                    if (dirty_mask.test(core::prop_id::minimum_track_color))
                    {
                        const auto c = owner.get<gfx::color>(core::prop_id::minimum_track_color);
                        if ([sl isKindOfClass:[NatuiSlider class]])
                        {
                            static_cast<NatuiSlider*>(sl).hasCustomMinTrack = (c.a > 0.0F) ? YES : NO;
                        }
                        sl.minimumTrackTintColor = c.a > 0.0F
                                                       ? to_ui_color(c)
                                                       : resolve_system_color([UIColor systemBlueColor], context_);
                    }
                    if (dirty_mask.test(core::prop_id::maximum_track_color))
                    {
                        const bool is_dark = (context_ != nullptr && context_->dark_theme);
                        const auto c = owner.get<gfx::color>(core::prop_id::maximum_track_color);
                        if ([sl isKindOfClass:[NatuiSlider class]])
                        {
                            static_cast<NatuiSlider*>(sl).hasCustomMaxTrack = (c.a > 0.0F) ? YES : NO;
                        }
                        if (c.a > 0.0F)
                        {
                            sl.maximumTrackTintColor = to_ui_color(c);
                        }
                        else if (is_dark)
                        {
#if TARGET_OS_MACCATALYST
                            sl.maximumTrackTintColor = [UIColor colorWithWhite:1.0 alpha:0.102];
#else
                            sl.maximumTrackTintColor = [UIColor colorWithWhite:1.0 alpha:(25.0 / 255.0)];
#endif
                        }
                        else
                        {
#if TARGET_OS_MACCATALYST
                            sl.maximumTrackTintColor = [UIColor colorWithWhite:0.0 alpha:0.102];
#else
                            sl.maximumTrackTintColor = [UIColor colorWithWhite:0.0 alpha:(25.0 / 255.0)];
#endif
                        }
                    }
                    if (dirty_mask.test(core::prop_id::thumb_color) || dirty_mask.test(core::prop_id::is_enabled))
                    {
                        const bool is_dark = (context_ != nullptr && context_->dark_theme);
                        const auto c = owner.get<gfx::color>(core::prop_id::thumb_color);
                        UIColor* const tc = c.a > 0.0F ? to_ui_color(c) : nil;
                        if ([sl isKindOfClass:[NatuiSlider class]])
                        {
                            static_cast<NatuiSlider*>(sl).natuiThumbColor = tc;
                        }
                        sl.thumbTintColor = tc;
                        [sl setThumbImage:make_slider_pill_thumb(tc, is_dark, true) forState:UIControlStateNormal];
                        [sl setThumbImage:make_slider_pill_thumb(tc, is_dark, false) forState:UIControlStateDisabled];
                    }
                }
                else if (UISwitch* const sw =
                             [view_ isKindOfClass:[UISwitch class]] ? static_cast<UISwitch*>(view_) : nil)
                {
                    if (dirty_mask.test(core::prop_id::is_toggled))
                    {
                        [sw setOn:(owner.get<bool>(core::prop_id::is_toggled) ? YES : NO) animated:NO];
                    }
                    if (dirty_mask.test(core::prop_id::on_color))
                    {
                        const auto c = owner.get<gfx::color>(core::prop_id::on_color);
                        sw.onTintColor = c.a > 0.0F ? to_ui_color(c) : nil;
                    }
                    if (dirty_mask.test(core::prop_id::thumb_color))
                    {
                        const auto c = owner.get<gfx::color>(core::prop_id::thumb_color);
                        sw.thumbTintColor = c.a > 0.0F ? to_ui_color(c) : nil;
                    }
                }
                else if (NatuiCheckBox* const cb =
                             [view_ isKindOfClass:[NatuiCheckBox class]] ? static_cast<NatuiCheckBox*>(view_) : nil)
                {
                    if (dirty_mask.test(core::prop_id::is_checked))
                    {
                        cb.checked = owner.get<bool>(core::prop_id::is_checked) ? YES : NO;
                        [cb updateDisplay];
                    }
                    if (dirty_mask.test(core::prop_id::color))
                    {
                        const auto c = owner.get<gfx::color>(core::prop_id::color);
                        cb.boxColor = c.a > 0.0F ? to_ui_color(c) : nil;
                        [cb updateDisplay];
                    }
                }
                else if (NatuiRadioButton* const rb = [view_ isKindOfClass:[NatuiRadioButton class]]
                                                          ? static_cast<NatuiRadioButton*>(view_)
                                                          : nil)
                {
                    rb.hasCustomChildren = !owner.children().empty() ? YES : NO;
                    if (dirty_mask.test(core::prop_id::is_checked))
                    {
                        rb.checked = owner.get<bool>(core::prop_id::is_checked) ? YES : NO;
                        [rb setNeedsDisplay];
                    }
                    if (color_dirty)
                    {
                        const auto tc = owner.get<gfx::color>(core::prop_id::text_color);
                        rb.textLabel.textColor =
                            tc.a > 0.0F ? to_ui_color(tc) : resolve_system_color([UIColor labelColor], context_);
                    }
                    if (font_dirty)
                    {
                        rb.textLabel.font = font;
                    }
                    if (dirty_mask.test(core::prop_id::content_text) ||
                        dirty_mask.test(core::prop_id::character_spacing) || color_dirty || font_dirty)
                    {
                        const std::string& ctxt = owner.get<std::string>(core::prop_id::content_text);
                        const double kern = owner.get<double>(core::prop_id::character_spacing);
                        if (std::abs(kern) > 1e-6)
                        {
                            UIColor* const col = rb.textLabel.textColor != nil
                                                     ? rb.textLabel.textColor
                                                     : resolve_system_color([UIColor labelColor], context_);
                            NSDictionary* const attrs = @{
                                NSFontAttributeName : font != nil ? font : [UIFont systemFontOfSize:14.0],
                                NSForegroundColorAttributeName : col,
                                NSKernAttributeName : @(kern),
                            };
                            rb.textLabel.attributedText =
                                [[NSAttributedString alloc] initWithString:to_ns_string_checked(ctxt) attributes:attrs];
                        }
                        else
                        {
                            rb.textLabel.attributedText = nil;
                            rb.textLabel.text = to_ns_string_checked(ctxt);
                        }
                    }
                }
                else if (UIStepper* const st =
                             [view_ isKindOfClass:[NatuiStepperView class]]
                                 ? static_cast<NatuiStepperView*>(view_).stepper
                                 : ([view_ isKindOfClass:[UIStepper class]] ? static_cast<UIStepper*>(view_) : nil))
                {
                    if (dirty_mask.test(core::prop_id::minimum) || dirty_mask.test(core::prop_id::maximum) ||
                        dirty_mask.test(core::prop_id::increment) || dirty_mask.test(core::prop_id::value))
                    {
                        const double mn = owner.get<double>(core::prop_id::minimum);
                        const double mx = std::max(mn, owner.get<double>(core::prop_id::maximum));
                        st.minimumValue = mn;
                        st.maximumValue = mx;
                        st.stepValue = std::max(1e-6, owner.get<double>(core::prop_id::increment));
                        st.value = std::clamp(owner.get<double>(core::prop_id::value), mn, mx);
#if TARGET_OS_MACCATALYST
                        if ([view_ isKindOfClass:[NatuiStepperView class]])
                        {
                            [view_ setNeedsDisplay];
                        }
#endif
                    }
                }
                else if (UIProgressView* const pv =
                             [view_ isKindOfClass:[UIProgressView class]] ? static_cast<UIProgressView*>(view_) : nil)
                {
                    if (dirty_mask.test(core::prop_id::progress))
                    {
                        pv.progress = static_cast<float>(std::clamp(owner.get<double>(core::prop_id::progress), 0.0, 1.0));
                    }
                    if (dirty_mask.test(core::prop_id::progress_color))
                    {
                        const auto c = owner.get<gfx::color>(core::prop_id::progress_color);
                        pv.progressTintColor = c.a > 0.0F ? to_ui_color(c) : nil;
                    }
                }
                else if (UIActivityIndicatorView* const ai =
                             [view_ isKindOfClass:[UIActivityIndicatorView class]]
                                 ? static_cast<UIActivityIndicatorView*>(view_)
                                 : nil)
                {
                    if (dirty_mask.test(core::prop_id::is_running))
                    {
                        if (owner.get<bool>(core::prop_id::is_running))
                        {
                            [ai startAnimating];
                        }
                        else
                        {
                            [ai stopAnimating];
                        }
                    }
                    if (dirty_mask.test(core::prop_id::color))
                    {
                        const auto c = owner.get<gfx::color>(core::prop_id::color);
                        ai.color =
                            c.a > 0.0F ? to_ui_color(c) : resolve_system_color([UIColor secondaryLabelColor], context_);
                    }
                }
                else if (NatuiEditor* const ed =
                             [view_ isKindOfClass:[NatuiEditor class]] ? static_cast<NatuiEditor*>(view_) : nil)
                {
                    if (align_dirty)
                    {
                        const NSTextAlignment ha = to_ns_text_alignment(
                            owner.get<core::text_alignment>(core::prop_id::horizontal_text_alignment));
                        ed.textAlignment = ha;
                        ed.placeholderLabel.textAlignment = ha;
                        if (owner.is_prop_set(core::prop_id::vertical_text_alignment))
                        {
                            const auto va = owner.get<core::text_alignment>(core::prop_id::vertical_text_alignment);
                            ed.verticalAlignment = (va == core::text_alignment::start)
                                                       ? 0
                                                       : (va == core::text_alignment::end ? 2 : 1);
                        }
                        else
                        {
                            ed.verticalAlignment = 0;
                        }
                    }
                    const double kern = owner.get<double>(core::prop_id::character_spacing);
                    if (text_dirty || color_dirty || font_dirty || align_dirty)
                    {
                        const auto tc = owner.get<gfx::color>(core::prop_id::text_color);
                        UIColor* const text_col =
                            tc.a > 0.0F ? to_ui_color(tc) : resolve_system_color([UIColor labelColor], context_);
                        const std::string_view txt = owner.text();
                        if (std::abs(kern) > 1e-6 && !txt.empty())
                        {
                            NSMutableParagraphStyle* const pstyle = [[NSMutableParagraphStyle alloc] init];
                            pstyle.alignment = ed.textAlignment;
                            ed.attributedText = [[NSAttributedString alloc]
                                initWithString:to_ns_string_checked(txt)
                                    attributes:@{
                                        NSFontAttributeName : font != nil ? font : [UIFont systemFontOfSize:14.0],
                                        NSForegroundColorAttributeName : text_col,
                                        NSKernAttributeName : @(kern),
                                        NSParagraphStyleAttributeName : pstyle,
                                    }];
                        }
                        else
                        {
                            ed.attributedText = nil;
                            ed.text = to_ns_string_checked(txt);
                            ed.font = font != nil ? font : [UIFont systemFontOfSize:14.0];
                            ed.textColor = text_col;
                        }
                        ed.placeholderLabel.hidden = txt.empty() ? NO : YES;
                    }
                    if (dirty_mask.test(core::prop_id::placeholder) ||
                        dirty_mask.test(core::prop_id::placeholder_color) || font_dirty || text_dirty || align_dirty)
                    {
                        const auto& ph = owner.get<std::string>(core::prop_id::placeholder);
                        const auto pc = owner.get<gfx::color>(core::prop_id::placeholder_color);
                        UIColor* const ph_col =
                            owner.is_prop_set(core::prop_id::placeholder_color)
                                ? to_ui_color(pc)
                                : resolve_placeholder_color(context_);
                        UIFont* const ph_font = font != nil ? font : [UIFont systemFontOfSize:14.0];
                        if (std::abs(kern) > 1e-6 && !ph.empty())
                        {
                            NSMutableParagraphStyle* const pstyle = [[NSMutableParagraphStyle alloc] init];
                            pstyle.alignment = ed.textAlignment;
                            ed.placeholderLabel.attributedText = [[NSAttributedString alloc]
                                initWithString:to_ns_string_checked(ph)
                                    attributes:@{
                                        NSFontAttributeName : ph_font,
                                        NSForegroundColorAttributeName : ph_col,
                                        NSKernAttributeName : @(kern),
                                        NSParagraphStyleAttributeName : pstyle,
                                    }];
                        }
                        else
                        {
                            ed.placeholderLabel.attributedText = nil;
                            ed.placeholderLabel.text = to_ns_string_checked(ph);
                            ed.placeholderLabel.textColor = ph_col;
                            ed.placeholderLabel.font = ph_font;
                        }
                    }
                    if (dirty_mask.test(core::prop_id::is_read_only))
                    {
                        ed.editable = owner.get<bool>(core::prop_id::is_read_only) ? NO : YES;
                    }
                    [ed setNeedsLayout];
                }
                else if (UISearchBar* const sb =
                             [view_ isKindOfClass:[UISearchBar class]] ? static_cast<UISearchBar*>(view_) : nil)
                {
                    if (text_dirty)
                    {
                        sb.text = to_ns_string_checked(owner.text());
#if !TARGET_OS_MACCATALYST
                        sb.showsCancelButton = !owner.text().empty() ? YES : NO;
#endif
                    }
                    if (dirty_mask.test(core::prop_id::placeholder) ||
                        dirty_mask.test(core::prop_id::placeholder_color) || font_dirty)
                    {
                        const auto& ph = owner.get<std::string>(core::prop_id::placeholder);
                        if (ph.empty())
                        {
                            sb.searchTextField.attributedPlaceholder = nil;
                            sb.placeholder = nil;
                        }
                        else if (owner.is_prop_set(core::prop_id::placeholder_color))
                        {
                            const auto pc = owner.get<gfx::color>(core::prop_id::placeholder_color);
                            UIColor* const ph_col =
                                pc.a > 0.0F ? to_ui_color(pc)
                                            : resolve_system_color([UIColor placeholderTextColor], context_);
                            sb.searchTextField.attributedPlaceholder = [[NSAttributedString alloc]
                                initWithString:to_ns_string_checked(ph)
                                    attributes:@{
                                        NSForegroundColorAttributeName : ph_col,
                                        NSFontAttributeName : font != nil ? font : [UIFont systemFontOfSize:14.0],
                                    }];
                        }
                        else
                        {
                            UIColor* const ph_col =
                                resolve_system_color([UIColor placeholderTextColor], context_);
                            sb.searchTextField.attributedPlaceholder = [[NSAttributedString alloc]
                                initWithString:to_ns_string_checked(ph)
                                    attributes:@{
                                        NSForegroundColorAttributeName : ph_col,
                                        NSFontAttributeName : font != nil ? font : [UIFont systemFontOfSize:14.0],
                                    }];
                        }
                    }
                    if (dirty_mask.test(core::prop_id::cancel_button_color) || text_dirty)
                    {
                        const auto cc = owner.get<gfx::color>(core::prop_id::cancel_button_color);
                        UIColor* const cancel_col = cc.a > 0.0F ? to_ui_color(cc) : nil;
                        search_cancel_col_ = cancel_col;
#if TARGET_OS_MACCATALYST
                        sb.tintColor = cancel_col;
                        if (cancel_col != nil && sb.showsCancelButton != NO)
                        {
                            std::vector<UIView*> stack;
                            stack.push_back(sb);
                            while (!stack.empty())
                            {
                                UIView* const cur = stack.back();
                                stack.pop_back();
                                for (UIView* sub in cur.subviews)
                                {
                                    if (sub == sb.searchTextField)
                                    {
                                        continue;
                                    }
                                    if ([sub isKindOfClass:[UIButton class]])
                                    {
                                        UIButton* const cbtn = static_cast<UIButton*>(sub);
                                        [cbtn setTitleColor:cancel_col forState:UIControlStateNormal];
                                        [cbtn setTitleColor:cancel_col forState:UIControlStateHighlighted];
                                        [cbtn setTitleColor:cancel_col forState:UIControlStateDisabled];
                                        cbtn.tintColor = cancel_col;
                                    }
                                    else
                                    {
                                        stack.push_back(sub);
                                    }
                                }
                            }
                        }
#else
                        if (@available(iOS 26.0, *))
                        {
                        }
                        else
                        {
                            sb.tintColor = cancel_col;
                        }
                        style_ios_search_cancel_button(sb, search_cancel_col_);
#endif
                    }
                    if (color_dirty)
                    {
                        const auto tc = owner.get<gfx::color>(core::prop_id::text_color);
                        sb.searchTextField.textColor =
                            tc.a > 0.0F ? to_ui_color(tc) : resolve_system_color([UIColor labelColor], context_);
                    }
                    if (font_dirty)
                    {
                        sb.searchTextField.font = font;
                    }
                    if (align_dirty || text_dirty)
                    {
                        sb.searchTextField.textAlignment = to_ns_text_alignment(
                            owner.get<core::text_alignment>(core::prop_id::horizontal_text_alignment));
                    }
                    apply_search_bar_icon_tint(sb);
                }
                else if (UIDatePicker* const dp =
                             [view_ isKindOfClass:[UIDatePicker class]] ? static_cast<UIDatePicker*>(view_) : nil)
                {
                    if (kind_ == core::control_kind::date_picker)
                    {
                        NSDate* const min_d = try_parse_date_sv(owner.get<std::string>(core::prop_id::minimum_date));
                        NSDate* const max_d = try_parse_date_sv(owner.get<std::string>(core::prop_id::maximum_date));
                        dp.minimumDate = min_d;
                        dp.maximumDate = max_d;
                        NSDate* target_d = try_parse_date_sv(owner.get<std::string>(core::prop_id::date_text));
                        if (target_d == nil)
                        {
                            target_d = [NSDate date];
                        }
                        if (min_d != nil && [target_d compare:min_d] == NSOrderedAscending)
                        {
                            target_d = min_d;
                        }
                        if (max_d != nil && [target_d compare:max_d] == NSOrderedDescending)
                        {
                            target_d = max_d;
                        }
                        dp.date = target_d;
                    }
                    else
                    {
                        NSDate* t = try_parse_time_sv(owner.get<std::string>(core::prop_id::time_text));
                        if (t == nil)
                        {
                            t = try_parse_time_sv("00:00:00");
                        }
                        if (t != nil)
                        {
                            dp.date = t;
                        }
                    }
                }
                else if (UIImageView* const iv =
                             [view_ isKindOfClass:[UIImageView class]] ? static_cast<UIImageView*>(view_) : nil)
                {
                    if (dirty_mask.test(core::prop_id::source))
                    {
                        orig_image_ = load_natui_image(context_, owner.get<core::image_source_spec>(core::prop_id::source));
                        iv.image = orig_image_;
                    }
                    if (dirty_mask.test(core::prop_id::aspect))
                    {
                        const UIViewContentMode mode =
                            to_ui_content_mode(owner.get<core::image_aspect>(core::prop_id::aspect));
                        iv.contentMode = mode;
                        iv.clipsToBounds =
                            (mode == UIViewContentModeScaleAspectFill || mode == UIViewContentModeCenter) ? YES : NO;
                    }
                    if (dirty_mask.test(core::prop_id::source) || dirty_mask.test(core::prop_id::aspect) ||
                        dirty_mask.test(core::prop_id::clip))
                    {
                        update_layer_geometry();
                    }
                }
                else if (NatuiShapeView* const sv = [view_ isKindOfClass:[NatuiShapeView class]]
                                                        ? static_cast<NatuiShapeView*>(view_)
                                                        : nil)
                {
                    if (dirty_mask.test(core::prop_id::fill))
                    {
                        [sv setFillPaint:owner.get<gfx::paint>(core::prop_id::fill)];
                    }
                    if (dirty_mask.test(core::prop_id::stroke))
                    {
                        [sv setStrokePaint:owner.get<gfx::paint>(core::prop_id::stroke)];
                    }
                    if (dirty_mask.test(core::prop_id::stroke_thickness))
                    {
                        sv.strokeThickness =
                            static_cast<CGFloat>(std::max(0.0, owner.get<double>(core::prop_id::stroke_thickness)));
                    }
                    if (dirty_mask.test(core::prop_id::stroke_dash_array))
                    {
                        const auto& dashes = owner.get<core::double_list>(core::prop_id::stroke_dash_array);
                        NSMutableArray<NSNumber*>* const arr = [NSMutableArray arrayWithCapacity:dashes.size()];
                        for (const double d : dashes)
                        {
                            [arr addObject:@(std::max(0.0, d))];
                        }
                        sv.strokeDashArray = arr;
                    }
                    if (dirty_mask.test(core::prop_id::stroke_dash_offset))
                    {
                        sv.strokeDashOffset = static_cast<CGFloat>(owner.get<double>(core::prop_id::stroke_dash_offset));
                    }
                    if (dirty_mask.test(core::prop_id::stroke_line_join))
                    {
                        sv.strokeLineJoin = natui_uikit_detail::to_cg_line_join(
                            owner.get<core::pen_line_join>(core::prop_id::stroke_line_join));
                    }
                    if (dirty_mask.test(core::prop_id::stroke_line_cap))
                    {
                        sv.strokeLineCap = natui_uikit_detail::to_cg_line_cap(
                            owner.get<core::pen_line_cap>(core::prop_id::stroke_line_cap));
                    }
                    if (dirty_mask.test(core::prop_id::fill_rule_prop))
                    {
                        sv.fillRule = owner.get<core::fill_rule>(core::prop_id::fill_rule_prop);
                    }
                    if (dirty_mask.test(core::prop_id::shape_aspect))
                    {
                        sv.shapeAspect = owner.get<core::stretch_mode>(core::prop_id::shape_aspect);
                    }
                    if (dirty_mask.test(core::prop_id::radius_x) || dirty_mask.test(core::prop_id::radius_y))
                    {
                        sv.radiusX = static_cast<CGFloat>(std::max(0.0, owner.get<double>(core::prop_id::radius_x)));
                        sv.radiusY = static_cast<CGFloat>(std::max(0.0, owner.get<double>(core::prop_id::radius_y)));
                    }
                    if (dirty_mask.test(core::prop_id::x1) || dirty_mask.test(core::prop_id::y1) ||
                        dirty_mask.test(core::prop_id::x2) || dirty_mask.test(core::prop_id::y2))
                    {
                        sv.lineStart = CGPointMake(static_cast<CGFloat>(owner.get<double>(core::prop_id::x1)),
                                                   static_cast<CGFloat>(owner.get<double>(core::prop_id::y1)));
                        sv.lineEnd = CGPointMake(static_cast<CGFloat>(owner.get<double>(core::prop_id::x2)),
                                                 static_cast<CGFloat>(owner.get<double>(core::prop_id::y2)));
                    }
                    if (dirty_mask.test(core::prop_id::points))
                    {
                        [sv setPointList:owner.get<core::point_list>(core::prop_id::points)];
                    }
                    if (dirty_mask.test(core::prop_id::path_data))
                    {
                        [sv setSvgPathData:owner.get<std::string>(core::prop_id::path_data)];
                    }
                    if (dirty_mask.test(core::prop_id::path_render_rotation))
                    {
                        sv.pathRenderRotation = owner.get<double>(core::prop_id::path_render_rotation);
                    }
                    [sv setNeedsDisplay];
                }
                else if (NatuiIndicatorView* const ind = [view_ isKindOfClass:[NatuiIndicatorView class]]
                                                             ? static_cast<NatuiIndicatorView*>(view_)
                                                             : nil)
                {
                    if (dirty_mask.test(core::prop_id::count_prop))
                    {
                        ind.count = static_cast<NSInteger>(owner.get<std::int32_t>(core::prop_id::count_prop));
                    }
                    if (dirty_mask.test(core::prop_id::position))
                    {
                        ind.position = static_cast<NSInteger>(owner.get<std::int32_t>(core::prop_id::position));
                    }
                    if (dirty_mask.test(core::prop_id::indicator_size))
                    {
                        ind.indicatorSize =
                            static_cast<CGFloat>(owner.get<double>(core::prop_id::indicator_size));
                    }
                    if (dirty_mask.test(core::prop_id::maximum_visible))
                    {
                        ind.maximumVisible =
                            static_cast<NSInteger>(owner.get<std::int32_t>(core::prop_id::maximum_visible));
                    }
                    if (dirty_mask.test(core::prop_id::hide_single))
                    {
                        ind.hideSingle = owner.get<bool>(core::prop_id::hide_single) ? YES : NO;
                    }
                    if (dirty_mask.test(core::prop_id::indicators_shape))
                    {
                        ind.isSquare =
                            (owner.get<core::indicator_shape>(core::prop_id::indicators_shape) ==
                             core::indicator_shape::square)
                                ? YES
                                : NO;
                    }
                    if (dirty_mask.test(core::prop_id::indicator_color))
                    {
                        const auto c = owner.get<gfx::color>(core::prop_id::indicator_color);
                        ind.indicatorColor =
                            owner.is_prop_set(core::prop_id::indicator_color) ? to_ui_color(c) : nil;
                    }
                    if (dirty_mask.test(core::prop_id::selected_indicator_color))
                    {
                        const auto c = owner.get<gfx::color>(core::prop_id::selected_indicator_color);
                        ind.selectedIndicatorColor =
                            owner.is_prop_set(core::prop_id::selected_indicator_color) ? to_ui_color(c) : nil;
                    }
                    [ind syncIndicatorState];
                    [ind layoutIfNeeded];
                }
                else if (WKWebView* const wv =
                             [view_ isKindOfClass:[WKWebView class]] ? static_cast<WKWebView*>(view_) : nil)
                {
                    if (dirty_mask.test(core::prop_id::source) || dirty_mask.test(core::prop_id::hybrid_root))
                    {
                        if (kind_ == core::control_kind::hybrid_web_view)
                        {
                            if (context_ != nullptr && !context_->asset_root.empty())
                            {
                                const std::string& hr = owner.get<std::string>(core::prop_id::hybrid_root);
                                if (!hr.empty())
                                {
                                    const std::string rel = hr + "/index.html";
                                    std::error_code ec;
                                    const std::filesystem::path raw_root =
                                        std::filesystem::weakly_canonical(context_->asset_root + "/Raw", ec);
                                    const std::filesystem::path target =
                                        std::filesystem::weakly_canonical(raw_root / rel, ec);
                                    if (!ec && std::filesystem::is_regular_file(target, ec) &&
                                        target.string().starts_with(raw_root.string() + "/") &&
                                        target.string() != last_web_source_)
                                    {
                                        last_web_source_ = target.string();
                                        load_local_webview_file(wv, webDelegate_, raw_root, target);
                                    }
                                }
                            }
                        }
                        else
                        {
                            const auto& sp = owner.get<core::image_source_spec>(core::prop_id::source);
                            if (starts_with_ascii_ci(sp.source, "http://") ||
                                starts_with_ascii_ci(sp.source, "https://"))
                            {
                                NSString* const urlStr = to_ns_string_checked(sp.source);
                                NSURL* const reqUrl = (urlStr.length > 0) ? [NSURL URLWithString:urlStr] : nil;
                                NSString* const reqScheme = reqUrl != nil ? reqUrl.scheme.lowercaseString : nil;
                                if (reqUrl != nil && reqScheme != nil &&
                                    ([reqScheme isEqualToString:@"http"] || [reqScheme isEqualToString:@"https"]) &&
                                    reqUrl.host != nil && reqUrl.host.length > 0 && sp.source != last_web_source_)
                                {
                                    last_web_source_ = sp.source;
                                    if (webDelegate_ != nil)
                                    {
                                        webDelegate_.loadPending = YES;
                                        webDelegate_.loadFinished = NO;
                                    }
                                    const bool dark_theme_web = (context_ != nullptr && context_->dark_theme);
#if TARGET_OS_MACCATALYST
                                    apply_catalyst_ns_appearance(dark_theme_web);
                                    apply_catalyst_view_ns_appearance(wv, dark_theme_web);
#endif
                                    UITraitCollection* const web_traits = [UITraitCollection
                                        traitCollectionWithUserInterfaceStyle:dark_theme_web
                                                                                  ? UIUserInterfaceStyleDark
                                                                                  : UIUserInterfaceStyleLight];
                                    [web_traits performAsCurrentTraitCollection:^{
                                        [wv loadRequest:[NSURLRequest requestWithURL:reqUrl]];
                                    }];
                                }
                            }
                            else if (!sp.source.empty() && !sp.source.contains("://") &&
                                     !starts_with_ascii_ci(sp.source, "javascript:") &&
                                     context_ != nullptr && !context_->asset_root.empty())
                            {
                                std::error_code ec;
                                const std::filesystem::path raw_root =
                                    std::filesystem::weakly_canonical(context_->asset_root + "/Raw", ec);
                                const std::filesystem::path target =
                                    std::filesystem::weakly_canonical(raw_root / sp.source, ec);
                                if (!ec && std::filesystem::is_regular_file(target, ec) &&
                                    target.string().starts_with(raw_root.string() + "/") &&
                                    target.string() != last_web_source_)
                                {
                                    last_web_source_ = target.string();
                                    load_local_webview_file(wv, webDelegate_, raw_root, target);
                                }
                            }
                        }
                    }
                }
                else if (NatuiTableSectionView* const sec = [view_ isKindOfClass:[NatuiTableSectionView class]]
                                                                ? static_cast<NatuiTableSectionView*>(view_)
                                                                : nil)
                {
                    if (dirty_mask.test(core::prop_id::title))
                    {
                        sec.titleLabel.text = to_ns_string_checked(owner.get<std::string>(core::prop_id::title));
                        [sec setNeedsLayout];
                    }
                }
                else if (NatuiTableCellView* const cell = [view_ isKindOfClass:[NatuiTableCellView class]]
                                                             ? static_cast<NatuiTableCellView*>(view_)
                                                             : nil)
                {
                    if (kind_ == core::control_kind::text_cell)
                    {
                        if (text_dirty)
                        {
                            cell.primaryLabel.text = to_ns_string_checked(owner.text());
                        }
                        if (color_dirty)
                        {
                            const auto tc = owner.get<gfx::color>(core::prop_id::text_color);
                            cell.primaryLabel.textColor =
                                tc.a > 0.0F ? to_ui_color(tc) : resolve_system_color([UIColor labelColor], context_);
                        }
                        if (dirty_mask.test(core::prop_id::detail))
                        {
                            cell.detailLabel.text = to_ns_string_checked(owner.get<std::string>(core::prop_id::detail));
                        }
                    }
                    else if (kind_ == core::control_kind::entry_cell)
                    {
#if !TARGET_OS_MACCATALYST
                        cell.primaryLabel.textColor = [UIColor blackColor];
#endif
                        if (dirty_mask.test(core::prop_id::cell_label))
                        {
                            cell.primaryLabel.text =
                                to_ns_string_checked(owner.get<std::string>(core::prop_id::cell_label));
                        }
                        if (text_dirty)
                        {
                            cell.entryField.text = to_ns_string_checked(owner.text());
                        }
                        if (dirty_mask.test(core::prop_id::placeholder))
                        {
                            cell.entryField.placeholder =
                                to_ns_string_checked(owner.get<std::string>(core::prop_id::placeholder));
                        }
                    }
                    else if (kind_ == core::control_kind::switch_cell)
                    {
                        if (text_dirty)
                        {
                            cell.primaryLabel.text = to_ns_string_checked(owner.text());
                        }
                        if (dirty_mask.test(core::prop_id::is_on))
                        {
                            [cell.switchControl setOn:(owner.get<bool>(core::prop_id::is_on) ? YES : NO) animated:NO];
                        }
                        if (dirty_mask.test(core::prop_id::on_color))
                        {
                            const auto c = owner.get<gfx::color>(core::prop_id::on_color);
                            cell.switchControl.onTintColor = c.a > 0.0F ? to_ui_color(c) : nil;
                        }
                    }
                    [cell setNeedsLayout];
                }

                update_layer_geometry();
            }

            [[nodiscard]] gfx::size measure(double width_constraint, double height_constraint) override
            {
                if (view_ == nil)
                {
                    return {};
                }
                if (kind_ == core::control_kind::box_view)
                {
                    return {40.0, 40.0};
                }
                if (kind_ == core::control_kind::web_view || kind_ == core::control_kind::hybrid_web_view)
                {
                    return {300.0, 200.0};
                }
                const CGFloat cap_w =
                    std::isfinite(width_constraint) ? static_cast<CGFloat>(width_constraint) : CGFLOAT_MAX;
                const CGFloat cap_h =
                    std::isfinite(height_constraint) ? static_cast<CGFloat>(height_constraint) : CGFLOAT_MAX;
                if (UIImageView* const iv =
                        [view_ isKindOfClass:[UIImageView class]] ? static_cast<UIImageView*>(view_) : nil)
                {
                    UIImage* const img_ref = (orig_image_ != nil) ? orig_image_ : iv.image;
                    if (img_ref == nil)
                    {
                        return {0.0, 0.0};
                    }
                    const CGSize isz = img_ref.size;
                    double w = static_cast<double>(isz.width);
                    double h = static_cast<double>(isz.height);
                    if (w <= 0.0 || h <= 0.0)
                    {
                        return {0.0, 0.0};
                    }
                    const double scale_w = std::isfinite(width_constraint) ? (width_constraint / w) : 1.0;
                    const double scale_h = std::isfinite(height_constraint) ? (height_constraint / h) : 1.0;
                    const double s = std::min({1.0, scale_w, scale_h});
                    return {w * std::max(0.0, s), h * std::max(0.0, s)};
                }
#if !TARGET_OS_MACCATALYST
                if (kind_ == core::control_kind::search_bar &&
                    (!std::isfinite(width_constraint) || !std::isfinite(height_constraint)))
                {
                    UISearchBar* const sb = static_cast<UISearchBar*>(view_);
                    const CGRect prev_frame = sb.frame;
                    [sb sizeToFit];
                    const CGSize sb_fit = sb.bounds.size;
                    sb.frame = prev_frame;
                    const double measured_w =
                        std::isfinite(width_constraint)
                            ? std::min<double>(static_cast<double>(sb_fit.width), width_constraint)
                            : static_cast<double>(sb_fit.width);
                    return {measured_w, static_cast<double>(sb_fit.height)};
                }
#endif
                CGSize fit = [view_ sizeThatFits:CGSizeMake(cap_w, cap_h)];
                if (kind_ == core::control_kind::entry || kind_ == core::control_kind::picker
#if !TARGET_OS_MACCATALYST
                    || kind_ == core::control_kind::date_picker || kind_ == core::control_kind::time_picker
#endif
                )
                {
                    UITextField* const tf = static_cast<UITextField*>(view_);
                    fit.width = std::max<CGFloat>(fit.width, 120.0);
                    fit.height = (tf.borderStyle == UITextBorderStyleRoundedRect)
                                     ? std::max<CGFloat>(fit.height, 34.0)
                                     : std::max<CGFloat>(fit.height + 8.0, 34.0);
                }
                else if (kind_ == core::control_kind::editor)
                {
                    NatuiEditor* const ed = static_cast<NatuiEditor*>(view_);
                    if ((ed.text == nil || ed.text.length == 0) && ed.placeholderLabel != nil)
                    {
                        const CGFloat pad_x = ed.textContainer.lineFragmentPadding * 2.0;
                        const CGFloat avail_w =
                            std::isfinite(width_constraint) ? std::max<CGFloat>(0.0, cap_w - pad_x) : CGFLOAT_MAX;
                        const CGSize psz = [ed.placeholderLabel sizeThatFits:CGSizeMake(avail_w, cap_h)];
                        const CGFloat inset_v = ed.textContainerInset.top + ed.textContainerInset.bottom;
                        fit.width = std::max<CGFloat>(fit.width, psz.width + pad_x);
                        fit.height = std::max<CGFloat>(fit.height, psz.height + inset_v);
                    }
                    fit.width = std::max<CGFloat>(fit.width, 120.0);
                    fit.height = std::max<CGFloat>(fit.height, 33.0);
                }
                else if (kind_ == core::control_kind::slider)
                {
                    fit.height = std::max<CGFloat>(fit.height, 30.0);
                }
                else if (kind_ == core::control_kind::button && [view_ isKindOfClass:[UIButton class]])
                {
                    if ([static_cast<UIButton*>(view_) attributedTitleForState:UIControlStateNormal] != nil)
                    {
                        fit.height = std::ceil(fit.height);
                    }
                }
                else if (kind_ == core::control_kind::progress_bar)
                {
                    fit.height = std::max<CGFloat>(fit.height, 4.0);
                }
                return {static_cast<double>(fit.width), static_cast<double>(fit.height)};
            }

            void arrange(gfx::rect bounds) override
            {
                if (view_ != nil)
                {
                    const CGAffineTransform saved_transform = view_.transform;
                    const bool has_xform = !CGAffineTransformIsIdentity(saved_transform);
                    if (has_xform)
                    {
                        view_.transform = CGAffineTransformIdentity;
                    }
                    CGRect target_frame =
                        CGRectMake(static_cast<CGFloat>(bounds.x), static_cast<CGFloat>(bounds.y),
                                   static_cast<CGFloat>(bounds.width), static_cast<CGFloat>(bounds.height));
#if !TARGET_OS_MACCATALYST
                    const bool should_snap =
                        (kind_ == core::control_kind::box_view || kind_ == core::control_kind::grid);
#else
                    const bool should_snap = (kind_ == core::control_kind::box_view);
#endif
                    if (should_snap)
                    {
                        const CGFloat s = natui_uikit_detail::native_display_scale();
                        const auto snap_px = [s](CGFloat v) noexcept -> CGFloat {
                            return std::floor((v * s) + static_cast<CGFloat>(0.5) - static_cast<CGFloat>(1e-6)) / s;
                        };
                        const CGFloat x0 = snap_px(target_frame.origin.x);
                        const CGFloat y0 = snap_px(target_frame.origin.y);
                        const CGFloat x1 = snap_px(target_frame.origin.x + target_frame.size.width);
                        const CGFloat y1 = snap_px(target_frame.origin.y + target_frame.size.height);
                        target_frame = CGRectMake(x0, y0, std::max<CGFloat>(0.0, x1 - x0),
                                                  std::max<CGFloat>(0.0, y1 - y0));
                    }
                    view_.frame = target_frame;
                    if (has_xform)
                    {
                        view_.transform = saved_transform;
                    }
                    if (UISearchBar* const sb =
                            [view_ isKindOfClass:[UISearchBar class]] ? static_cast<UISearchBar*>(view_) : nil)
                    {
                        [sb layoutIfNeeded];
                        if (sb.searchTextField.layer.masksToBounds != NO && sb.searchTextField.bounds.size.height > 0.0)
                        {
                            sb.searchTextField.layer.cornerRadius = sb.searchTextField.bounds.size.height * 0.5;
                        }
                        apply_search_bar_icon_tint(sb);
#if !TARGET_OS_MACCATALYST
                        style_ios_search_cancel_button(sb, search_cancel_col_);
                        const bool is_dark_sb = (context_ != nullptr && context_->dark_theme);
                        const bool has_custom_bg =
                            (sb.backgroundColor != nil && CGColorGetAlpha(sb.backgroundColor.CGColor) >= 0.01) ||
                            (sb.barTintColor != nil && CGColorGetAlpha(sb.barTintColor.CGColor) >= 0.01);
                        if (@available(iOS 26.0, *))
                        {
                            NatuiSearchShadowLayer* sb_shadow = nil;
                            for (CALayer* sub in sb.layer.sublayers)
                            {
                                if ([sub.name isEqualToString:@"natui_sb_shadow"] &&
                                    [sub isKindOfClass:[NatuiSearchShadowLayer class]])
                                {
                                    sb_shadow = static_cast<NatuiSearchShadowLayer*>(sub);
                                    break;
                                }
                            }
                            if (!has_custom_bg && sb.searchTextField != nil &&
                                sb.searchTextField.bounds.size.height > 0.0)
                            {
                                const CGFloat tf_h = sb.searchTextField.bounds.size.height;
                                const CGFloat tf_w = sb.searchTextField.bounds.size.width;
                                const CGFloat tf_scale = sb.traitCollection.displayScale > 0.0
                                                             ? sb.traitCollection.displayScale
                                                             : ((sb.window != nil && sb.window.windowScene != nil)
                                                                    ? sb.window.windowScene.screen.scale
                                                                    : natui_uikit_detail::native_display_scale());
                                const CGFloat tf_px = 1.0 / std::max<CGFloat>(1.0, tf_scale);
                                const bool tall_sb = (tf_h > 60.0);
                                if (is_dark_sb)
                                {
                                    if (sb_shadow != nil)
                                    {
                                        sb_shadow.hidden = YES;
                                    }
                                    sb.searchTextField.backgroundColor =
                                        [UIColor colorWithWhite:(tall_sb ? (26.0 / 255.0) : (19.0 / 255.0))
                                                          alpha:1.0];
                                    sb.searchTextField.layer.cornerRadius = 0.0;
                                    sb.searchTextField.layer.masksToBounds = NO;
                                    sb.searchTextField.layer.borderWidth = 0.0;
                                    sb.searchTextField.layer.borderColor = nil;
                                    CAShapeLayer* dark_mask =
                                        ([sb.searchTextField.layer.mask.name isEqualToString:@"natui_sb_dark_mask"] &&
                                         [sb.searchTextField.layer.mask isKindOfClass:[CAShapeLayer class]])
                                            ? static_cast<CAShapeLayer*>(sb.searchTextField.layer.mask)
                                            : [CAShapeLayer layer];
                                    dark_mask.name = @"natui_sb_dark_mask";
                                    dark_mask.frame = sb.searchTextField.bounds;
                                    dark_mask.contentsScale = std::max<CGFloat>(1.0, tf_scale);
                                    dark_mask.fillColor = [UIColor blackColor].CGColor;
                                    CGPathRef const cap_p =
                                        natui_uikit_detail::create_continuous_capsule_path(sb.searchTextField.bounds);
                                    dark_mask.path = cap_p;
                                    CGPathRelease(cap_p);
                                    sb.searchTextField.layer.mask = dark_mask;
                                }
                                else
                                {
                                    CAShapeLayer* light_mask =
                                        ([sb.searchTextField.layer.mask.name isEqualToString:@"natui_sb_dark_mask"] &&
                                         [sb.searchTextField.layer.mask isKindOfClass:[CAShapeLayer class]])
                                            ? static_cast<CAShapeLayer*>(sb.searchTextField.layer.mask)
                                            : [CAShapeLayer layer];
                                    light_mask.name = @"natui_sb_dark_mask";
                                    light_mask.frame = sb.searchTextField.bounds;
                                    light_mask.contentsScale = std::max<CGFloat>(1.0, tf_scale);
                                    light_mask.fillColor = [UIColor blackColor].CGColor;
                                    CGPathRef const cap_p =
                                        natui_uikit_detail::create_continuous_capsule_path(sb.searchTextField.bounds);
                                    light_mask.path = cap_p;
                                    CGPathRelease(cap_p);
                                    sb.searchTextField.layer.mask = light_mask;
                                    sb.searchTextField.backgroundColor =
                                        [UIColor colorWithWhite:(tall_sb ? (251.0 / 255.0) : (253.0 / 255.0))
                                                          alpha:1.0];
                                    sb.searchTextField.layer.cornerRadius = 0.0;
                                    sb.searchTextField.layer.masksToBounds = NO;
                                    sb.clipsToBounds = NO;
                                    sb.searchTextField.layer.shadowOpacity = 0.0F;
                                    sb.searchTextField.layer.shadowPath = nil;
                                    if (sb_shadow == nil)
                                    {
                                        sb_shadow = [NatuiSearchShadowLayer layer];
                                        sb_shadow.name = @"natui_sb_shadow";
                                        sb_shadow.opaque = NO;
                                        sb_shadow.masksToBounds = NO;
                                        sb_shadow.zPosition = -2.0;
                                        const unsigned int insert_idx =
                                            (sb.layer.sublayers.count > 0U &&
                                             [sb.layer.sublayers.firstObject.name isEqualToString:@"natui_sb_bar_bg"])
                                                ? 1U
                                                : 0U;
                                        [sb.layer insertSublayer:sb_shadow atIndex:insert_idx];
                                    }
                                    const CGRect tf_in_sb =
                                        [sb convertRect:sb.searchTextField.bounds fromView:sb.searchTextField];
                                    constexpr CGFloat k_pad = 72.0;
                                    sb_shadow.frame = CGRectInset(tf_in_sb, -k_pad, -k_pad);
                                    sb_shadow.contentsScale = std::max<CGFloat>(1.0, tf_scale);
                                    const CGFloat cast_ex = tall_sb ? 0.0 : 2.5;
                                    sb_shadow.castRect =
                                        CGRectMake(k_pad - cast_ex, k_pad, tf_in_sb.size.width + 2.0 * cast_ex,
                                                   tf_in_sb.size.height);
                                    sb_shadow.castCornerRadius =
                                        tall_sb ? std::min<CGFloat>(30.0, tf_h * 0.5) : std::min<CGFloat>(10.0, tf_h * 0.5);
                                    sb_shadow.castShadowOpacity = tall_sb ? 0.100 : 0.0675;
                                    sb_shadow.castShadowBlur = (tall_sb ? 19.0 : 18.2) * 2.0;
                                    sb_shadow.castShadowOffsetY = tall_sb ? 9.0 : 8.0;
                                    sb_shadow.hidden = NO;
                                    [sb_shadow setNeedsDisplay];
                                }
                                const std::array<CGFloat, 3> rim_whites =
                                    is_dark_sb
                                        ? (tall_sb ? std::array<CGFloat, 3>{57.0 / 255.0, 49.0 / 255.0, 40.0 / 255.0}
                                                   : std::array<CGFloat, 3>{47.0 / 255.0, 40.0 / 255.0, 32.0 / 255.0})
                                        : (tall_sb ? std::array<CGFloat, 3>{1.0, 1.0, 252.0 / 255.0}
                                                   : std::array<CGFloat, 3>{1.0, 1.0, 254.0 / 255.0});
                                if (is_dark_sb)
                                {
                                    NSMutableArray<CALayer*>* const stale_rims = [NSMutableArray array];
                                    CALayer* rim_img_layer = nil;
                                    for (CALayer* sub in sb.searchTextField.layer.sublayers)
                                    {
                                        if ([sub.name isEqualToString:@"natui_sb_rim_img"])
                                        {
                                            rim_img_layer = sub;
                                        }
                                        else if ([sub.name isEqualToString:@"natui_sb_rim_0"] ||
                                                 [sub.name isEqualToString:@"natui_sb_rim_1"] ||
                                                 [sub.name isEqualToString:@"natui_sb_rim_2"])
                                        {
                                            [stale_rims addObject:sub];
                                        }
                                    }
                                    for (CALayer* st in stale_rims)
                                    {
                                        [st removeFromSuperlayer];
                                    }
                                    if (rim_img_layer == nil)
                                    {
                                        rim_img_layer = [CALayer layer];
                                        rim_img_layer.name = @"natui_sb_rim_img";
                                        rim_img_layer.zPosition = 100.0;
                                        [sb.searchTextField.layer addSublayer:rim_img_layer];
                                    }
                                    rim_img_layer.frame = sb.searchTextField.bounds;
                                    rim_img_layer.contentsScale = std::max<CGFloat>(1.0, tf_scale);
                                    UIImage* const rim_img =
                                        create_ios26_dark_glass_rim_image(CGSizeMake(tf_w, tf_h), tf_scale, tall_sb);
                                    rim_img_layer.contents = (__bridge id)rim_img.CGImage;
                                }
                                else
                                {
                                    CALayer* stale_img = nil;
                                    for (CALayer* sub in sb.searchTextField.layer.sublayers)
                                    {
                                        if ([sub.name isEqualToString:@"natui_sb_rim_img"])
                                        {
                                            stale_img = sub;
                                            break;
                                        }
                                    }
                                    if (stale_img != nil)
                                    {
                                        [stale_img removeFromSuperlayer];
                                    }
                                    for (std::size_t ri = 0; ri < 3U; ++ri)
                                    {
                                        NSString* const rname =
                                            [NSString stringWithFormat:@"natui_sb_rim_%zu", ri];
                                        CAShapeLayer* rim = nil;
                                        for (CALayer* sub in sb.searchTextField.layer.sublayers)
                                        {
                                            if ([sub.name isEqualToString:rname] &&
                                                [sub isKindOfClass:[CAShapeLayer class]])
                                            {
                                                rim = static_cast<CAShapeLayer*>(sub);
                                                break;
                                            }
                                        }
                                        if (rim == nil)
                                        {
                                            rim = [CAShapeLayer layer];
                                            rim.name = rname;
                                            rim.fillColor = nil;
                                            rim.zPosition = 100.0;
                                            [sb.searchTextField.layer addSublayer:rim];
                                        }
                                        const CGFloat inset =
                                            (ri == 0U) ? 0.0 : (tf_px * (static_cast<CGFloat>(ri) + 0.5));
                                        const CGRect rr =
                                            CGRectMake(inset, inset, std::max<CGFloat>(0.0, tf_w - 2.0 * inset),
                                                       std::max<CGFloat>(0.0, tf_h - 2.0 * inset));
                                        rim.frame = sb.searchTextField.bounds;
                                        rim.lineWidth = (ri == 0U) ? (tf_px * 2.0) : tf_px;
                                        rim.strokeColor = [UIColor colorWithWhite:rim_whites[ri] alpha:1.0].CGColor;
                                        CGPathRef const rim_p =
                                            natui_uikit_detail::create_continuous_capsule_path(rr);
                                        rim.path = rim_p;
                                        CGPathRelease(rim_p);
                                    }
                                }
                            }
                            else if (has_custom_bg && sb.searchTextField != nil &&
                                     sb.searchTextField.bounds.size.height > 0.0)
                            {
                                if (sb_shadow != nil)
                                {
                                    sb_shadow.hidden = YES;
                                }
                                const CGFloat tf_scale = sb.traitCollection.displayScale > 0.0
                                                             ? sb.traitCollection.displayScale
                                                             : ((sb.window != nil && sb.window.windowScene != nil)
                                                                    ? sb.window.windowScene.screen.scale
                                                                    : natui_uikit_detail::native_display_scale());
                                CAShapeLayer* cap_mask =
                                    ([sb.searchTextField.layer.mask.name isEqualToString:@"natui_sb_dark_mask"] &&
                                     [sb.searchTextField.layer.mask isKindOfClass:[CAShapeLayer class]])
                                        ? static_cast<CAShapeLayer*>(sb.searchTextField.layer.mask)
                                        : [CAShapeLayer layer];
                                cap_mask.name = @"natui_sb_dark_mask";
                                cap_mask.frame = sb.searchTextField.bounds;
                                cap_mask.contentsScale = std::max<CGFloat>(1.0, tf_scale);
                                cap_mask.fillColor = [UIColor blackColor].CGColor;
                                CGPathRef const cap_p =
                                    natui_uikit_detail::create_continuous_capsule_path(sb.searchTextField.bounds);
                                cap_mask.path = cap_p;
                                CGPathRelease(cap_p);
                                sb.searchTextField.layer.mask = cap_mask;
                            }
                        }
                        const bool show_seps = !has_custom_bg;
                        CALayer* bar_bg = nil;
                        CALayer* top_sep = nil;
                        CALayer* bot_sep = nil;
                        for (CALayer* sub in sb.layer.sublayers)
                        {
                            if ([sub.name isEqualToString:@"natui_sb_bar_bg"])
                            {
                                bar_bg = sub;
                            }
                            else if ([sub.name isEqualToString:@"natui_sb_top_sep"])
                            {
                                top_sep = sub;
                            }
                            else if ([sub.name isEqualToString:@"natui_sb_bot_sep"])
                            {
                                bot_sep = sub;
                            }
                        }
                        if (!is_dark_sb && !has_custom_bg)
                        {
                            if (@available(iOS 26.0, *))
                            {
                                if (bar_bg == nil)
                                {
                                    bar_bg = [CALayer layer];
                                    bar_bg.name = @"natui_sb_bar_bg";
                                    bar_bg.zPosition = -10.0;
                                    [sb.layer insertSublayer:bar_bg atIndex:0];
                                }
                                const CGFloat bar_scale = sb.traitCollection.displayScale > 0.0
                                                              ? sb.traitCollection.displayScale
                                                              : ((sb.window != nil && sb.window.windowScene != nil)
                                                                     ? sb.window.windowScene.screen.scale
                                                                     : natui_uikit_detail::native_display_scale());
                                const CGFloat bar_px = 1.0 / std::max<CGFloat>(1.0, bar_scale);
                                bar_bg.backgroundColor = [UIColor whiteColor].CGColor;
                                bar_bg.frame = CGRectMake(0.0, bar_px, sb.bounds.size.width,
                                                          std::max<CGFloat>(0.0, sb.bounds.size.height - bar_px));
                                bar_bg.hidden = NO;
                            }
                            else if (bar_bg != nil)
                            {
                                bar_bg.hidden = YES;
                            }
                        }
                        else if (has_custom_bg)
                        {
                            if (@available(iOS 26.0, *))
                            {
                                if (bar_bg == nil)
                                {
                                    bar_bg = [CALayer layer];
                                    bar_bg.name = @"natui_sb_bar_bg";
                                    bar_bg.zPosition = -10.0;
                                    [sb.layer insertSublayer:bar_bg atIndex:0];
                                }
                                bar_bg.backgroundColor = is_dark_sb
                                                             ? [UIColor colorWithWhite:0.0 alpha:0.047].CGColor
                                                             : [UIColor colorWithWhite:0.80 alpha:0.049].CGColor;
                                bar_bg.frame = sb.bounds;
                                bar_bg.hidden = NO;
                            }
                            else if (bar_bg != nil)
                            {
                                bar_bg.hidden = YES;
                            }
                        }
                        else if (bar_bg != nil)
                        {
                            bar_bg.hidden = YES;
                        }
                        if (show_seps)
                        {
                            if (top_sep == nil)
                            {
                                top_sep = [CALayer layer];
                                top_sep.name = @"natui_sb_top_sep";
                                [sb.layer addSublayer:top_sep];
                            }
                            if (bot_sep == nil)
                            {
                                bot_sep = [CALayer layer];
                                bot_sep.name = @"natui_sb_bot_sep";
                                [sb.layer addSublayer:bot_sep];
                            }
                            CGColorRef const sep_col =
                                is_dark_sb
                                    ? [UIColor colorWithRed:(40.0 / 255.0)
                                                      green:(40.0 / 255.0)
                                                       blue:(42.0 / 255.0)
                                                      alpha:1.0]
                                          .CGColor
                                    : [UIColor colorWithRed:0.0
                                                      green:0.0
                                                       blue:(12.0 / 255.0)
                                                      alpha:0.085]
                                          .CGColor;
                            const CGFloat screen_scale = sb.traitCollection.displayScale > 0.0
                                                             ? sb.traitCollection.displayScale
                                                             : ((sb.window != nil && sb.window.windowScene != nil)
                                                                    ? sb.window.windowScene.screen.scale
                                                                    : natui_uikit_detail::native_display_scale());
                            const CGFloat px = 1.0 / std::max<CGFloat>(1.0, screen_scale);
                            top_sep.zPosition = is_dark_sb ? 0.0 : 1.0;
                            bot_sep.zPosition = is_dark_sb ? 0.0 : 1.0;
                            top_sep.backgroundColor = sep_col;
                            bot_sep.backgroundColor = sep_col;
                            top_sep.frame = CGRectMake(0.0, 0.0, sb.bounds.size.width, px);
                            bot_sep.frame = CGRectMake(0.0, std::max<CGFloat>(0.0, std::floor(sb.bounds.size.height) - px),
                                                       sb.bounds.size.width, px);
                            top_sep.hidden = NO;
                            bot_sep.hidden = NO;
                        }
                        else
                        {
                            if (@available(iOS 26.0, *))
                            {
                                if (top_sep == nil)
                                {
                                    top_sep = [CALayer layer];
                                    top_sep.name = @"natui_sb_top_sep";
                                    [sb.layer addSublayer:top_sep];
                                }
                                const CGFloat screen_scale = sb.traitCollection.displayScale > 0.0
                                                                 ? sb.traitCollection.displayScale
                                                                 : ((sb.window != nil && sb.window.windowScene != nil)
                                                                        ? sb.window.windowScene.screen.scale
                                                                        : natui_uikit_detail::native_display_scale());
                                const CGFloat px = 1.0 / std::max<CGFloat>(1.0, screen_scale);
                                top_sep.zPosition = 0.0;
                                top_sep.backgroundColor = [UIColor colorWithWhite:0.0 alpha:0.395].CGColor;
                                top_sep.frame = CGRectMake(0.0, 0.0, sb.bounds.size.width, px);
                                top_sep.hidden = NO;
                            }
                            else if (top_sep != nil)
                            {
                                top_sep.hidden = YES;
                            }
                            if (bot_sep != nil)
                            {
                                bot_sep.hidden = YES;
                            }
                        }
#else
                        const bool is_dark_sb = (context_ != nullptr && context_->dark_theme);
                        const bool has_custom_bg =
                            (sb.backgroundColor != nil && CGColorGetAlpha(sb.backgroundColor.CGColor) >= 0.01) ||
                            (sb.barTintColor != nil && CGColorGetAlpha(sb.barTintColor.CGColor) >= 0.01);
                        const bool show_seps = !has_custom_bg;
                        CALayer* top_sep = nil;
                        CALayer* bot_sep = nil;
                        CAShapeLayer* fill_layer = nil;
                        CAShapeLayer* light_rim = nil;
                        NatuiGradientLayer* light_rim_grad = nil;
                        for (CALayer* sub in sb.layer.sublayers)
                        {
                            if ([sub.name isEqualToString:@"natui_sb_top_sep"])
                            {
                                top_sep = sub;
                            }
                            else if ([sub.name isEqualToString:@"natui_sb_bot_sep"])
                            {
                                bot_sep = sub;
                            }
                            else if ([sub.name isEqualToString:@"natui_sb_fill"] &&
                                     [sub isKindOfClass:[CAShapeLayer class]])
                            {
                                fill_layer = static_cast<CAShapeLayer*>(sub);
                            }
                            else if ([sub.name isEqualToString:@"natui_sb_light_rim"] &&
                                     [sub isKindOfClass:[CAShapeLayer class]])
                            {
                                light_rim = static_cast<CAShapeLayer*>(sub);
                            }
                            else if ([sub.name isEqualToString:@"natui_sb_light_rim_grad"] &&
                                     [sub isKindOfClass:[NatuiGradientLayer class]])
                            {
                                light_rim_grad = static_cast<NatuiGradientLayer*>(sub);
                            }
                        }
                        if (!has_custom_bg && sb.searchTextField != nil &&
                            sb.searchTextField.bounds.size.height > 0.0)
                        {
                            sb.searchTextField.layer.cornerRadius = sb.searchTextField.bounds.size.height * 0.5;
                            sb.searchTextField.layer.cornerCurve = kCACornerCurveContinuous;
                            sb.searchTextField.backgroundColor = [UIColor clearColor];
                            const CGRect tf_in_sb = [sb convertRect:sb.searchTextField.bounds fromView:sb.searchTextField];
                            if (is_dark_sb)
                            {
                                if (light_rim_grad != nil)
                                {
                                    light_rim_grad.hidden = YES;
                                }
                                if (light_rim == nil)
                                {
                                    light_rim = [CAShapeLayer layer];
                                    light_rim.name = @"natui_sb_light_rim";
                                    [sb.layer insertSublayer:light_rim atIndex:0];
                                }
                                const CGRect rim_frame = CGRectInset(tf_in_sb, -0.62, -0.50);
                                light_rim.frame = rim_frame;
                                light_rim.contentsScale = natui_uikit_detail::native_display_scale();
                                light_rim.backgroundColor = nil;
                                light_rim.borderWidth = 0.0;
                                light_rim.borderColor = nil;
                                light_rim.strokeColor = nil;
                                light_rim.lineWidth = 0.0;
                                light_rim.fillColor = [UIColor colorWithWhite:0.0 alpha:0.35].CGColor;
                                CGPathRef const rim_path =
                                    natui_uikit_detail::create_continuous_capsule_path(light_rim.bounds);
                                light_rim.path = rim_path;
                                CGPathRelease(rim_path);
                                light_rim.hidden = NO;
                                if (fill_layer == nil)
                                {
                                    fill_layer = [CAShapeLayer layer];
                                    fill_layer.name = @"natui_sb_fill";
                                    [sb.layer insertSublayer:fill_layer above:light_rim];
                                }
                                fill_layer.frame = CGRectInset(tf_in_sb, 0.05, 0.0);
                                fill_layer.fillColor = [UIColor colorWithWhite:(50.0 / 255.0) alpha:1.0].CGColor;
                            }
                            else
                            {
                                if (light_rim != nil)
                                {
                                    light_rim.hidden = YES;
                                }
                                if (light_rim_grad == nil)
                                {
                                    light_rim_grad = [NatuiGradientLayer layer];
                                    light_rim_grad.name = @"natui_sb_light_rim_grad";
                                    [sb.layer insertSublayer:light_rim_grad atIndex:0];
                                }
                                light_rim_grad.frame = CGRectInset(tf_in_sb, -0.59, -0.50);
                                light_rim_grad.isRadial = NO;
                                light_rim_grad.needsDisplayOnBoundsChange = YES;
                                light_rim_grad.contentsScale = natui_uikit_detail::native_display_scale();
                                light_rim_grad.startPoint = CGPointMake(0.5, 0.0);
                                light_rim_grad.endPoint = CGPointMake(0.5, 1.0);
                                light_rim_grad.glassShoulderAlpha = 0.125;
                                light_rim_grad.stopOffsets = @[
                                    @0.0, @0.032, @0.055, @0.22, @0.42, @0.50, @0.58, @0.78, @0.945, @0.968, @1.0
                                ];
                                light_rim_grad.stopColors = @[
                                    [UIColor colorWithWhite:(212.0 / 255.0) alpha:1.0],
                                    [UIColor colorWithWhite:(212.0 / 255.0) alpha:1.0],
                                    [UIColor colorWithWhite:0.860 alpha:1.0],
                                    [UIColor colorWithWhite:0.818 alpha:1.0],
                                    [UIColor colorWithWhite:0.806 alpha:1.0],
                                    [UIColor colorWithWhite:0.755 alpha:1.0],
                                    [UIColor colorWithWhite:0.806 alpha:1.0],
                                    [UIColor colorWithWhite:0.818 alpha:1.0],
                                    [UIColor colorWithWhite:0.860 alpha:1.0],
                                    [UIColor colorWithWhite:(212.0 / 255.0) alpha:1.0],
                                    [UIColor colorWithWhite:(212.0 / 255.0) alpha:1.0],
                                ];
                                CAShapeLayer* rim_mask =
                                    [light_rim_grad.mask isKindOfClass:[CAShapeLayer class]]
                                        ? static_cast<CAShapeLayer*>(light_rim_grad.mask)
                                        : nil;
                                if (rim_mask == nil)
                                {
                                    rim_mask = [CAShapeLayer layer];
                                    light_rim_grad.mask = rim_mask;
                                }
                                rim_mask.frame = light_rim_grad.bounds;
                                rim_mask.contentsScale = natui_uikit_detail::native_display_scale();
                                rim_mask.fillColor = [UIColor blackColor].CGColor;
                                CGPathRef const rim_path =
                                    natui_uikit_detail::create_continuous_capsule_path(light_rim_grad.bounds);
                                rim_mask.path = rim_path;
                                CGPathRelease(rim_path);
                                light_rim_grad.hidden = NO;
                                [light_rim_grad setNeedsDisplay];
                                if (fill_layer == nil)
                                {
                                    fill_layer = [CAShapeLayer layer];
                                    fill_layer.name = @"natui_sb_fill";
                                    [sb.layer insertSublayer:fill_layer above:light_rim_grad];
                                }
                                fill_layer.frame = CGRectInset(tf_in_sb, 0.02, 0.0);
                                fill_layer.fillColor = [UIColor colorWithWhite:0.941 alpha:1.0].CGColor;
                            }
                            fill_layer.strokeColor = nil;
                            fill_layer.contentsScale = natui_uikit_detail::native_display_scale();
                            CGPathRef const fill_path =
                                natui_uikit_detail::create_continuous_capsule_path(fill_layer.bounds);
                            fill_layer.path = fill_path;
                            CGPathRelease(fill_path);
                            fill_layer.hidden = NO;
                        }
                        else
                        {
                            if (light_rim != nil)
                            {
                                light_rim.hidden = YES;
                            }
                            if (light_rim_grad != nil)
                            {
                                light_rim_grad.hidden = YES;
                            }
                            if (fill_layer != nil)
                            {
                                fill_layer.hidden = YES;
                            }
                        }
                        if (show_seps)
                        {
                            if (top_sep == nil)
                            {
                                top_sep = [CALayer layer];
                                top_sep.name = @"natui_sb_top_sep";
                                [sb.layer addSublayer:top_sep];
                            }
                            if (bot_sep == nil)
                            {
                                bot_sep = [CALayer layer];
                                bot_sep.name = @"natui_sb_bot_sep";
                                [sb.layer addSublayer:bot_sep];
                            }
                            const CGFloat screen_scale = sb.traitCollection.displayScale > 0.0
                                                             ? sb.traitCollection.displayScale
                                                             : ((sb.window != nil && sb.window.windowScene != nil)
                                                                    ? sb.window.windowScene.screen.scale
                                                                    : natui_uikit_detail::native_display_scale());
                            const CGFloat px = 1.0 / std::max<CGFloat>(1.0, screen_scale);
                            CGColorRef const sep_col =
                                is_dark_sb ? [UIColor colorWithWhite:(50.75 / 255.0) alpha:1.0].CGColor
                                           : [UIColor colorWithWhite:(230.5 / 255.0) alpha:1.0].CGColor;
                            top_sep.backgroundColor = sep_col;
                            bot_sep.backgroundColor = sep_col;
                            top_sep.frame = CGRectMake(0.0, 0.0, sb.bounds.size.width, px);
                            bot_sep.frame = CGRectMake(0.0, std::max<CGFloat>(0.0, sb.bounds.size.height - px),
                                                       sb.bounds.size.width, px);
                            top_sep.hidden = NO;
                            bot_sep.hidden = NO;
                        }
                        else
                        {
                            if (top_sep != nil)
                            {
                                top_sep.hidden = YES;
                            }
                            if (bot_sep != nil)
                            {
                                bot_sep.hidden = YES;
                            }
                        }
#endif
                    }
                    if (UIScrollView* const sv =
                            [view_ isKindOfClass:[UIScrollView class]] ? static_cast<UIScrollView*>(view_) : nil)
                    {
                        CGFloat max_w = sv.bounds.size.width;
                        CGFloat max_h = sv.bounds.size.height;
                        for (UIView* sub in sv.subviews)
                        {
                            max_w = std::max<CGFloat>(max_w, CGRectGetMaxX(sub.frame));
                            max_h = std::max<CGFloat>(max_h, CGRectGetMaxY(sub.frame));
                        }
                        sv.contentSize = CGSizeMake(max_w, max_h);
                    }
                    if (UIScrollView* const psv = [view_.superview isKindOfClass:[UIScrollView class]]
                                                      ? static_cast<UIScrollView*>(view_.superview)
                                                      : nil)
                    {
                        CGSize csz = psv.contentSize;
                        csz.width = std::max<CGFloat>(std::max<CGFloat>(csz.width, psv.bounds.size.width),
                                                      CGRectGetMaxX(view_.frame));
                        csz.height = std::max<CGFloat>(std::max<CGFloat>(csz.height, psv.bounds.size.height),
                                                       CGRectGetMaxY(view_.frame));
                        psv.contentSize = csz;
                    }
                    update_layer_geometry();
                    if ([view_.superview isKindOfClass:[NatuiBorderView class]])
                    {
                        [static_cast<NatuiBorderView*>(view_.superview) applyContentClipMask];
                    }
                }
            }

            void insert_child_peer(std::size_t index, native_peer& child) override
            {
                auto& uikit_child = static_cast<uikit_peer&>(child);
                if (view_ != nil && uikit_child.view_ != nil)
                {
                    const NSUInteger clamped = std::min<NSUInteger>(static_cast<NSUInteger>(index),
                                                                    view_.subviews.count);
                    [view_ insertSubview:uikit_child.view_ atIndex:static_cast<NSInteger>(clamped)];
                }
            }

            void remove_child_peer(native_peer& child) override
            {
                auto& uikit_child = static_cast<uikit_peer&>(child);
                if (uikit_child.view_ != nil && uikit_child.view_.superview == view_)
                {
                    [uikit_child.view_ removeFromSuperview];
                }
            }

            void set_window_content_peer(native_peer* content) override
            {
                if (view_ == nil)
                {
                    return;
                }
                for (UIView* sub in [view_.subviews copy])
                {
                    [sub removeFromSuperview];
                }
                if (content != nullptr)
                {
                    auto* const cpeer = static_cast<uikit_peer*>(content);
                    if (cpeer->view_ != nil)
                    {
                        [view_ addSubview:cpeer->view_];
                    }
                }
            }

            [[nodiscard]] double section_header_height() const noexcept override
            {
#if TARGET_OS_MACCATALYST
                return 41.5;
#else
                return (kind_ == core::control_kind::table_section) ? 56.3333 : 40.0;
#endif
            }

            [[nodiscard]] double table_section_spacing() const noexcept override
            {
#if TARGET_OS_MACCATALYST
                return 17.5;
#else
                return 0.0;
#endif
            }

            [[nodiscard]] gfx::thickness view_cell_padding() const noexcept override
            {
#if TARGET_OS_MACCATALYST
                return (kind_ == core::control_kind::view_cell) ? gfx::thickness{0.0, -1.00, 0.0, 1.50} : gfx::thickness{};
#else
                return (kind_ == core::control_kind::view_cell) ? gfx::thickness{0.0, -1.0, 0.0, 1.3333}
                                                                : gfx::thickness{};
#endif
            }

            [[nodiscard]] void* native_widget_handle() const noexcept override
            {
                return (__bridge void*)view_;
            }

        private:
#if !TARGET_OS_MACCATALYST
            [[nodiscard]] static UIImage* create_ios26_dark_glass_rim_image(CGSize sz, CGFloat scale, bool tall_sb)
            {
                const CGFloat tf_w = sz.width;
                const CGFloat tf_h = sz.height;
                const CGFloat eff_scale = std::max<CGFloat>(1.0, scale);
                const CGFloat tf_px = 1.0 / eff_scale;
                const CGFloat bg_u8 = tall_sb ? 26.0 : 19.0;
                const std::array<CGFloat, 4> mid_u8 = tall_sb ? std::array<CGFloat, 4>{57.5, 49.0, 40.5, 26.0}
                                                              : std::array<CGFloat, 4>{47.0, 40.0, 32.0, 19.0};
                const std::array<CGFloat, 4> hi_u8 = std::array<CGFloat, 4>{62.0, 53.0, 44.0, 26.0};
                const std::array<CGFloat, 4> lo_u8 = std::array<CGFloat, 4>{50.0, 44.0, 38.0, 26.0};
                const std::array<CGFloat, 4> spec_add = tall_sb ? std::array<CGFloat, 4>{10.0, 14.0, 4.0, 0.0}
                                                                : std::array<CGFloat, 4>{7.0, 10.0, 8.0, 10.0};
                const CGFloat cap_r = std::min<CGFloat>(tf_w * 0.5, tf_h * 0.5);
                const CGFloat cap_w = cap_r;
                constexpr double k_pi = 3.14159265358979323846;
                constexpr int k_wedges = 180;
                UIGraphicsImageRendererFormat* const rfmt = [UIGraphicsImageRendererFormat defaultFormat];
                rfmt.opaque = NO;
                rfmt.scale = eff_scale;
                UIGraphicsImageRenderer* const rim_renderer =
                    [[UIGraphicsImageRenderer alloc] initWithSize:sz format:rfmt];
                return [rim_renderer imageWithActions:^(UIGraphicsImageRendererContext* rctx) {
                    CGContextRef const cg = rctx.CGContext;
                    if (cg == nullptr)
                    {
                        return;
                    }
                    CGColorSpaceRef const gray_cs = tall_sb ? CGColorSpaceCreateDeviceGray() : nullptr;
                    for (std::size_t ri = 0; ri < 4U; ++ri)
                    {
                        CGContextSaveGState(cg);
                        if (ri > 0U)
                        {
                            const CGFloat inset = tf_px * static_cast<CGFloat>(ri);
                            const CGRect rr = CGRectMake(inset, inset, std::max<CGFloat>(0.0, tf_w - 2.0 * inset),
                                                         std::max<CGFloat>(0.0, tf_h - 2.0 * inset));
                            CGPathRef const rr_p = natui_uikit_detail::create_continuous_capsule_path(rr);
                            CGContextAddPath(cg, rr_p);
                            CGPathRelease(rr_p);
                            CGContextClip(cg);
                        }
                        if (ri == 3U)
                        {
                            CGContextSetBlendMode(cg, kCGBlendModeClear);
                            CGContextFillRect(cg, CGRectMake(0.0, 0.0, tf_w, tf_h));
                            CGContextSetBlendMode(cg, kCGBlendModeNormal);
                            CGContextRestoreGState(cg);
                            continue;
                        }

                        const CGFloat mid_w = std::max<CGFloat>(0.0, tf_w - 2.0 * cap_w);
                        if (ri < 3U && mid_w > 0.0)
                        {
                            if (!tall_sb || gray_cs == nullptr)
                            {
                                CGContextSetFillColorWithColor(
                                    cg, [UIColor colorWithWhite:(mid_u8[ri] / 255.0) alpha:1.0].CGColor);
                                CGContextFillRect(cg, CGRectMake(cap_w, 0.0, mid_w, tf_h));
                            }
                            else
                            {
                                const CGFloat hi_comps[2] = {hi_u8[ri] / 255.0, 1.0};
                                const CGFloat lo_comps[2] = {lo_u8[ri] / 255.0, 1.0};
                                const CGFloat locs[2] = {0.0, 1.0};
                                const CGFloat top_comps[4] = {hi_comps[0], hi_comps[1], lo_comps[0], lo_comps[1]};
                                const CGFloat bot_comps[4] = {lo_comps[0], lo_comps[1], hi_comps[0], hi_comps[1]};
                                CGGradientRef const top_grad =
                                    CGGradientCreateWithColorComponents(gray_cs, top_comps, locs, 2U);
                                CGGradientRef const bot_grad =
                                    CGGradientCreateWithColorComponents(gray_cs, bot_comps, locs, 2U);
                                if (top_grad != nullptr)
                                {
                                    CGContextSaveGState(cg);
                                    CGContextClipToRect(cg, CGRectMake(cap_w, 0.0, mid_w, tf_h * 0.5));
                                    CGContextDrawLinearGradient(cg, top_grad, CGPointMake(cap_w, 0.0),
                                                                CGPointMake(cap_w + mid_w, 0.0), 0);
                                    CGContextRestoreGState(cg);
                                    CGGradientRelease(top_grad);
                                }
                                if (bot_grad != nullptr)
                                {
                                    CGContextSaveGState(cg);
                                    CGContextClipToRect(cg, CGRectMake(cap_w, tf_h * 0.5, mid_w, tf_h * 0.5));
                                    CGContextDrawLinearGradient(cg, bot_grad, CGPointMake(cap_w, tf_h * 0.5),
                                                                CGPointMake(cap_w + mid_w, tf_h * 0.5), 0);
                                    CGContextRestoreGState(cg);
                                    CGGradientRelease(bot_grad);
                                }
                            }
                        }
                        const CGFloat excess = mid_u8[ri] - bg_u8;
                        const CGFloat fan_r = cap_w * 1.6;
                        const CGFloat cy = tf_h * 0.5;
                        for (int side = 0; side < 2; ++side)
                        {
                            const CGFloat cx = (side == 0) ? cap_r : (tf_w - cap_r);
                            const CGRect half_clip = (side == 0) ? CGRectMake(0.0, 0.0, cap_w, tf_h)
                                                                 : CGRectMake(tf_w - cap_w, 0.0, cap_w, tf_h);
                            const double a_start = (side == 0) ? (0.5 * k_pi) : (-0.5 * k_pi);
                            const double step = k_pi / static_cast<double>(k_wedges);
                            CGContextSaveGState(cg);
                            CGContextClipToRect(cg, half_clip);
                            CGContextSetShouldAntialias(cg, false);
                            for (int wi = 0; wi < k_wedges; ++wi)
                            {
                                const double a0 = a_start + static_cast<double>(wi) * step;
                                const double a1 = a0 + step + 0.002;
                                const double am = a0 + 0.5 * step;
                                const CGFloat nx = static_cast<CGFloat>(std::cos(am));
                                const CGFloat ny = static_cast<CGFloat>(std::sin(am));
                                const CGFloat s = 2.0 * nx * ny;
                                if (ri == 3U && s <= 0.05)
                                {
                                    continue;
                                }
                                const CGFloat v_u8 =
                                    (s >= 0.0)
                                        ? (mid_u8[ri] + spec_add[ri] * s)
                                        : (bg_u8 + excess * static_cast<CGFloat>(
                                                               std::pow(std::max(0.0, 1.0 + static_cast<double>(s)),
                                                                        0.50)));
                                CGContextBeginPath(cg);
                                CGContextMoveToPoint(cg, cx, cy);
                                CGContextAddLineToPoint(cg, cx + fan_r * static_cast<CGFloat>(std::cos(a0)),
                                                        cy + fan_r * static_cast<CGFloat>(std::sin(a0)));
                                CGContextAddLineToPoint(cg, cx + fan_r * static_cast<CGFloat>(std::cos(a1)),
                                                        cy + fan_r * static_cast<CGFloat>(std::sin(a1)));
                                CGContextClosePath(cg);
                                CGContextSetFillColorWithColor(
                                    cg, [UIColor colorWithWhite:std::clamp<CGFloat>(v_u8 / 255.0, 0.0, 1.0) alpha:1.0]
                                            .CGColor);
                                CGContextFillPath(cg);
                            }
                            CGContextRestoreGState(cg);
                        }
                        CGContextRestoreGState(cg);
                    }
                    if (gray_cs != nullptr)
                    {
                        CGColorSpaceRelease(gray_cs);
                    }
                    {
                        const CGFloat inner_inset = tf_px * 4.0;
                        const CGRect inner_rr = CGRectMake(inner_inset, inner_inset,
                                                           std::max<CGFloat>(0.0, tf_w - 2.0 * inner_inset),
                                                           std::max<CGFloat>(0.0, tf_h - 2.0 * inner_inset));
                        CGContextSaveGState(cg);
                        CGPathRef const inner_p = natui_uikit_detail::create_continuous_capsule_path(inner_rr);
                        CGContextAddPath(cg, inner_p);
                        CGPathRelease(inner_p);
                        CGContextClip(cg);
                        CGContextSetBlendMode(cg, kCGBlendModeClear);
                        CGContextFillRect(cg, CGRectMake(0.0, 0.0, tf_w, tf_h));
                        CGContextRestoreGState(cg);
                    }
                }];
            }

            void style_ios_search_cancel_button(UISearchBar* sb, UIColor* explicit_cancel_col) const
            {
                constexpr NSInteger kCancelOverlayTag = 0x53424343;
                if (sb == nil)
                {
                    return;
                }
                if (sb.showsCancelButton == NO)
                {
                    [[sb viewWithTag:kCancelOverlayTag] removeFromSuperview];
                    return;
                }
                const bool is_dark = (context_ != nullptr && context_->dark_theme);
                UIColor* const x_col =
                    (explicit_cancel_col != nil) ? explicit_cancel_col
                                                 : (is_dark ? [UIColor colorWithWhite:0.34 alpha:1.0] : nil);
                std::vector<UIView*> stack;
                stack.push_back(sb);
                while (!stack.empty())
                {
                    UIView* const cur = stack.back();
                    stack.pop_back();
                    for (UIView* sub in cur.subviews)
                    {
                        if (sub == sb.searchTextField)
                        {
                            continue;
                        }
                        if ([sub isKindOfClass:[UIButton class]])
                        {
                            UIButton* const cbtn = static_cast<UIButton*>(sub);
                            bool applied_ios26_overlay = false;
                            if (explicit_cancel_col == nil)
                            {
                                [[sb viewWithTag:kCancelOverlayTag] removeFromSuperview];
                            }
                            else if (@available(iOS 26.0, *))
                            {
                                [[sb viewWithTag:kCancelOverlayTag] removeFromSuperview];
                                UIImageView* iv = nil;
                                std::vector<UIView*> btn_stack;
                                btn_stack.push_back(cbtn);
                                while (!btn_stack.empty() && iv == nil)
                                {
                                    UIView* const bcur = btn_stack.back();
                                    btn_stack.pop_back();
                                    for (UIView* bsub in bcur.subviews)
                                    {
                                        if ([bsub isKindOfClass:[UIImageView class]])
                                        {
                                            iv = static_cast<UIImageView*>(bsub);
                                            break;
                                        }
                                        btn_stack.push_back(bsub);
                                    }
                                }
                                if (iv != nil && cbtn.superview != nil)
                                {
                                    const CGRect icon_in_parent =
                                        [cbtn.superview convertRect:iv.frame fromView:iv.superview];
                                    const CGSize sz = icon_in_parent.size;
                                    if (sz.width > 0.0 && sz.height > 0.0)
                                    {
                                        UIImage* const xmark = [UIImage systemImageNamed:@"xmark"];
                                        if (xmark != nil)
                                        {
                                            UIGraphicsImageRendererFormat* const fmt =
                                                [UIGraphicsImageRendererFormat defaultFormat];
                                            fmt.opaque = NO;
                                            fmt.scale = 0.0;
                                            UIGraphicsImageRenderer* const renderer =
                                                [[UIGraphicsImageRenderer alloc] initWithSize:sz format:fmt];
                                            UIImage* const colored_img = [[renderer
                                                imageWithActions:^(UIGraphicsImageRendererContext* ctx) {
                                                    [xmark drawInRect:CGRectMake(0.0, 0.0, sz.width, sz.height)];
                                                    CGContextRef const cg = ctx.CGContext;
                                                    if (cg != nullptr)
                                                    {
                                                        CGContextSetBlendMode(cg, kCGBlendModeSourceIn);
                                                        CGContextSetFillColorWithColor(cg, explicit_cancel_col.CGColor);
                                                        CGContextFillRect(cg,
                                                                          CGRectMake(0.0, 0.0, sz.width, sz.height));
                                                    }
                                                }] imageWithRenderingMode:UIImageRenderingModeAlwaysOriginal];
                                            UIImageView* const overlay =
                                                [[UIImageView alloc] initWithImage:colored_img];
                                            overlay.contentMode = UIViewContentModeScaleAspectFit;
                                            overlay.tag = kCancelOverlayTag;
                                            overlay.userInteractionEnabled = NO;
                                            overlay.translatesAutoresizingMaskIntoConstraints = NO;
                                            [cbtn.superview addSubview:overlay];
                                            [NSLayoutConstraint activateConstraints:@[
                                                [overlay.centerXAnchor constraintEqualToAnchor:cbtn.centerXAnchor],
                                                [overlay.centerYAnchor constraintEqualToAnchor:cbtn.centerYAnchor],
                                                [overlay.widthAnchor constraintEqualToConstant:sz.width],
                                                [overlay.heightAnchor constraintEqualToConstant:sz.height],
                                            ]];
                                            [cbtn.superview layoutIfNeeded];
                                            applied_ios26_overlay = true;
                                        }
                                    }
                                }
                            }
                            UIColor* const btn_tint =
                                applied_ios26_overlay
                                    ? (is_dark ? [UIColor colorWithWhite:0.34 alpha:1.0]
                                               : [UIColor colorWithWhite:0.78 alpha:1.0])
                                    : x_col;
                            if (btn_tint != nil)
                            {
                                [cbtn setTitleColor:btn_tint forState:UIControlStateNormal];
                                [cbtn setTitleColor:btn_tint forState:UIControlStateHighlighted];
                                [cbtn setTitleColor:btn_tint forState:UIControlStateDisabled];
                                cbtn.tintColor = btn_tint;
                                BOOL has_cfg_img = NO;
                                if (@available(iOS 15.0, *))
                                {
                                    if (cbtn.configuration != nil)
                                    {
                                        UIButtonConfiguration* const cfg = [cbtn.configuration copy];
                                        cfg.baseForegroundColor = btn_tint;
                                        cfg.imageColorTransformer = ^UIColor*(UIColor* /*orig*/) {
                                            return btn_tint;
                                        };
                                        has_cfg_img = (cfg.image != nil);
                                        cbtn.configuration = cfg;
                                        [cbtn updateConfiguration];
                                        [cbtn layoutIfNeeded];
                                    }
                                }
                                if ([cbtn imageForState:UIControlStateNormal] != nil || has_cfg_img)
                                {
                                    cbtn.imageView.tintColor = btn_tint;
                                }
                                std::vector<UIView*> btn_stack;
                                btn_stack.push_back(cbtn);
                                while (!btn_stack.empty())
                                {
                                    UIView* const bcur = btn_stack.back();
                                    btn_stack.pop_back();
                                    for (UIView* bsub in bcur.subviews)
                                    {
                                        if ([bsub isKindOfClass:[UIImageView class]])
                                        {
                                            UIImageView* const iv = static_cast<UIImageView*>(bsub);
                                            iv.tintColor = btn_tint;
                                            if (iv.image != nil)
                                            {
                                                iv.image = [iv.image
                                                    imageWithTintColor:btn_tint
                                                         renderingMode:UIImageRenderingModeAlwaysOriginal];
                                            }
                                        }
                                        else
                                        {
                                            btn_stack.push_back(bsub);
                                        }
                                    }
                                }
                            }
                            const CGFloat cbtn_h = cbtn.bounds.size.height;
                            const CGFloat r = std::min(cbtn.bounds.size.width, cbtn_h) * 0.5;
                            const bool is_tall_btn = (cbtn_h > 60.0);
                            if (is_dark)
                            {
                                cbtn.backgroundColor =
                                    [UIColor colorWithWhite:(is_tall_btn ? (26.0 / 255.0) : (19.0 / 255.0)) alpha:1.0];
                                cbtn.layer.borderWidth = 0.0;
                                cbtn.layer.borderColor = nil;
                                cbtn.layer.masksToBounds = YES;
                                cbtn.layer.cornerRadius = (r > 1.0) ? r : 22.0;
                                cbtn.layer.cornerCurve = kCACornerCurveContinuous;
                                if (cbtn_h > 1.0 && cbtn.bounds.size.width > 1.0)
                                {
                                    const CGFloat c_scale = cbtn.traitCollection.displayScale > 0.0
                                                                ? cbtn.traitCollection.displayScale
                                                                : ((cbtn.window != nil && cbtn.window.windowScene != nil)
                                                                       ? cbtn.window.windowScene.screen.scale
                                                                       : natui_uikit_detail::native_display_scale());
                                    NSMutableArray<CALayer*>* const stale_rims = [NSMutableArray array];
                                    CALayer* rim_img_layer = nil;
                                    for (CALayer* sub in cbtn.layer.sublayers)
                                    {
                                        if ([sub.name isEqualToString:@"natui_cbtn_rim_img"])
                                        {
                                            rim_img_layer = sub;
                                        }
                                        else if ([sub.name isEqualToString:@"natui_cbtn_rim_0"] ||
                                                 [sub.name isEqualToString:@"natui_cbtn_rim_1"] ||
                                                 [sub.name isEqualToString:@"natui_cbtn_rim_2"] ||
                                                 [sub.name isEqualToString:@"natui_cbtn_light_rim_wrap"])
                                        {
                                            [stale_rims addObject:sub];
                                        }
                                    }
                                    for (CALayer* st in stale_rims)
                                    {
                                        [st removeFromSuperlayer];
                                    }
                                    if (rim_img_layer == nil)
                                    {
                                        rim_img_layer = [CALayer layer];
                                        rim_img_layer.name = @"natui_cbtn_rim_img";
                                        rim_img_layer.zPosition = 100.0;
                                        [cbtn.layer addSublayer:rim_img_layer];
                                    }
                                    rim_img_layer.frame = cbtn.bounds;
                                    rim_img_layer.contentsScale = std::max<CGFloat>(1.0, c_scale);
                                    UIImage* const rim_img =
                                        create_ios26_dark_glass_rim_image(cbtn.bounds.size, c_scale, is_tall_btn);
                                    rim_img_layer.contents = (__bridge id)rim_img.CGImage;
                                }
                            }
                            else if (@available(iOS 26.0, *))
                            {
                                CALayer* stale_img = nil;
                                for (CALayer* sub in cbtn.layer.sublayers)
                                {
                                    if ([sub.name isEqualToString:@"natui_cbtn_rim_img"])
                                    {
                                        stale_img = sub;
                                        break;
                                    }
                                }
                                if (stale_img != nil)
                                {
                                    [stale_img removeFromSuperlayer];
                                }
                                if (cbtn_h > 1.0)
                                {
                                    cbtn.backgroundColor =
                                        [UIColor colorWithWhite:(is_tall_btn ? (251.0 / 255.0) : (253.0 / 255.0))
                                                          alpha:1.0];
                                    cbtn.layer.cornerRadius = r;
                                    cbtn.layer.cornerCurve = kCACornerCurveContinuous;
                                    cbtn.layer.masksToBounds = NO;
                                    cbtn.layer.shadowColor = [UIColor blackColor].CGColor;
                                    cbtn.layer.shadowOpacity = is_tall_btn ? 0.125F : 0.095F;
                                    cbtn.layer.shadowRadius = is_tall_btn ? 20.5 : 20.0;
                                    cbtn.layer.shadowOffset = CGSizeMake(0.0, is_tall_btn ? 9.0 : 8.5);
                                    CGPathRef const cap_path =
                                        natui_uikit_detail::create_continuous_capsule_path(cbtn.bounds);
                                    cbtn.layer.shadowPath = cap_path;
                                    const CGFloat cbtn_w = cbtn.bounds.size.width;
                                    if (cbtn_w > 1.0)
                                    {
                                        CALayer* rim_wrap = nil;
                                        for (CALayer* sub in cbtn.layer.sublayers)
                                        {
                                            if ([sub.name isEqualToString:@"natui_cbtn_light_rim_wrap"])
                                            {
                                                rim_wrap = sub;
                                                break;
                                            }
                                        }
                                        if (rim_wrap == nil)
                                        {
                                            rim_wrap = [CALayer layer];
                                            rim_wrap.name = @"natui_cbtn_light_rim_wrap";
                                            rim_wrap.zPosition = 50.0;
                                            [cbtn.layer addSublayer:rim_wrap];
                                        }
                                        const CGFloat c_scale = std::max<CGFloat>(
                                            1.0, cbtn.traitCollection.displayScale > 0.0
                                                     ? cbtn.traitCollection.displayScale
                                                     : ((cbtn.window != nil && cbtn.window.windowScene != nil)
                                                            ? cbtn.window.windowScene.screen.scale
                                                            : natui_uikit_detail::native_display_scale()));
                                        const CGFloat c_px = 1.0 / c_scale;
                                        rim_wrap.frame = cbtn.bounds;
                                        rim_wrap.contentsScale = c_scale;
                                        CAShapeLayer* cap_mask =
                                            ([rim_wrap.mask.name isEqualToString:@"natui_cbtn_light_mask"] &&
                                             [rim_wrap.mask isKindOfClass:[CAShapeLayer class]])
                                                ? static_cast<CAShapeLayer*>(rim_wrap.mask)
                                                : [CAShapeLayer layer];
                                        cap_mask.name = @"natui_cbtn_light_mask";
                                        cap_mask.frame = cbtn.bounds;
                                        cap_mask.contentsScale = c_scale;
                                        cap_mask.fillColor = [UIColor blackColor].CGColor;
                                        cap_mask.path = cap_path;
                                        rim_wrap.mask = cap_mask;
                                        const std::array<CGFloat, 3> rim_whites =
                                            is_tall_btn ? std::array<CGFloat, 3>{1.0, 1.0, 252.0 / 255.0}
                                                        : std::array<CGFloat, 3>{1.0, 1.0, 254.0 / 255.0};
                                        for (std::size_t ri = 0; ri < 3U; ++ri)
                                        {
                                            NSString* const rname =
                                                [NSString stringWithFormat:@"natui_cbtn_lrim_%zu", ri];
                                            CAShapeLayer* rim = nil;
                                            for (CALayer* sub in rim_wrap.sublayers)
                                            {
                                                if ([sub.name isEqualToString:rname] &&
                                                    [sub isKindOfClass:[CAShapeLayer class]])
                                                {
                                                    rim = static_cast<CAShapeLayer*>(sub);
                                                    break;
                                                }
                                            }
                                            if (rim == nil)
                                            {
                                                rim = [CAShapeLayer layer];
                                                rim.name = rname;
                                                rim.fillColor = nil;
                                                [rim_wrap addSublayer:rim];
                                            }
                                            const CGFloat inset =
                                                (ri == 0U) ? 0.0 : (c_px * (static_cast<CGFloat>(ri) + 0.5));
                                            const CGRect rr =
                                                CGRectMake(inset, inset, std::max<CGFloat>(0.0, cbtn_w - 2.0 * inset),
                                                           std::max<CGFloat>(0.0, cbtn_h - 2.0 * inset));
                                            rim.frame = cbtn.bounds;
                                            rim.lineWidth = (ri == 0U) ? (c_px * 2.0) : c_px;
                                            rim.strokeColor = [UIColor colorWithWhite:rim_whites[ri] alpha:1.0].CGColor;
                                            CGPathRef const rim_p =
                                                natui_uikit_detail::create_continuous_capsule_path(rr);
                                            rim.path = rim_p;
                                            CGPathRelease(rim_p);
                                        }
                                    }
                                    CGPathRelease(cap_path);
                                }
                            }
                        }
                        else
                        {
                            stack.push_back(sub);
                        }
                    }
                }
            }
#endif
            void apply_search_bar_icon_tint(UISearchBar* sb) const
            {
                if (sb == nil || context_ == nullptr)
                {
                    return;
                }
                if (context_->dark_theme)
                {
#if TARGET_OS_MACCATALYST
                    UIColor* const icon_col = [UIColor whiteColor];
                    UIColor* const clear_col = [UIColor colorWithWhite:(224.0 / 255.0) alpha:1.0];
#else
                    UIColor* const icon_col = [UIColor colorWithWhite:0.95 alpha:1.0];
                    UIColor* const clear_col = [UIColor whiteColor];
#endif
                    if (sb.searchTextField.leftView != nil)
                    {
                        sb.searchTextField.leftView.tintColor = icon_col;
                    }
                    for (UIView* sub in sb.searchTextField.subviews)
                    {
                        if ([sub isKindOfClass:[UIButton class]])
                        {
                            UIButton* const cb = static_cast<UIButton*>(sub);
                            cb.tintColor = clear_col;
                            UIImage* const img = [cb imageForState:UIControlStateNormal];
                            if (img != nil && img.renderingMode != UIImageRenderingModeAlwaysTemplate)
                            {
                                [cb setImage:[img imageWithRenderingMode:UIImageRenderingModeAlwaysTemplate]
                                    forState:UIControlStateNormal];
                            }
                        }
                    }
                    return;
                }
#if TARGET_OS_MACCATALYST
                UIColor* const left_col = [UIColor blackColor];
                if (sb.searchTextField.leftView != nil)
                {
                    sb.searchTextField.leftView.tintColor = left_col;
                }
                UIColor* const clear_col = [UIColor colorWithRed:(37.0 / 255.0)
                                                           green:(37.0 / 255.0)
                                                            blue:(37.0 / 255.0)
                                                           alpha:1.0];
                for (UIView* sub in sb.searchTextField.subviews)
                {
                    if ([sub isKindOfClass:[UIButton class]])
                    {
                        UIButton* const cb = static_cast<UIButton*>(sub);
                        cb.tintColor = clear_col;
                        UIImage* const img = [cb imageForState:UIControlStateNormal];
                        if (img != nil && img.renderingMode != UIImageRenderingModeAlwaysTemplate)
                        {
                            [cb setImage:[img imageWithRenderingMode:UIImageRenderingModeAlwaysTemplate]
                                forState:UIControlStateNormal];
                        }
                    }
                }
#endif
            }
            void apply_button_content_edge_insets(UIButton* btn, const ui::node& owner) const
            {
                if (btn == nil)
                {
                    return;
                }
                const gfx::thickness base =
                    (kind_ == core::control_kind::button && !owner.is_prop_set(core::prop_id::padding))
                        ? gfx::thickness{12.0, 7.0, 12.0, 7.0}
                        : owner.padding();
                const double extra = (kind_ == core::control_kind::button)
                                         ? std::floor(std::max(0.0, owner.get<double>(core::prop_id::border_width)))
                                         : 0.0;
                double left = base.left + extra;
                double right = base.right + extra;
                const double top = (base.top + extra == 0.0) ? 0.00001 : (base.top + extra);
                const double bottom = (base.bottom + extra == 0.0) ? 0.00001 : (base.bottom + extra);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
                if (kind_ == core::control_kind::button && [btn imageForState:UIControlStateNormal] != nil &&
                    !owner.text().empty())
                {
                    btn.imageEdgeInsets = UIEdgeInsetsMake(0.0, -5.0, 0.0, 5.0);
                    btn.titleEdgeInsets = UIEdgeInsetsMake(0.0, 5.0, 0.0, -5.0);
                    left += 5.0;
                    right += 5.0;
                }
                else if (kind_ == core::control_kind::button)
                {
                    btn.imageEdgeInsets = UIEdgeInsetsZero;
                    btn.titleEdgeInsets = UIEdgeInsetsZero;
                }
                else if (kind_ == core::control_kind::image_button)
                {
                    const CGFloat bw_i =
                        static_cast<CGFloat>(std::floor(std::max(0.0, owner.get<double>(core::prop_id::border_width))));
                    btn.imageEdgeInsets = UIEdgeInsetsMake(bw_i, bw_i, bw_i, bw_i);
                    btn.titleEdgeInsets = UIEdgeInsetsZero;
                }
                btn.contentEdgeInsets =
                    UIEdgeInsetsMake(static_cast<CGFloat>(top), static_cast<CGFloat>(left),
                                     static_cast<CGFloat>(bottom), static_cast<CGFloat>(right));
#pragma clang diagnostic pop
            }

            void apply_background_and_paint(const ui::node& owner)
            {
                if (kind_ == core::control_kind::border || kind_ == core::control_kind::box_view)
                {
                    border_bg_color_ = nil;
                }
                if (gradient_layer_ != nil)
                {
                    [gradient_layer_ removeFromSuperlayer];
                    gradient_layer_ = nil;
                }

                const auto& bg_paint = owner.get<gfx::paint>(core::prop_id::background);
#if !TARGET_OS_MACCATALYST
                if ((kind_ == core::control_kind::date_picker || kind_ == core::control_kind::time_picker) &&
                    [view_ isKindOfClass:[UITextField class]])
                {
                    UITextField* const tf = static_cast<UITextField*>(view_);
                    const bool has_custom_bg = !std::holds_alternative<std::monostate>(bg_paint) ||
                                               owner.is_prop_set(core::prop_id::background_color);
                    if (has_custom_bg)
                    {
                        const bool is_dark_tf = (context_ != nullptr && context_->dark_theme);
                        const bool has_paint_bg = !std::holds_alternative<std::monostate>(bg_paint);
                        if (is_dark_tf)
                        {
                            tf.borderStyle = UITextBorderStyleNone;
                            tf.layer.borderWidth = 0.0;
                            tf.layer.borderColor = nil;
                            tf.layer.cornerRadius = has_paint_bg ? 0.0 : 5.0;
                            tf.layer.cornerCurve = kCACornerCurveContinuous;
                            tf.layer.masksToBounds = NO;
                            if (has_paint_bg)
                            {
                                tf.backgroundColor = [UIColor clearColor];
                            }
                            if ([tf isKindOfClass:[NatuiTextField class]])
                            {
                                static_cast<NatuiTextField*>(tf).natuiBorderColor =
                                    [UIColor colorWithWhite:1.0 alpha:0.20];
                            }
                            if (tf.leftView == nil)
                            {
                                tf.leftView = [[UIView alloc] initWithFrame:CGRectMake(0.0, 0.0, 7.0, 1.0)];
                                tf.leftViewMode = UITextFieldViewModeAlways;
                            }
                            if (tf.rightView == nil)
                            {
                                tf.rightView = [[UIView alloc] initWithFrame:CGRectMake(0.0, 0.0, 7.0, 1.0)];
                                tf.rightViewMode = UITextFieldViewModeAlways;
                            }
                        }
                        else
                        {
                            configure_uikit_text_field_default(tf, context_);
                            tf.layer.masksToBounds = NO;
                            if (has_paint_bg)
                            {
                                tf.backgroundColor = [UIColor clearColor];
                                tf.layer.cornerRadius = 0.0;
                            }
                        }
                    }
                    else
                    {
                        configure_uikit_text_field_default(tf, context_);
                        if (!tf.enabled)
                        {
                            const bool is_dark_tf = (context_ != nullptr && context_->dark_theme);
                            tf.backgroundColor = is_dark_tf ? [UIColor colorWithWhite:5.0 / 255.0 alpha:1.0]
                                                            : [UIColor colorWithWhite:250.0 / 255.0 alpha:1.0];
                            if ([tf isKindOfClass:[NatuiTextField class]])
                            {
                                static_cast<NatuiTextField*>(tf).natuiBorderColor = is_dark_tf
                                    ? [UIColor colorWithWhite:1.0 alpha:0.172]
                                    : [UIColor colorWithWhite:0.0 alpha:0.172];
                            }
                        }
                        return;
                    }
                }
#endif
                if (const auto* lg = std::get_if<gfx::linear_gradient_paint>(&bg_paint))
                {
#if TARGET_OS_MACCATALYST
                    if (kind_ == core::control_kind::time_picker || kind_ == core::control_kind::date_picker)
                    {
                        CAGradientLayer* const cgl = [CAGradientLayer layer];
                        cgl.zPosition = -1000.0;
                        cgl.contentsScale = natui_uikit_detail::native_display_scale();
                        cgl.startPoint =
                            CGPointMake(static_cast<CGFloat>(lg->start.x), static_cast<CGFloat>(lg->start.y));
                        cgl.endPoint = CGPointMake(static_cast<CGFloat>(lg->end.x), static_cast<CGFloat>(lg->end.y));
                        NSMutableArray* const cg_colors = [NSMutableArray arrayWithCapacity:lg->stops.size()];
                        NSMutableArray<NSNumber*>* const locs = [NSMutableArray arrayWithCapacity:lg->stops.size()];
                        for (const auto& s : lg->stops)
                        {
                            [cg_colors addObject:(__bridge id)to_ui_color(s.value).CGColor];
                            [locs addObject:@(s.offset)];
                        }
                        cgl.colors = cg_colors;
                        cgl.locations = locs;
                        cgl.frame = view_.bounds;
                        [view_.layer insertSublayer:cgl atIndex:0];
                        gradient_layer_ = cgl;
                        view_.backgroundColor = [UIColor clearColor];
                        return;
                    }
#endif
                    NatuiGradientLayer* const gl = [NatuiGradientLayer layer];
                    gl.isRadial = NO;
                    gl.zPosition = -1000.0;
                    gl.contentsScale = natui_uikit_detail::native_display_scale();
                    gl.needsDisplayOnBoundsChange = YES;
                    gl.startPoint = CGPointMake(static_cast<CGFloat>(lg->start.x), static_cast<CGFloat>(lg->start.y));
                    gl.endPoint = CGPointMake(static_cast<CGFloat>(lg->end.x), static_cast<CGFloat>(lg->end.y));
                    NSMutableArray<UIColor*>* const colors = [NSMutableArray arrayWithCapacity:lg->stops.size()];
                    NSMutableArray<NSNumber*>* const locs = [NSMutableArray arrayWithCapacity:lg->stops.size()];
                    for (const auto& s : lg->stops)
                    {
                        [colors addObject:to_ui_color(s.value)];
                        [locs addObject:@(s.offset)];
                    }
                    gl.stopColors = colors;
                    gl.stopOffsets = locs;
                    gl.frame = view_.bounds;
                    [gl setNeedsDisplay];
                    [view_.layer insertSublayer:gl atIndex:0];
                    gradient_layer_ = gl;
                    view_.backgroundColor = [UIColor clearColor];
                    return;
                }
                if (const auto* rg = std::get_if<gfx::radial_gradient_paint>(&bg_paint))
                {
                    NatuiGradientLayer* const gl = [NatuiGradientLayer layer];
                    gl.isRadial = YES;
                    gl.zPosition = -1000.0;
                    gl.contentsScale = natui_uikit_detail::native_display_scale();
                    gl.needsDisplayOnBoundsChange = YES;
                    gl.startPoint = CGPointMake(static_cast<CGFloat>(rg->center.x), static_cast<CGFloat>(rg->center.y));
                    gl.radiusRatio = static_cast<CGFloat>(rg->radius);
                    NSMutableArray<UIColor*>* const colors = [NSMutableArray arrayWithCapacity:rg->stops.size()];
                    NSMutableArray<NSNumber*>* const locs = [NSMutableArray arrayWithCapacity:rg->stops.size()];
                    for (const auto& s : rg->stops)
                    {
                        [colors addObject:to_ui_color(s.value)];
                        [locs addObject:@(s.offset)];
                    }
                    gl.stopColors = colors;
                    gl.stopOffsets = locs;
                    gl.frame = view_.bounds;
                    [gl setNeedsDisplay];
                    [view_.layer insertSublayer:gl atIndex:0];
                    gradient_layer_ = gl;
                    view_.backgroundColor = [UIColor clearColor];
                    return;
                }
                if (const auto sc = gfx::try_solid_color(bg_paint))
                {
                    UIColor* const ui_sc = to_ui_color(*sc);
                    if (kind_ == core::control_kind::radio_button && owner.children().empty() &&
                        [view_ isKindOfClass:[NatuiRadioButton class]])
                    {
                        NatuiRadioButton* const rb = static_cast<NatuiRadioButton*>(view_);
                        rb.borderFillColor = (sc->a > 0.0F) ? ui_sc : nil;
                        view_.backgroundColor = [UIColor clearColor];
                        [rb setNeedsDisplay];
                        return;
                    }
                    if (kind_ == core::control_kind::border)
                    {
                        border_bg_color_ = ui_sc;
                    }
#if TARGET_OS_MACCATALYST
                    if ((kind_ == core::control_kind::date_picker || kind_ == core::control_kind::time_picker) &&
                        sc->a > 0.0F)
                    {
                        NatuiGradientLayer* const gl = [NatuiGradientLayer layer];
                        gl.isRadial = NO;
                        gl.zPosition = -1000.0;
                        gl.contentsScale = natui_uikit_detail::native_display_scale();
                        gl.needsDisplayOnBoundsChange = YES;
                        gl.startPoint = CGPointMake(0.0, 0.0);
                        gl.endPoint = CGPointMake(1.0, 0.0);
                        gl.stopColors = @[ ui_sc, ui_sc ];
                        gl.stopOffsets = @[ @(0.0), @(1.0) ];
                        gl.frame = view_.bounds;
                        [gl setNeedsDisplay];
                        [view_.layer insertSublayer:gl atIndex:0];
                        gradient_layer_ = gl;
                        view_.backgroundColor = [UIColor clearColor];
                        return;
                    }
#endif
                    view_.backgroundColor = ui_sc;
#if TARGET_OS_MACCATALYST
                    if (kind_ == core::control_kind::search_bar && [view_ isKindOfClass:[UISearchBar class]] &&
                        sc->a > 0.0F)
                    {
                        UISearchBar* const sb = static_cast<UISearchBar*>(view_);
                        const bool is_dark = (context_ != nullptr && context_->dark_theme);
                        sb.searchTextField.backgroundColor =
                            is_dark ? [UIColor colorWithWhite:1.0 alpha:0.06] : [UIColor colorWithWhite:1.0 alpha:0.43];
                    }
#else
                    if (kind_ == core::control_kind::search_bar && [view_ isKindOfClass:[UISearchBar class]] &&
                        sc->a > 0.0F)
                    {
                        UISearchBar* const sb = static_cast<UISearchBar*>(view_);
                        const bool is_dark = (context_ != nullptr && context_->dark_theme);
                        sb.searchTextField.backgroundColor =
                            is_dark ? [UIColor colorWithWhite:0.0 alpha:0.292] : [UIColor colorWithWhite:1.0 alpha:0.74];
                        sb.searchTextField.layer.cornerRadius = 18.0;
                        if (@available(iOS 26.0, *))
                        {
                            sb.searchTextField.layer.cornerCurve = kCACornerCurveContinuous;
                        }
                        else
                        {
                            sb.searchTextField.layer.cornerCurve = kCACornerCurveCircular;
                        }
                        if (is_dark)
                        {
                            sb.searchTextField.layer.borderWidth = 0.0;
                        }
                        sb.searchTextField.layer.masksToBounds = YES;
                    }
#endif
                    return;
                }

                if (kind_ == core::control_kind::box_view)
                {
                    const auto col = owner.get<gfx::color>(core::prop_id::color);
                    if (col.a > 0.0F || owner.is_prop_set(core::prop_id::color))
                    {
                        UIColor* const ui_col = to_ui_color(col);
                        border_bg_color_ = ui_col;
                        view_.backgroundColor = ui_col;
                        return;
                    }
                }
                if (owner.is_prop_set(core::prop_id::background_color))
                {
                    const auto bc = owner.get<gfx::color>(core::prop_id::background_color);
                    UIColor* const ui_bc = to_ui_color(bc);
                    if (kind_ == core::control_kind::radio_button && owner.children().empty() &&
                        [view_ isKindOfClass:[NatuiRadioButton class]])
                    {
                        NatuiRadioButton* const rb = static_cast<NatuiRadioButton*>(view_);
                        rb.borderFillColor = (bc.a > 0.0F) ? ui_bc : nil;
                        view_.backgroundColor = [UIColor clearColor];
                        [rb setNeedsDisplay];
                        return;
                    }
                    if (kind_ == core::control_kind::border || kind_ == core::control_kind::box_view)
                    {
                        border_bg_color_ = ui_bc;
                    }
#if TARGET_OS_MACCATALYST
                    if ((kind_ == core::control_kind::date_picker || kind_ == core::control_kind::time_picker) &&
                        bc.a > 0.0F)
                    {
                        NatuiGradientLayer* const gl = [NatuiGradientLayer layer];
                        gl.isRadial = NO;
                        gl.zPosition = -1000.0;
                        gl.contentsScale = natui_uikit_detail::native_display_scale();
                        gl.needsDisplayOnBoundsChange = YES;
                        gl.startPoint = CGPointMake(0.0, 0.0);
                        gl.endPoint = CGPointMake(1.0, 0.0);
                        gl.stopColors = @[ ui_bc, ui_bc ];
                        gl.stopOffsets = @[ @(0.0), @(1.0) ];
                        gl.frame = view_.bounds;
                        [gl setNeedsDisplay];
                        [view_.layer insertSublayer:gl atIndex:0];
                        gradient_layer_ = gl;
                        view_.backgroundColor = [UIColor clearColor];
                        return;
                    }
#endif
                    view_.backgroundColor = ui_bc;
#if TARGET_OS_MACCATALYST
                    if (kind_ == core::control_kind::search_bar && [view_ isKindOfClass:[UISearchBar class]] &&
                        bc.a > 0.0F)
                    {
                        UISearchBar* const sb = static_cast<UISearchBar*>(view_);
                        const bool is_dark = (context_ != nullptr && context_->dark_theme);
                        sb.searchTextField.backgroundColor =
                            is_dark ? [UIColor colorWithWhite:1.0 alpha:0.06] : [UIColor colorWithWhite:1.0 alpha:0.43];
                    }
#else
                    if (kind_ == core::control_kind::search_bar && [view_ isKindOfClass:[UISearchBar class]] &&
                        bc.a > 0.0F)
                    {
                        UISearchBar* const sb = static_cast<UISearchBar*>(view_);
                        const bool is_dark = (context_ != nullptr && context_->dark_theme);
                        sb.searchTextField.backgroundColor =
                            is_dark ? [UIColor colorWithWhite:0.0 alpha:0.292] : [UIColor colorWithWhite:1.0 alpha:0.74];
                        sb.searchTextField.layer.cornerRadius = 18.0;
                        if (@available(iOS 26.0, *))
                        {
                            sb.searchTextField.layer.cornerCurve = kCACornerCurveContinuous;
                        }
                        else
                        {
                            sb.searchTextField.layer.cornerCurve = kCACornerCurveCircular;
                        }
                        if (is_dark)
                        {
                            sb.searchTextField.layer.borderWidth = 0.0;
                        }
                        sb.searchTextField.layer.masksToBounds = YES;
                    }
#endif
                    return;
                }
                if (owner.get<bool>(core::prop_id::is_selected))
                {
                    view_.backgroundColor = resolve_system_color([UIColor systemGrayColor], context_);
                    return;
                }
                if (kind_ == core::control_kind::entry || kind_ == core::control_kind::picker)
                {
                    const bool is_dark = (context_ != nullptr && context_->dark_theme);
                    view_.backgroundColor = is_dark ? [UIColor blackColor] : nil;
                    return;
                }
                if (kind_ == core::control_kind::content_page || kind_ == core::control_kind::frame)
                {
                    view_.backgroundColor = resolve_system_color([UIColor systemBackgroundColor], context_);
                }
                else
                {
                    view_.backgroundColor = [UIColor clearColor];
                }
            }

            void update_border_stroke(const ui::node& owner)
            {
                stroke_shape_ = owner.get<core::geometry_ref>(core::prop_id::stroke_shape);
                stroke_thickness_ = std::max(0.0, owner.get<double>(core::prop_id::stroke_thickness));
                const auto& stroke_paint = owner.get<gfx::paint>(core::prop_id::stroke);
                const auto sc = gfx::try_solid_color(stroke_paint);
                if (!sc.has_value() || sc->a <= 0.0F)
                {
                    if (border_layer_ != nil)
                    {
                        border_layer_.mask = nil;
                        [border_layer_ removeFromSuperlayer];
                        border_layer_ = nil;
                    }
                    border_clip_mask_ = nil;
                    return;
                }
                if (border_layer_ == nil)
                {
                    border_layer_ = [CAShapeLayer layer];
                    border_layer_.contentsScale = natui_uikit_detail::native_display_scale();
                    border_layer_.fillColor = nil;
                    border_layer_.zPosition = 1000.0;
                    [view_.layer addSublayer:border_layer_];
                }
                border_layer_.strokeColor = to_ui_color(*sc).CGColor;
                border_layer_.lineWidth = static_cast<CGFloat>(stroke_thickness_);
                const auto& dashes = owner.get<core::double_list>(core::prop_id::stroke_dash_array);
                if (!dashes.empty())
                {
                    NSMutableArray<NSNumber*>* const arr = [NSMutableArray arrayWithCapacity:dashes.size()];
                    const double scale_w = std::max(1.0, stroke_thickness_);
                    for (const double d : dashes)
                    {
                        [arr addObject:@(std::max(0.0, d) * scale_w)];
                    }
                    border_layer_.lineDashPattern = arr;
                    border_layer_.lineDashPhase =
                        static_cast<CGFloat>(owner.get<double>(core::prop_id::stroke_dash_offset) * scale_w);
                }
                else
                {
                    border_layer_.lineDashPattern = nil;
                    border_layer_.lineDashPhase = 0.0;
                }
            }

            void apply_label_text(const ui::node& owner, NatuiLabel* lbl, UIFont* base_font, UIColor* base_color)
            {
                const auto& spans = owner.get<core::formatted_text_spans>(core::prop_id::formatted_text);
                const double base_kern = owner.get<double>(core::prop_id::character_spacing);
                const auto base_dec = owner.get<core::text_decorations>(core::prop_id::text_decorations_prop);
                const double base_sz = owner.get<double>(core::prop_id::font_size);
                const auto base_attr = owner.get<core::font_attributes>(core::prop_id::font_attributes);
                const auto& base_family = owner.get<std::string>(core::prop_id::font_family);

                NSMutableParagraphStyle* const pstyle = [[NSMutableParagraphStyle alloc] init];
                pstyle.alignment = lbl.textAlignment;
                pstyle.lineBreakMode = lbl.lineBreakMode;

                if (!spans.empty())
                {
                    NSMutableAttributedString* const mas = [[NSMutableAttributedString alloc] init];
                    for (const auto& sp : spans)
                    {
                        const double fsz = (sp.font_size > 0.0) ? sp.font_size : base_sz;
                        const auto fa =
                            (sp.font_attrs != core::font_attributes::none) ? sp.font_attrs : base_attr;
                        const std::string_view ff = !sp.font_family.empty() ? sp.font_family : base_family;
                        UIFont* const sp_font = make_ui_font(fsz, fa, ff);
                        UIColor* const sp_col =
                            (sp.text_color.a > 0.0F) ? to_ui_color(sp.text_color) : base_color;
                        NSMutableDictionary<NSAttributedStringKey, id>* const attrs =
                            [NSMutableDictionary dictionary];
                        if (sp_font != nil)
                        {
                            attrs[NSFontAttributeName] = sp_font;
                        }
                        if (sp_col != nil)
                        {
                            attrs[NSForegroundColorAttributeName] = sp_col;
                        }
                        attrs[NSParagraphStyleAttributeName] = pstyle;
                        if (sp.background_color.a > 0.0F)
                        {
                            attrs[NSBackgroundColorAttributeName] = to_ui_color(sp.background_color);
                        }
                        const double kern = (std::abs(sp.character_spacing) > 1e-6) ? sp.character_spacing : base_kern;
                        if (std::abs(kern) > 1e-6)
                        {
                            attrs[NSKernAttributeName] = @(kern);
                        }
                        const auto dec = static_cast<std::uint8_t>(sp.decorations) | static_cast<std::uint8_t>(base_dec);
                        if ((dec & static_cast<std::uint8_t>(core::text_decorations::underline)) != 0U)
                        {
                            attrs[NSUnderlineStyleAttributeName] = @(NSUnderlineStyleSingle);
                        }
                        if ((dec & static_cast<std::uint8_t>(core::text_decorations::strikethrough)) != 0U)
                        {
                            attrs[NSStrikethroughStyleAttributeName] = @(NSUnderlineStyleSingle);
                        }
                        NSAttributedString* const piece =
                            [[NSAttributedString alloc] initWithString:to_ns_string_checked(sp.text)
                                                            attributes:attrs];
                        [mas appendAttributedString:piece];
                    }
                    lbl.attributedText = mas;
                    return;
                }

                if (std::abs(base_kern) > 1e-6 || base_dec != core::text_decorations::none)
                {
                    NSMutableDictionary<NSAttributedStringKey, id>* const attrs = [NSMutableDictionary dictionary];
                    if (base_font != nil)
                    {
                        attrs[NSFontAttributeName] = base_font;
                    }
                    if (base_color != nil)
                    {
                        attrs[NSForegroundColorAttributeName] = base_color;
                    }
                    attrs[NSParagraphStyleAttributeName] = pstyle;
                    if (std::abs(base_kern) > 1e-6)
                    {
                        attrs[NSKernAttributeName] = @(base_kern);
                    }
                    if ((static_cast<std::uint8_t>(base_dec) &
                         static_cast<std::uint8_t>(core::text_decorations::underline)) != 0U)
                    {
                        attrs[NSUnderlineStyleAttributeName] = @(NSUnderlineStyleSingle);
                    }
                    if ((static_cast<std::uint8_t>(base_dec) &
                         static_cast<std::uint8_t>(core::text_decorations::strikethrough)) != 0U)
                    {
                        attrs[NSStrikethroughStyleAttributeName] = @(NSUnderlineStyleSingle);
                    }
                    lbl.attributedText =
                        [[NSAttributedString alloc] initWithString:to_ns_string_checked(owner.text()) attributes:attrs];
                    return;
                }

                lbl.text = to_ns_string_checked(owner.text());
            }

            void update_layer_geometry()
            {
                if (view_ == nil)
                {
                    return;
                }
                const CGRect b = view_.bounds;
                if (gradient_layer_ != nil)
                {
                    gradient_layer_.frame = b;
                    if (view_.layer.sublayers.firstObject != gradient_layer_)
                    {
                        [view_.layer insertSublayer:gradient_layer_ atIndex:0];
                    }
                    [gradient_layer_ setNeedsDisplay];
                }
                const bool asymmetric = (std::abs(corner_radius_.top_left - corner_radius_.top_right) > 1e-4) ||
                                        (std::abs(corner_radius_.top_left - corner_radius_.bottom_right) > 1e-4) ||
                                        (std::abs(corner_radius_.top_left - corner_radius_.bottom_left) > 1e-4);
                const bool any_radius = corner_radius_.top_left > 0.0 || corner_radius_.top_right > 0.0 ||
                                        corner_radius_.bottom_right > 0.0 || corner_radius_.bottom_left > 0.0;
                const core::geometry_spec* const custom_clip = clip_geom_.ptr.get();
                const core::geometry_spec* const custom_shape =
                    (kind_ == core::control_kind::border && stroke_shape_.ptr &&
                     stroke_shape_.ptr->kind != core::geometry_kind::round_rectangle)
                        ? stroke_shape_.ptr.get()
                        : nullptr;
                const bool is_custom_poly_border =
                    (kind_ == core::control_kind::border && custom_clip == nullptr && custom_shape != nullptr &&
                     (custom_shape->kind == core::geometry_kind::polygon ||
                      custom_shape->kind == core::geometry_kind::path_data));
                if (!is_custom_poly_border && poly_subview_masked_)
                {
                    for (UIView* sub in view_.subviews)
                    {
                        sub.layer.mask = nil;
                    }
                    poly_subview_masked_ = false;
                }
                const core::geometry_spec* const mask_geom = custom_clip != nullptr ? custom_clip : custom_shape;
                const bool border_shape_inset =
                    (kind_ == core::control_kind::border && border_layer_ != nil && b.size.width > 1.0 &&
                     b.size.height > 1.0 &&
                     (custom_shape == nullptr || custom_shape->kind == core::geometry_kind::rectangle ||
                      custom_shape->kind == core::geometry_kind::ellipse));
                const CGRect shape_b = border_shape_inset ? CGRectInset(b, 0.5, 0.5) : b;
                const auto create_border_rrect_path = [&](CGRect rect) -> CGPathRef {
                    if (border_shape_inset && CGRectEqualToRect(rect, shape_b) && b.size.width > 1.0 &&
                        b.size.height > 1.0)
                    {
                        CGPathRef const raw = create_rounded_rect_path(b, corner_radius_);
                        const CGFloat sx = shape_b.size.width / b.size.width;
                        const CGFloat sy = shape_b.size.height / b.size.height;
                        CGAffineTransform tr = CGAffineTransformMake(sx, 0.0, 0.0, sy, 0.5, 0.5);
                        CGPathRef const scaled = CGPathCreateCopyByTransformingPath(raw, &tr);
                        CGPathRelease(raw);
                        return scaled;
                    }
                    return create_rounded_rect_path(rect, corner_radius_);
                };
                const bool is_maui_ellipse_border =
                    (custom_shape != nullptr && custom_shape->kind == core::geometry_kind::ellipse &&
                     custom_shape->radius_x <= 0.0 && custom_shape->radius_y <= 0.0);
                const bool is_maui_rect_border =
                    (custom_shape == nullptr) ||
                    (custom_shape->kind == core::geometry_kind::rectangle && custom_shape->rect.width <= 0.0 &&
                     custom_shape->rect.height <= 0.0);
                const bool use_maui_rrect_layer =
                    (kind_ == core::control_kind::border && border_layer_ != nil &&
                     (is_maui_rect_border || is_maui_ellipse_border || is_custom_poly_border) &&
                     custom_clip == nullptr && !has_shadow_ &&
                     b.size.width > 1.0 && b.size.height > 1.0 && [view_ isKindOfClass:[NatuiBorderView class]]);
                if (use_maui_rrect_layer)
                {
#if !TARGET_OS_MACCATALYST
                    if (solid_border_bg_layer_ != nil)
                    {
                        [solid_border_bg_layer_ removeFromSuperlayer];
                        solid_border_bg_layer_ = nil;
                    }
#endif
                    view_.backgroundColor = [UIColor clearColor];
                    view_.layer.cornerRadius = 0.0;
                    view_.layer.masksToBounds = NO;
                    view_.layer.mask = nil;
                    border_layer_.hidden = YES;
                    border_layer_.mask = nil;
                    if (maui_border_layer_ == nil)
                    {
                        maui_border_layer_ = [NatuiBorderLayer layer];
                    }
                    maui_border_layer_.zPosition = 0.0;
                    NSArray<CALayer*>* const subs = view_.layer.sublayers;
                    if (subs == nil || subs.count == 0U || subs[0] != maui_border_layer_)
                    {
                        [maui_border_layer_ removeFromSuperlayer];
                        [view_.layer insertSublayer:maui_border_layer_ atIndex:0U];
                    }
                    maui_border_layer_.frame = b;
                    maui_border_layer_.contentsScale = natui_uikit_detail::native_display_scale();
                    const bool use_even_odd = is_custom_poly_border && custom_shape->rule == core::fill_rule::even_odd;
                    CGPathRef const outer_p =
                        is_custom_poly_border
                            ? natui_uikit_detail::build_geometry_cgpath(*custom_shape, b, 0.0)
                            : (is_maui_ellipse_border
                                   ? natui_uikit_detail::build_geometry_cgpath(*custom_shape, shape_b, 0.0)
                                   : create_border_rrect_path(shape_b));
                    maui_border_layer_.borderUseEvenOdd = use_even_odd ? YES : NO;
                    [maui_border_layer_ setClipPath:outer_p];
                    if (gradient_layer_ != nil && [gradient_layer_ isKindOfClass:[NatuiGradientLayer class]])
                    {
                        NatuiGradientLayer* const ngl = static_cast<NatuiGradientLayer*>(gradient_layer_);
                        ngl.hidden = YES;
                        maui_border_layer_.borderFillHasGradient = YES;
                        maui_border_layer_.borderFillIsRadial = ngl.isRadial;
                        maui_border_layer_.borderFillStartPoint = ngl.startPoint;
                        maui_border_layer_.borderFillEndPoint = ngl.endPoint;
                        maui_border_layer_.borderFillRadiusRatio = ngl.radiusRatio;
                        maui_border_layer_.borderFillStopColors = ngl.stopColors;
                        maui_border_layer_.borderFillStopOffsets = ngl.stopOffsets;
                        maui_border_layer_.borderFillColor = nil;
                    }
                    else
                    {
                        maui_border_layer_.borderFillHasGradient = NO;
                        maui_border_layer_.borderFillStopColors = nil;
                        maui_border_layer_.borderFillStopOffsets = nil;
                        maui_border_layer_.borderFillColor = border_bg_color_;
                    }
                    maui_border_layer_.borderStrokeColor = (border_layer_.strokeColor != nullptr)
                                                               ? [UIColor colorWithCGColor:border_layer_.strokeColor]
                                                               : nil;
                    maui_border_layer_.borderStrokeThickness = static_cast<CGFloat>(stroke_thickness_);
                    maui_border_layer_.borderStrokeDash = border_layer_.lineDashPattern;
                    maui_border_layer_.borderStrokeDashPhase = border_layer_.lineDashPhase;
                    [maui_border_layer_ setNeedsDisplay];

                    NatuiBorderView* const bv = static_cast<NatuiBorderView*>(view_);
                    const CGFloat st = static_cast<CGFloat>(stroke_thickness_);
                    if (is_custom_poly_border)
                    {
                        const CGAffineTransform tr = CGAffineTransformMakeTranslation(st, st);
                        CGPathRef const inner_p = CGPathCreateCopyByTransformingPath(outer_p, &tr);
                        bv.hasContentClipRect = NO;
                        bv.contentClipEvenOdd = use_even_odd ? YES : NO;
                        [bv setContentClipPath:inner_p];
                        CGPathRelease(inner_p);
                        [bv applyContentClipMask];
                        poly_subview_masked_ = false;
                        CGPathRelease(outer_p);
                        return;
                    }
                    CGPathRelease(outer_p);
                    bv.contentClipEvenOdd = NO;
                    const CGFloat clip_w = b.size.width - (2.0 * st);
                    const CGFloat clip_h = b.size.height - (2.0 * st);
                    if (clip_w > 1.0 && clip_h > 1.0)
                    {
                        const CGFloat inner_w = clip_w - st;
                        const CGFloat inner_h = clip_h - st;
                        CGPathRef inner_p = nullptr;
#if !TARGET_OS_MACCATALYST
                        constexpr CGFloat k_half_inset = 0.4987;
#else
                        constexpr CGFloat k_half_inset = 0.5;
#endif
                        constexpr CGFloat k_full_inset = 2.0 * k_half_inset;
                        if (is_maui_ellipse_border)
                        {
                            CGMutablePathRef const mp = CGPathCreateMutable();
                            natui_uikit_detail::append_maui_ellipse(
                                mp, CGRectMake(st + 0.5, st + 0.5, clip_w - 1.0, clip_h - 1.0));
                            inner_p = mp;
                        }
                        else if (inner_w > 0.0 && inner_h > 0.0)
                        {
                            const gfx::corner_radius icr{std::max(0.0, corner_radius_.top_left - stroke_thickness_),
                                                         std::max(0.0, corner_radius_.top_right - stroke_thickness_),
                                                         std::max(0.0, corner_radius_.bottom_left - stroke_thickness_),
                                                         std::max(0.0, corner_radius_.bottom_right - stroke_thickness_)};
                            CGPathRef const raw =
                                create_rounded_rect_path(CGRectMake(st * 0.5, st * 0.5, inner_w, inner_h), icr);
                            const CGFloat sx = (clip_w - k_full_inset) / inner_w;
                            const CGFloat sy = (clip_h - k_full_inset) / inner_h;
                            const CGFloat tx = (st + k_half_inset) - (sx * (st * 0.5));
                            const CGFloat ty = (st + k_half_inset) - (sy * (st * 0.5));
                            CGAffineTransform tr = CGAffineTransformMake(sx, 0.0, 0.0, sy, tx, ty);
                            inner_p = CGPathCreateCopyByTransformingPath(raw, &tr);
                            CGPathRelease(raw);
                        }
                        else
                        {
                            inner_p = CGPathCreateWithRect(
                                CGRectMake(st + k_half_inset, st + k_half_inset, clip_w - k_full_inset,
                                           clip_h - k_full_inset),
                                nullptr);
                        }
                        bv.hasContentClipRect = NO;
                        [bv setContentClipPath:inner_p];
                        CGPathRelease(inner_p);
                        [bv applyContentClipMask];
                    }
                    else
                    {
                        bv.hasContentClipRect = NO;
                        [bv setContentClipPath:nullptr];
                        [bv applyContentClipMask];
                    }
                    return;
                }
                const bool use_maui_box_layer =
                    (kind_ == core::control_kind::box_view && asymmetric && any_radius && custom_clip == nullptr &&
                     gradient_layer_ == nil && !has_shadow_ && border_bg_color_ != nil && b.size.width > 0.0 &&
                     b.size.height > 0.0);
                if (use_maui_box_layer)
                {
#if !TARGET_OS_MACCATALYST
                    if (solid_border_bg_layer_ != nil)
                    {
                        [solid_border_bg_layer_ removeFromSuperlayer];
                        solid_border_bg_layer_ = nil;
                    }
#endif
                    view_.backgroundColor = [UIColor clearColor];
                    view_.layer.cornerRadius = 0.0;
                    view_.layer.masksToBounds = NO;
                    view_.layer.mask = nil;
                    if (maui_border_layer_ == nil)
                    {
                        maui_border_layer_ = [NatuiBorderLayer layer];
                    }
                    maui_border_layer_.zPosition = 0.0;
                    NSArray<CALayer*>* const subs = view_.layer.sublayers;
                    if (subs == nil || subs.count == 0U || subs[0] != maui_border_layer_)
                    {
                        [maui_border_layer_ removeFromSuperlayer];
                        [view_.layer insertSublayer:maui_border_layer_ atIndex:0U];
                    }
                    maui_border_layer_.frame = b;
                    maui_border_layer_.contentsScale = natui_uikit_detail::native_display_scale();
                    CGPathRef const outer_p = create_rounded_rect_path(b, corner_radius_);
                    maui_border_layer_.borderUseEvenOdd = NO;
                    [maui_border_layer_ setClipPath:outer_p];
                    CGPathRelease(outer_p);
                    maui_border_layer_.borderFillHasGradient = NO;
                    maui_border_layer_.borderFillStopColors = nil;
                    maui_border_layer_.borderFillStopOffsets = nil;
                    maui_border_layer_.borderFillColor = border_bg_color_;
                    maui_border_layer_.borderStrokeColor = nil;
                    maui_border_layer_.borderStrokeThickness = 0.0;
                    maui_border_layer_.borderStrokeDash = nil;
                    maui_border_layer_.borderStrokeDashPhase = 0.0;
                    [maui_border_layer_ setNeedsDisplay];
                    return;
                }
                if (maui_border_layer_ != nil)
                {
                    [maui_border_layer_ setClipPath:nullptr];
                    [maui_border_layer_ removeFromSuperlayer];
                    maui_border_layer_ = nil;
                    if (kind_ == core::control_kind::box_view && border_bg_color_ != nil)
                    {
                        view_.backgroundColor = border_bg_color_;
                    }
                }
                if (border_layer_ != nil)
                {
                    border_layer_.hidden = NO;
                }
                if (gradient_layer_ != nil)
                {
                    gradient_layer_.hidden = NO;
                }
                if ([view_ isKindOfClass:[NatuiBorderView class]])
                {
                    [static_cast<NatuiBorderView*>(view_) setContentClipPath:nullptr];
                }

                if (is_custom_poly_border)
                {
                    view_.layer.cornerRadius = 0.0;
                    view_.layer.masksToBounds = NO;
                    view_.layer.mask = nil;
                    CGPathRef const outer_p = natui_uikit_detail::build_geometry_cgpath(*custom_shape, b, 0.0);
                    NSString* const rule = (custom_shape->rule == core::fill_rule::even_odd) ? kCAFillRuleEvenOdd
                                                                                             : kCAFillRuleNonZero;
                    if (border_layer_ != nil)
                    {
                        border_layer_.zPosition = 0.0;
                        const NSUInteger target_idx = (gradient_layer_ != nil) ? 1U : 0U;
                        NSArray<CALayer*>* const subs = view_.layer.sublayers;
                        if (subs == nil || target_idx >= subs.count || subs[target_idx] != border_layer_)
                        {
                            [border_layer_ removeFromSuperlayer];
                            [view_.layer insertSublayer:border_layer_ atIndex:target_idx];
                        }
                        border_layer_.fillColor = (border_bg_color_ != nil) ? border_bg_color_.CGColor : nil;
                        border_layer_.fillRule = rule;
                        view_.backgroundColor = [UIColor clearColor];
                        border_layer_.frame = b;
                        border_layer_.lineWidth = static_cast<CGFloat>(stroke_thickness_ * 2.0);
                        border_layer_.path = outer_p;
                        if (border_clip_mask_ == nil)
                        {
                            border_clip_mask_ = [CAShapeLayer layer];
                            border_clip_mask_.contentsScale = natui_uikit_detail::native_display_scale();
                            border_clip_mask_.fillColor = [UIColor blackColor].CGColor;
                            border_clip_mask_.strokeColor = nil;
                        }
                        border_clip_mask_.frame = b;
                        border_clip_mask_.fillRule = rule;
                        border_clip_mask_.path = outer_p;
                        border_layer_.mask = border_clip_mask_;
                    }
                    else if (mask_layer_ == nil)
                    {
                        mask_layer_ = [CAShapeLayer layer];
                        mask_layer_.contentsScale = natui_uikit_detail::native_display_scale();
                    }
                    if (border_layer_ == nil)
                    {
                        mask_layer_.frame = b;
                        mask_layer_.path = outer_p;
                        mask_layer_.fillRule = rule;
                        view_.layer.mask = mask_layer_;
                    }
                    else
                    {
                        for (UIView* sub in view_.subviews)
                        {
                            const CGRect sf = sub.frame;
                            const CGFloat dx = CGRectIsEmpty(sf)
                                                   ? 0.0
                                                   : (static_cast<CGFloat>(stroke_thickness_) - sf.origin.x);
                            const CGFloat dy = CGRectIsEmpty(sf)
                                                   ? 0.0
                                                   : (static_cast<CGFloat>(stroke_thickness_) - sf.origin.y);
                            const CGAffineTransform tr = CGAffineTransformMakeTranslation(dx, dy);
                            CGPathRef const sp = CGPathCreateCopyByTransformingPath(outer_p, &tr);
                            CAShapeLayer* sm = [sub.layer.mask isKindOfClass:[CAShapeLayer class]]
                                                   ? static_cast<CAShapeLayer*>(sub.layer.mask)
                                                   : [CAShapeLayer layer];
                            sm.frame = CGRectIsEmpty(sub.bounds) ? b : sub.bounds;
                            sm.contentsScale = natui_uikit_detail::native_display_scale();
                            sm.fillColor = [UIColor blackColor].CGColor;
                            sm.strokeColor = nil;
                            sm.fillRule = rule;
                            sm.path = sp;
                            sub.layer.mask = sm;
                            CGPathRelease(sp);
                            poly_subview_masked_ = true;
                        }
                    }
                    CGPathRelease(outer_p);
                }
                else if (mask_geom != nullptr)
                {
                    const bool use_even_odd = (custom_clip == nullptr && mask_geom->rule == core::fill_rule::even_odd);
                    UIImageView* const iv =
                        [view_ isKindOfClass:[UIImageView class]] ? static_cast<UIImageView*>(view_) : nil;
                    if (custom_clip != nullptr && kind_ == core::control_kind::image && iv != nil &&
                        orig_image_ != nil && b.size.width > 0.0 && b.size.height > 0.0)
                    {
                        view_.layer.cornerRadius = 0.0;
                        view_.layer.mask = nil;
                        view_.layer.masksToBounds = YES;
                        iv.image = nil;
                        if (clip_image_view_ == nil)
                        {
                            clip_image_view_ = [[NatuiImageView alloc] initWithFrame:b];
                            clip_image_view_.backgroundColor = [UIColor clearColor];
                            clip_image_view_.userInteractionEnabled = NO;
                            [iv addSubview:clip_image_view_];
                        }
                        clip_image_view_.frame = b;
                        clip_image_view_.image = orig_image_;
                        clip_image_view_.contentMode = iv.contentMode;
                        clip_image_view_.clipsToBounds = YES;
                        if (mask_layer_ == nil)
                        {
                            mask_layer_ = [CAShapeLayer layer];
                            mask_layer_.contentsScale = natui_uikit_detail::native_display_scale();
                        }
                        CGPathRef const cp = natui_uikit_detail::build_geometry_cgpath(*custom_clip, b, 0.0);
                        mask_layer_.frame = b;
                        mask_layer_.path = cp;
                        mask_layer_.fillRule = use_even_odd ? kCAFillRuleEvenOdd : kCAFillRuleNonZero;
                        clip_image_view_.layer.mask = mask_layer_;
                        CGPathRelease(cp);
                    }
                    else
                    {
                        if (clip_image_view_ != nil)
                        {
                            clip_image_view_.layer.mask = nil;
                            [clip_image_view_ removeFromSuperview];
                            clip_image_view_ = nil;
                        }
                        const bool is_text_field_kind =
                            (kind_ == core::control_kind::entry || kind_ == core::control_kind::picker
#if !TARGET_OS_MACCATALYST
                             || kind_ == core::control_kind::date_picker || kind_ == core::control_kind::time_picker
#endif
                            );
                        const bool preserve_tf_radius =
                            (custom_clip != nullptr && !has_corner_radius_ && is_text_field_kind);
                        view_.layer.cornerRadius = preserve_tf_radius ? 5.0 : 0.0;
                        const bool keep_image_bounds_clip =
                            iv != nil && (iv.contentMode == UIViewContentModeScaleAspectFill ||
                                          iv.contentMode == UIViewContentModeCenter);
                        view_.layer.masksToBounds = (preserve_tf_radius || keep_image_bounds_clip) ? YES : NO;
                        if (mask_layer_ == nil)
                        {
                            mask_layer_ = [CAShapeLayer layer];
                            mask_layer_.contentsScale = natui_uikit_detail::native_display_scale();
                        }
                        CGPathRef const p = natui_uikit_detail::build_geometry_cgpath(
                            *mask_geom, (border_shape_inset && custom_clip == nullptr && !has_shadow_) ? shape_b : b,
                            0.0);
                        mask_layer_.frame = b;
                        mask_layer_.path = p;
                        mask_layer_.fillRule = use_even_odd ? kCAFillRuleEvenOdd : kCAFillRuleNonZero;
                        if (custom_clip != nullptr || !has_shadow_)
                        {
                            view_.layer.mask = mask_layer_;
                        }
                        else if (gradient_layer_ != nil)
                        {
                            gradient_layer_.mask = mask_layer_;
                        }
                        CGPathRelease(p);
                    }
                }
                else
                {
                    if (clip_image_view_ != nil)
                    {
                        clip_image_view_.layer.mask = nil;
                        [clip_image_view_ removeFromSuperview];
                        clip_image_view_ = nil;
                    }
                    if (kind_ == core::control_kind::image && orig_image_ != nil)
                    {
                        if (UIImageView* const iv =
                                [view_ isKindOfClass:[UIImageView class]] ? static_cast<UIImageView*>(view_) : nil)
                        {
                            iv.image = orig_image_;
                        }
                    }
                    if (asymmetric && any_radius)
                    {
                        view_.layer.cornerRadius = 0.0;
                        if (mask_layer_ == nil)
                        {
                            mask_layer_ = [CAShapeLayer layer];
                            mask_layer_.contentsScale = natui_uikit_detail::native_display_scale();
                        }
                        CGPathRef const p =
                            create_border_rrect_path((border_shape_inset && !has_shadow_) ? shape_b : b);
                        mask_layer_.frame = b;
                        mask_layer_.path = p;
                        mask_layer_.fillRule = kCAFillRuleNonZero;
                        if (!has_shadow_)
                        {
                            view_.layer.mask = mask_layer_;
                        }
                        else if (gradient_layer_ != nil)
                        {
                            gradient_layer_.mask = mask_layer_;
                        }
                        CGPathRelease(p);
                    }
                    else
                    {
                        UIColor* const effective_bg =
                            (kind_ == core::control_kind::border && border_bg_color_ != nil &&
                             ![border_bg_color_ isEqual:[UIColor clearColor]])
                                ? border_bg_color_
                                : view_.backgroundColor;
                        const bool has_solid_bg =
                            (effective_bg != nil && ![effective_bg isEqual:[UIColor clearColor]]);
#if !TARGET_OS_MACCATALYST
                        bool used_solid_border_bg = false;
#endif
                        if (border_shape_inset && !has_shadow_)
                        {
                            view_.layer.cornerRadius = 0.0;
                            view_.layer.masksToBounds = NO;
                            if (mask_layer_ == nil)
                            {
                                mask_layer_ = [CAShapeLayer layer];
                                mask_layer_.contentsScale = natui_uikit_detail::native_display_scale();
                            }
                            CGPathRef const p = create_border_rrect_path(shape_b);
                            mask_layer_.frame = b;
                            mask_layer_.path = p;
                            mask_layer_.fillRule = kCAFillRuleNonZero;
                            view_.layer.mask = mask_layer_;
                            CGPathRelease(p);
                        }
                        else if (kind_ == core::control_kind::border && border_layer_ == nil && stroke_thickness_ > 0.0 &&
                            !any_radius && !has_shadow_ && b.size.width > stroke_thickness_ &&
                            b.size.height > stroke_thickness_ && (gradient_layer_ != nil || has_solid_bg))
                        {
                            CGFloat inset = static_cast<CGFloat>(stroke_thickness_ * 0.5);
#if !TARGET_OS_MACCATALYST
                            const CGFloat px_inset = inset * 3.0;
                            if (gradient_layer_ == nil && has_solid_bg &&
                                std::abs(std::fmod(px_inset, 1.0) - 0.5) < 0.05)
                            {
                                UIColor* const resolved =
                                    [effective_bg resolvedColorWithTraitCollection:view_.traitCollection];
                                CGColorSpaceRef const srgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
                                CGColorRef const matched =
                                    (srgb != nullptr && resolved != nil && resolved.CGColor != nullptr)
                                        ? CGColorCreateCopyByMatchingToColorSpace(
                                              srgb, kCGRenderingIntentDefault, resolved.CGColor, nullptr)
                                        : nullptr;
                                if (matched != nullptr)
                                {
                                    const std::size_t n = CGColorGetNumberOfComponents(matched);
                                    const CGFloat* const comps = CGColorGetComponents(matched);
                                    double cr = 0.0;
                                    double cg = 0.0;
                                    double cb = 0.0;
                                    double ca = 0.0;
                                    bool ok_col = false;
                                    if (comps != nullptr && n >= 4U)
                                    {
                                        cr = std::clamp(static_cast<double>(comps[0]), 0.0, 1.0);
                                        cg = std::clamp(static_cast<double>(comps[1]), 0.0, 1.0);
                                        cb = std::clamp(static_cast<double>(comps[2]), 0.0, 1.0);
                                        ca = std::clamp(static_cast<double>(comps[3]), 0.0, 1.0);
                                        ok_col = true;
                                    }
                                    else if (comps != nullptr && n == 2U)
                                    {
                                        cr = cg = cb = std::clamp(static_cast<double>(comps[0]), 0.0, 1.0);
                                        ca = std::clamp(static_cast<double>(comps[1]), 0.0, 1.0);
                                        ok_col = true;
                                    }
                                    CGColorRelease(matched);
                                    const double sc = static_cast<double>(natui_uikit_detail::native_display_scale());
                                    const int pad = static_cast<int>(std::floor(px_inset));
                                    const int m = pad + 2;
                                    const int sz = (2 * m) + 3;
                                    if (ok_col && ca >= 0.999 && sz <= 64 &&
                                        b.size.width * sc >= static_cast<double>((2 * m) + 1) &&
                                        b.size.height * sc >= static_cast<double>((2 * m) + 1))
                                    {
                                        const std::uint32_t r255 =
                                            static_cast<std::uint32_t>(std::clamp<long>(std::lround(cr * 255.0), 0L, 255L));
                                        const std::uint32_t g255 =
                                            static_cast<std::uint32_t>(std::clamp<long>(std::lround(cg * 255.0), 0L, 255L));
                                        const std::uint32_t b255 =
                                            static_cast<std::uint32_t>(std::clamp<long>(std::lround(cb * 255.0), 0L, 255L));
                                        const std::size_t szu = static_cast<std::size_t>(sz);
                                        std::vector<std::uint8_t> buf(szu * szu * 4U, 0U);
                                        for (int py = 0; py < sz; ++py)
                                        {
                                            const bool in_y = (py > pad && py < sz - 1 - pad);
                                            const bool edge_y = (py == pad || py == sz - 1 - pad);
                                            for (int px = 0; px < sz; ++px)
                                            {
                                                const bool in_x = (px > pad && px < sz - 1 - pad);
                                                const bool edge_x = (px == pad || px == sz - 1 - pad);
                                                const std::size_t o =
                                                    (static_cast<std::size_t>(py) * szu + static_cast<std::size_t>(px)) * 4U;
                                                if (in_x && in_y)
                                                {
                                                    buf[o + 0U] = static_cast<std::uint8_t>(r255);
                                                    buf[o + 1U] = static_cast<std::uint8_t>(g255);
                                                    buf[o + 2U] = static_cast<std::uint8_t>(b255);
                                                    buf[o + 3U] = 255U;
                                                }
                                                else if ((in_x && edge_y) || (edge_x && in_y))
                                                {
                                                    constexpr std::uint32_t k_edge_a = 63U;
                                                    buf[o + 0U] = static_cast<std::uint8_t>((r255 * k_edge_a) / 255U);
                                                    buf[o + 1U] = static_cast<std::uint8_t>((g255 * k_edge_a) / 255U);
                                                    buf[o + 2U] = static_cast<std::uint8_t>((b255 * k_edge_a) / 255U);
                                                    buf[o + 3U] = static_cast<std::uint8_t>(k_edge_a);
                                                }
                                                else if (edge_x && edge_y)
                                                {
                                                    constexpr std::uint32_t k_corner_a = 15U;
                                                    buf[o + 0U] = static_cast<std::uint8_t>((r255 * k_corner_a) / 255U);
                                                    buf[o + 1U] = static_cast<std::uint8_t>((g255 * k_corner_a) / 255U);
                                                    buf[o + 2U] = static_cast<std::uint8_t>((b255 * k_corner_a) / 255U);
                                                    buf[o + 3U] = static_cast<std::uint8_t>(k_corner_a);
                                                }
                                            }
                                        }
                                        constexpr CGBitmapInfo k_info =
                                            static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedLast) |
                                            kCGBitmapByteOrder32Big;
                                        CGContextRef const bctx =
                                            CGBitmapContextCreate(buf.data(), szu, szu, 8U, szu * 4U, srgb, k_info);
                                        CGImageRef const cg_img =
                                            (bctx != nullptr) ? CGBitmapContextCreateImage(bctx) : nullptr;
                                        if (bctx != nullptr)
                                        {
                                            CGContextRelease(bctx);
                                        }
                                        if (cg_img != nullptr)
                                        {
                                            if (solid_border_bg_layer_ == nil)
                                            {
                                                solid_border_bg_layer_ = [CALayer layer];
                                            }
                                            NSArray<CALayer*>* const subs = view_.layer.sublayers;
                                            if (subs == nil || subs.count == 0U || subs[0] != solid_border_bg_layer_)
                                            {
                                                [solid_border_bg_layer_ removeFromSuperlayer];
                                                [view_.layer insertSublayer:solid_border_bg_layer_ atIndex:0U];
                                            }
                                            solid_border_bg_layer_.frame = b;
                                            solid_border_bg_layer_.contents = (__bridge id)cg_img;
                                            solid_border_bg_layer_.contentsScale = static_cast<CGFloat>(sc);
                                            const CGFloat szf = static_cast<CGFloat>(sz);
                                            solid_border_bg_layer_.contentsCenter = CGRectMake(
                                                static_cast<CGFloat>(m) / szf, static_cast<CGFloat>(m) / szf,
                                                3.0 / szf, 3.0 / szf);
                                            solid_border_bg_layer_.magnificationFilter = kCAFilterNearest;
                                            solid_border_bg_layer_.minificationFilter = kCAFilterNearest;
                                            CGImageRelease(cg_img);
                                            view_.backgroundColor = [UIColor clearColor];
                                            if (view_.layer.mask == mask_layer_)
                                            {
                                                view_.layer.mask = nil;
                                            }
                                            used_solid_border_bg = true;
                                        }
                                    }
                                }
                                if (srgb != nullptr)
                                {
                                    CGColorSpaceRelease(srgb);
                                }
                            }
                            if (!used_solid_border_bg && std::abs(std::fmod(px_inset, 1.0) - 0.5) < 0.05)
                            {
                                inset += (0.25 / 3.0);
                            }
#endif
#if !TARGET_OS_MACCATALYST
                            if (!used_solid_border_bg)
#endif
                            {
                                if (mask_layer_ == nil)
                                {
                                    mask_layer_ = [CAShapeLayer layer];
                                    mask_layer_.contentsScale = natui_uikit_detail::native_display_scale();
                                }
                                CGPathRef const p = CGPathCreateWithRect(CGRectInset(b, inset, inset), nullptr);
                                mask_layer_.frame = b;
                                mask_layer_.path = p;
                                mask_layer_.fillRule = kCAFillRuleNonZero;
                                view_.layer.mask = mask_layer_;
                                CGPathRelease(p);
                            }
                        }
                        else if (view_.layer.mask == mask_layer_)
                        {
                            view_.layer.mask = nil;
                        }
#if !TARGET_OS_MACCATALYST
                        if (!used_solid_border_bg && solid_border_bg_layer_ != nil)
                        {
                            [solid_border_bg_layer_ removeFromSuperlayer];
                            solid_border_bg_layer_ = nil;
                            if (border_bg_color_ != nil &&
                                (view_.backgroundColor == nil ||
                                 [view_.backgroundColor isEqual:[UIColor clearColor]]))
                            {
                                view_.backgroundColor = border_bg_color_;
                            }
                        }
#endif
                        const bool is_text_field_kind =
                            (kind_ == core::control_kind::entry || kind_ == core::control_kind::picker
#if !TARGET_OS_MACCATALYST
                             || kind_ == core::control_kind::date_picker || kind_ == core::control_kind::time_picker
#endif
                            );
                        const bool continuous_corners =
                            (kind_ == core::control_kind::frame
#if !TARGET_OS_MACCATALYST
                             || kind_ == core::control_kind::button
#endif
                            );
                        if (kind_ == core::control_kind::radio_button && [view_ isKindOfClass:[NatuiRadioButton class]] &&
                            !static_cast<NatuiRadioButton*>(view_).hasCustomChildren)
                        {
                            view_.layer.cornerRadius = 0.0;
                            view_.layer.masksToBounds = NO;
                        }
                        else if (!(border_shape_inset && !has_shadow_) && (has_corner_radius_ || !is_text_field_kind))
                        {
                            const CGFloat cr = static_cast<CGFloat>(std::max(0.0, corner_radius_.top_left));
                            view_.layer.cornerRadius = cr;
                            if (cr > 0.0)
                            {
                                view_.layer.cornerCurve = continuous_corners
                                                              ? kCACornerCurveContinuous
                                                              : kCACornerCurveCircular;
                            }
                            const bool intrinsic_clip =
                                [view_ isKindOfClass:[UIScrollView class]] ||
                                ([view_ isKindOfClass:[UIImageView class]] &&
                                 (view_.contentMode == UIViewContentModeScaleAspectFill ||
                                  view_.contentMode == UIViewContentModeCenter));
                            const bool clip_corner_radius =
                                !has_shadow_ && corner_radius_.top_left > 0.0 && kind_ != core::control_kind::button;
                            view_.layer.masksToBounds = (intrinsic_clip || clip_corner_radius) ? YES : NO;
                        }
                        if (gradient_layer_ != nil)
                        {
                            const bool round_tf_gradient =
                                (kind_ == core::control_kind::entry || kind_ == core::control_kind::picker);
                            const CGFloat cr = (!has_corner_radius_ && round_tf_gradient)
                                                   ? 5.0
                                                   : static_cast<CGFloat>(std::max(0.0, corner_radius_.top_left));
                            gradient_layer_.cornerRadius = cr;
                            if (cr > 0.0)
                            {
                                gradient_layer_.cornerCurve = continuous_corners
                                                                  ? kCACornerCurveContinuous
                                                                  : kCACornerCurveCircular;
                            }
                            gradient_layer_.masksToBounds = cr > 0.0 ? YES : NO;
                        }
                    }
                }
                if (border_layer_ != nil && !is_custom_poly_border)
                {
                    const bool is_rect_border =
                        (kind_ == core::control_kind::border && !any_radius &&
                         (custom_shape == nullptr || custom_shape->kind == core::geometry_kind::rectangle));
                    if (is_rect_border)
                    {
                        border_layer_.zPosition = 0.0;
                        const NSUInteger target_idx = (gradient_layer_ != nil) ? 1U : 0U;
                        NSArray<CALayer*>* const subs = view_.layer.sublayers;
                        if (subs == nil || target_idx >= subs.count || subs[target_idx] != border_layer_)
                        {
                            [border_layer_ removeFromSuperlayer];
                            [view_.layer insertSublayer:border_layer_ atIndex:target_idx];
                        }
                    }
                    else
                    {
                        border_layer_.zPosition = 1000.0;
                    }
                    border_layer_.frame = b;
                    const double eff_w = stroke_thickness_;
                    border_layer_.lineWidth = static_cast<CGFloat>(eff_w * 2.0);
                    const CGRect target_b = border_shape_inset ? shape_b : b;
                    CGPathRef outer_p = nullptr;
                    if (custom_shape != nullptr)
                    {
                        outer_p = natui_uikit_detail::build_geometry_cgpath(*custom_shape, target_b, 0.0);
                    }
                    else
                    {
                        outer_p = create_border_rrect_path(target_b);
                    }
                    border_layer_.path = outer_p;
                    if (view_.layer.mask == mask_layer_ && mask_layer_ != nil && custom_clip == nullptr)
                    {
                        border_layer_.mask = nil;
                    }
                    else
                    {
                        if (border_clip_mask_ == nil)
                        {
                            border_clip_mask_ = [CAShapeLayer layer];
                            border_clip_mask_.contentsScale = natui_uikit_detail::native_display_scale();
                            border_clip_mask_.fillColor = [UIColor blackColor].CGColor;
                            border_clip_mask_.strokeColor = nil;
                        }
                        border_clip_mask_.frame = b;
                        border_clip_mask_.fillRule =
                            (custom_shape != nullptr && custom_shape->rule == core::fill_rule::even_odd)
                                ? kCAFillRuleEvenOdd
                                : kCAFillRuleNonZero;
                        border_clip_mask_.path = outer_p;
                        border_layer_.mask = border_clip_mask_;
                    }
                    CGPathRelease(outer_p);
                    if ([view_ isKindOfClass:[NatuiBorderView class]])
                    {
                        NatuiBorderView* const bv = static_cast<NatuiBorderView*>(view_);
                        const CGRect inner_rect = CGRectInset(target_b, static_cast<CGFloat>(stroke_thickness_),
                                                              static_cast<CGFloat>(stroke_thickness_));
                        if (is_rect_border && stroke_thickness_ > 0.0 && inner_rect.size.width > 0.0 &&
                            inner_rect.size.height > 0.0)
                        {
                            bv.contentClipRect = inner_rect;
                            bv.hasContentClipRect = YES;
                        }
                        else
                        {
                            bv.hasContentClipRect = NO;
                        }
                        [bv applyContentClipMask];
                    }
                }
                else if ([view_ isKindOfClass:[NatuiBorderView class]])
                {
                    NatuiBorderView* const bv = static_cast<NatuiBorderView*>(view_);
                    bv.hasContentClipRect = NO;
                    [bv applyContentClipMask];
                }
            }

            core::control_kind kind_;
            core::node_handle handle_{};
            ui::ui_context* context_{nullptr};
            UIView* view_{nil};
            UIColor* search_cancel_col_{nil};
            NatuiControlTarget* target_{nil};
            NatuiWebDelegate* webDelegate_{nil};
            std::string last_web_source_;
            CALayer* gradient_layer_{nil};
            NatuiBorderLayer* maui_border_layer_{nil};
#if !TARGET_OS_MACCATALYST
            CALayer* solid_border_bg_layer_{nil};
#endif
            CAShapeLayer* border_layer_{nil};
            CAShapeLayer* border_clip_mask_{nil};
            CAShapeLayer* mask_layer_{nil};
            UIColor* border_bg_color_{nil};
            bool poly_subview_masked_{false};
            UIImage* orig_image_{nil};
            NatuiImageView* clip_image_view_{nil};
            core::geometry_ref stroke_shape_{};
            core::geometry_ref clip_geom_{};
            gfx::corner_radius corner_radius_{0.0};
            double stroke_thickness_{1.0};
            bool has_corner_radius_{false};
            bool has_shadow_{false};
        };

        class uikit_peer_factory final : public ui::native_peer_factory
        {
        public:
            [[nodiscard]] std::unique_ptr<ui::native_peer> create_peer(core::control_kind kind) override
            {
                return std::make_unique<uikit_peer>(kind);
            }
        };

        class uikit_dispatcher final : public core::dispatcher
        {
        public:
            [[nodiscard]] bool is_on_ui_thread() const noexcept override
            {
                return [NSThread isMainThread] != NO;
            }

            void post(core::move_only_function<void()> fn) override
            {
                if (!fn)
                {
                    return;
                }
                auto shared_fn = std::make_shared<core::move_only_function<void()>>(std::move(fn));
                dispatch_async(dispatch_get_main_queue(), ^{
                    if (shared_fn && *shared_fn)
                    {
                        (*shared_fn)();
                    }
                });
            }
        };

        class uikit_frame_clock final : public core::frame_clock
        {
        public:
            uikit_frame_clock()
            {
                target_ = [[NatuiDisplayLinkTarget alloc] init];
                target_.clock = this;
            }

            ~uikit_frame_clock() override
            {
                uikit_frame_clock::stop();
                if (target_ != nil)
                {
                    target_.clock = nullptr;
                    target_ = nil;
                }
            }

            void start() override
            {
                if (running_)
                {
                    return;
                }
                running_ = true;
                target_.firstTimestamp = 0.0;
                link_ = [CADisplayLink displayLinkWithTarget:target_ selector:@selector(onTick:)];
                [link_ addToRunLoop:[NSRunLoop mainRunLoop] forMode:NSRunLoopCommonModes];
            }

            void stop() override
            {
                if (!running_)
                {
                    return;
                }
                running_ = false;
                if (link_ != nil)
                {
                    [link_ invalidate];
                    link_ = nil;
                }
            }

            [[nodiscard]] bool is_running() const noexcept override
            {
                return running_;
            }

        private:
            bool running_{false};
            NatuiDisplayLinkTarget* target_{nil};
            CADisplayLink* link_{nil};
        };
        void collect_visible_webviews(UIView* view, std::vector<WKWebView*>& out)
        {
            if (view == nil || view.hidden || view.alpha <= 0.001)
            {
                return;
            }
            if ([view isKindOfClass:[WKWebView class]])
            {
                if (view.bounds.size.width > 0.0 && view.bounds.size.height > 0.0)
                {
                    out.push_back(static_cast<WKWebView*>(view));
                }
                return;
            }
            for (UIView* sub in view.subviews)
            {
                collect_visible_webviews(sub, out);
            }
        }

        [[nodiscard]] CGRect clip_rect_in_host(UIView* view, UIView* host)
        {
            if (view == nil || host == nil)
            {
                return CGRectNull;
            }
            CGRect clip = [view convertRect:view.bounds toView:host];
            for (UIView* anc = view.superview; anc != nil && anc != host; anc = anc.superview)
            {
                if (anc.clipsToBounds)
                {
                    clip = CGRectIntersection(clip, [anc convertRect:anc.bounds toView:host]);
                }
            }
            return CGRectIntersection(clip, host.bounds);
        }

#if !TARGET_OS_MACCATALYST
        void update_subpixel_text_field_borders(UIView* view, UIView* host, CGFloat scale)
        {
            if (view == nil || host == nil || view.hidden || view.alpha <= 0.01)
            {
                return;
            }
            if ([view isKindOfClass:[NatuiTextField class]])
            {
                NatuiTextField* const tf = static_cast<NatuiTextField*>(view);
                if (tf.natuiBorderLayer != nil && tf.natuiBorderColor != nil && tf.bounds.size.width > 0.0 &&
                    tf.bounds.size.height > 0.0 && CGAffineTransformIsIdentity(tf.transform))
                {
                    const CGRect r_host = [tf convertRect:tf.bounds toView:host];
                    const double s = static_cast<double>(std::max<CGFloat>(1.0, scale));
                    const double x_px = static_cast<double>(r_host.origin.x) * s;
                    const double y_px = static_cast<double>(r_host.origin.y) * s;
                    const double w_px = static_cast<double>(r_host.size.width) * s;
                    const double h_px = static_cast<double>(r_host.size.height) * s;
                    const double x0_i = std::floor(x_px + 1e-4);
                    const double y0_i = std::floor(y_px + 1e-4);
                    const double frac_x = x_px - x0_i;
                    const double frac_y = y_px - y0_i;
                    const bool is_subpixel =
                        (frac_x > 1e-3 && frac_x < 1.0 - 1e-3) || (frac_y > 1e-3 && frac_y < 1.0 - 1e-3);
                    if (is_subpixel)
                    {
                        const auto img_w =
                            static_cast<std::size_t>(std::max<double>(1.0, std::floor(x_px + w_px + 1e-4) - x0_i));
                        const auto img_h =
                            static_cast<std::size_t>(std::max<double>(1.0, std::floor(y_px + h_px + 1e-4) - y0_i));
                        if (CGImageRef const img = create_subpixel_text_field_border_cgimage(
                                tf.natuiBorderColor, img_w, img_h, w_px, h_px, frac_x, frac_y))
                        {
                            tf.natuiBorderLayer.contentsScale = scale;
                            tf.natuiBorderLayer.contentsCenter = CGRectMake(0.0, 0.0, 1.0, 1.0);
                            tf.natuiBorderLayer.frame =
                                CGRectMake(static_cast<CGFloat>(-frac_x / s), static_cast<CGFloat>(-frac_y / s),
                                           static_cast<CGFloat>(static_cast<double>(img_w) / s),
                                           static_cast<CGFloat>(static_cast<double>(img_h) / s));
                            tf.natuiBorderLayer.contents = (__bridge id)img;
                            CGImageRelease(img);
                        }
                    }
                }
            }
            for (UIView* sub in view.subviews)
            {
                update_subpixel_text_field_borders(sub, host, scale);
            }
        }
#endif

        struct saved_image_state
        {
            UIImageView* view{nil};
            UIImage* image{nil};
            UIViewContentMode mode{UIViewContentModeScaleAspectFit};
            BOOL clips_to_bounds{NO};
            CALayer* temp_layer{nil};
            id saved_contents{nil};
            bool restore_contents{false};
            std::vector<std::pair<CALayer*, BOOL>> hidden_sublayers{};
        };

        void prepare_bilinear_upscaled_images(UIView* view, UIView* host, CGFloat render_scale,
                                              std::vector<saved_image_state>& saved)
        {
            if (view == nil || view.hidden || view.alpha <= 0.0)
            {
                return;
            }
            const bool is_button_image_view =
                [view isKindOfClass:[UIImageView class]] && [view.superview isKindOfClass:[UIButton class]] &&
                static_cast<UIButton*>(view.superview).imageView == view;
            if ([view isKindOfClass:[NatuiImageView class]] || is_button_image_view)
            {
                UIImageView* const iv = static_cast<UIImageView*>(view);
                UIImage* const img = iv.image;
                if (img != nil && img.CGImage != nullptr && img.renderingMode != UIImageRenderingModeAlwaysTemplate &&
                    !img.isSymbolImage && CGAffineTransformIsIdentity(iv.transform) && iv.bounds.size.width > 0.0 &&
                    iv.bounds.size.height > 0.0)
                {
                    CGImageRef const src_cg = img.CGImage;
                    const double src_w = static_cast<double>(CGImageGetWidth(src_cg));
                    const double src_h = static_cast<double>(CGImageGetHeight(src_cg));
                    const double dst_w_f = static_cast<double>(iv.bounds.size.width * render_scale);
                    const double dst_h_f = static_cast<double>(iv.bounds.size.height * render_scale);
                    if (src_w > 0.0 && src_h > 0.0 && dst_w_f > 0.0 && dst_h_f > 0.0)
                    {
                        const CGRect host_rect = [iv convertRect:iv.bounds toView:host];
                        const bool unit_axis_aligned =
                            std::abs(host_rect.size.width - iv.bounds.size.width) < 1e-3 &&
                            std::abs(host_rect.size.height - iv.bounds.size.height) < 1e-3;
                        const double hx = static_cast<double>(host_rect.origin.x * render_scale);
                        const double hy = static_cast<double>(host_rect.origin.y * render_scale);
                        const double ix0 = std::floor(hx + 1e-6);
                        const double iy0 = std::floor(hy + 1e-6);
                        const double fx = unit_axis_aligned ? std::max(0.0, hx - ix0) : 0.0;
                        const double fy = unit_axis_aligned ? std::max(0.0, hy - iy0) : 0.0;
                        const bool needs_subpixel_layer = unit_axis_aligned && (fx >= 1e-4 || fy >= 1e-4);
                        const bool use_temp_layer = needs_subpixel_layer || is_button_image_view;
                        const UIViewContentMode mode = iv.contentMode;
#if !TARGET_OS_MACCATALYST
                        double opaque_bg_rgb[3]{0.0, 0.0, 0.0};
                        bool has_opaque_bg = false;
                        if (!is_button_image_view && iv.alpha >= 0.999)
                        {
                            UIView* bg_view = iv;
                            UIColor* bg_col = iv.backgroundColor;
                            const bool iv_clear = (bg_col == nil) || (CGColorGetAlpha(bg_col.CGColor) <= 0.001);
                            if (iv_clear && [iv.superview isKindOfClass:[NatuiImageView class]])
                            {
                                UIImageView* const sup_iv = static_cast<UIImageView*>(iv.superview);
                                if (sup_iv.image == nil && sup_iv.alpha >= 0.999)
                                {
                                    bg_view = sup_iv;
                                    bg_col = sup_iv.backgroundColor;
                                }
                            }
                            if (bg_col != nil)
                            {
                                bool has_gradient = false;
                                for (CALayer* sub in bg_view.layer.sublayers)
                                {
                                    if ([sub isKindOfClass:[CAGradientLayer class]])
                                    {
                                        has_gradient = true;
                                        break;
                                    }
                                }
                                if (!has_gradient)
                                {
                                    UIColor* const resolved =
                                        [bg_col resolvedColorWithTraitCollection:bg_view.traitCollection];
                                    if (resolved != nil && CGColorGetAlpha(resolved.CGColor) >= 0.999)
                                    {
                                        CGColorSpaceRef const srgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
                                        if (srgb != nullptr)
                                        {
                                            CGColorRef const matched = CGColorCreateCopyByMatchingToColorSpace(
                                                srgb, kCGRenderingIntentDefault, resolved.CGColor, nullptr);
                                            if (matched != nullptr)
                                            {
                                                const size_t ncomp = CGColorGetNumberOfComponents(matched);
                                                const CGFloat* const comps = CGColorGetComponents(matched);
                                                if (comps != nullptr && ncomp >= 4U)
                                                {
                                                    opaque_bg_rgb[0] = static_cast<double>(comps[0]) * 255.0;
                                                    opaque_bg_rgb[1] = static_cast<double>(comps[1]) * 255.0;
                                                    opaque_bg_rgb[2] = static_cast<double>(comps[2]) * 255.0;
                                                    has_opaque_bg = true;
                                                }
                                                else if (comps != nullptr && ncomp == 2U)
                                                {
                                                    const double g = static_cast<double>(comps[0]) * 255.0;
                                                    opaque_bg_rgb[0] = g;
                                                    opaque_bg_rgb[1] = g;
                                                    opaque_bg_rgb[2] = g;
                                                    has_opaque_bg = true;
                                                }
                                                CGColorRelease(matched);
                                            }
                                            CGColorSpaceRelease(srgb);
                                        }
                                    }
                                }
                            }
                        }
#endif
                        const auto apply_bilinear = [&](double dx0, double dy0, double dw, double dh,
                                                        bool clip_to_draw_rect, bool force_clip_bounds) {
                            const int out_w = needs_subpixel_layer
                                                  ? std::max(1, static_cast<int>(std::ceil(hx + dst_w_f - 1e-4)) -
                                                                    static_cast<int>(ix0))
                                                  : std::max(1, static_cast<int>(std::ceil(dst_w_f - 1e-4)));
                            const int out_h = needs_subpixel_layer
                                                  ? std::max(1, static_cast<int>(std::ceil(hy + dst_h_f - 1e-4)) -
                                                                    static_cast<int>(iy0))
                                                  : std::max(1, static_cast<int>(std::ceil(dst_h_f - 1e-4)));
                            CGImageRef const up_cg = natui_uikit_detail::create_bilinear_upscaled_cgimage(
                                src_cg, out_w, out_h, fx + dx0, fy + dy0, dw, dh, clip_to_draw_rect, false
#if !TARGET_OS_MACCATALYST
                                ,
                                has_opaque_bg ? opaque_bg_rgb : nullptr
#endif
                            );
                            if (up_cg != nullptr)
                            {
                                if (use_temp_layer)
                                {
                                    saved_image_state st{};
                                    st.view = iv;
                                    st.image = img;
                                    st.mode = mode;
                                    st.clips_to_bounds = iv.clipsToBounds;
                                    if (is_button_image_view)
                                    {
                                        st.saved_contents = iv.layer.contents;
                                        st.restore_contents = true;
                                        for (CALayer* sub in iv.layer.sublayers)
                                        {
                                            st.hidden_sublayers.emplace_back(sub, sub.hidden);
                                            sub.hidden = YES;
                                        }
                                        iv.layer.contents = nil;
                                    }
                                    else
                                    {
                                        iv.image = nil;
                                    }
                                    CALayer* const tmp = [CALayer layer];
                                    tmp.frame = CGRectMake(
                                        static_cast<CGFloat>(-fx / render_scale),
                                        static_cast<CGFloat>(-fy / render_scale),
                                        static_cast<CGFloat>(static_cast<double>(out_w) / render_scale),
                                        static_cast<CGFloat>(static_cast<double>(out_h) / render_scale));
                                    tmp.contents = (__bridge id)up_cg;
                                    tmp.contentsScale = render_scale;
                                    tmp.magnificationFilter = kCAFilterNearest;
                                    tmp.minificationFilter = kCAFilterNearest;
                                    [iv.layer insertSublayer:tmp atIndex:0U];
                                    st.temp_layer = tmp;
                                    saved.push_back(std::move(st));
                                    if (force_clip_bounds)
                                    {
                                        iv.clipsToBounds = YES;
                                    }
                                }
                                else
                                {
                                    saved.push_back(saved_image_state{iv, img, mode, iv.clipsToBounds, nil, nil, false, {}});
                                    iv.image = [UIImage imageWithCGImage:up_cg
                                                                   scale:render_scale
                                                             orientation:UIImageOrientationUp];
                                    iv.contentMode = UIViewContentModeTopLeft;
                                    iv.clipsToBounds = YES;
                                }
                                CGImageRelease(up_cg);
                            }
                        };
                        if (mode == UIViewContentModeScaleAspectFill)
                        {
                            const double s = std::max(dst_w_f / src_w, dst_h_f / src_h);
                            if (s > 1.001 || (unit_axis_aligned && s < 0.999))
                            {
                                const double dw = src_w * s;
                                const double dh = src_h * s;
                                apply_bilinear((dst_w_f - dw) * 0.5, (dst_h_f - dh) * 0.5, dw, dh, false, true);
                            }
                        }
                        else if (mode == UIViewContentModeScaleToFill)
                        {
                            const double sx_f = dst_w_f / src_w;
                            const double sy_f = dst_h_f / src_h;
                            if (sx_f > 1.001 || sy_f > 1.001 || (unit_axis_aligned && (sx_f < 0.999 || sy_f < 0.999)))
                            {
                                apply_bilinear(0.0, 0.0, dst_w_f, dst_h_f, false, true);
                            }
                        }
                        else if (mode == UIViewContentModeScaleAspectFit)
                        {
                            const double s = std::min(dst_w_f / src_w, dst_h_f / src_h);
                            if (s > 1.001 || (unit_axis_aligned && s < 0.999))
                            {
                                const double dw = src_w * s;
                                const double dh = src_h * s;
                                apply_bilinear((dst_w_f - dw) * 0.5, (dst_h_f - dh) * 0.5, dw, dh, true, false);
                            }
                            else if (unit_axis_aligned && std::abs(s - 1.0) <= 0.001)
                            {
                                const double raw_x = hx + ((dst_w_f - src_w) * 0.5);
                                const double raw_y = hy + ((dst_h_f - src_h) * 0.5);
                                if (std::abs(raw_x - std::round(raw_x)) > 1e-3 ||
                                    std::abs(raw_y - std::round(raw_y)) > 1e-3)
                                {
                                    apply_bilinear((dst_w_f - src_w) * 0.5, (dst_h_f - src_h) * 0.5, src_w, src_h, true,
                                                   false);
                                }
                            }
                        }
                    }
                }
            }
            for (UIView* sub in view.subviews)
            {
                prepare_bilinear_upscaled_images(sub, host, render_scale, saved);
            }
        }

        struct saved_snapped_bg_state
        {
            UIView* view{nil};
            UIColor* background_color{nil};
            CALayer* temp_bg_layer{nil};
        };

        void prepare_snapped_solid_backgrounds(UIView* view, UIView* host, CGFloat render_scale,
                                               std::vector<saved_snapped_bg_state>& saved)
        {
            if (view == nil || view.hidden || view.alpha <= 0.0)
            {
                return;
            }
            if ([view isKindOfClass:[UIControl class]] || [view isKindOfClass:[UISearchBar class]] ||
                [view isKindOfClass:[UITextView class]] || [view isKindOfClass:[UIProgressView class]] ||
                [view isKindOfClass:[UIActivityIndicatorView class]] || [view isKindOfClass:[WKWebView class]])
            {
                return;
            }
            for (UIView* sub in view.subviews)
            {
                prepare_snapped_solid_backgrounds(sub, host, render_scale, saved);
            }
            if (view == host || view.superview == nil || view.alpha < 0.999 ||
                !CGAffineTransformIsIdentity(view.transform) || view.bounds.size.width <= 0.0 ||
                view.bounds.size.height <= 0.0)
            {
                return;
            }
            const bool is_plain_bg_view = [view isKindOfClass:[UILabel class]] ||
                                          [view isKindOfClass:[NatuiImageView class]] ||
                                          ([view class] == [UIView class]);
            if (!is_plain_bg_view || view.backgroundColor == nil)
            {
                return;
            }
            CALayer* const layer = view.layer;
            if (layer == nil || layer.cornerRadius > 0.01 || layer.borderWidth > 0.01 || layer.mask != nil ||
                layer.shadowOpacity > 0.001)
            {
                return;
            }
            UIColor* const orig_bg = view.backgroundColor;
            UIColor* const resolved_bg = [orig_bg resolvedColorWithTraitCollection:host.traitCollection];
            if (resolved_bg == nil || CGColorGetAlpha(resolved_bg.CGColor) <= 0.001)
            {
                return;
            }
            const CGRect host_rect = [view convertRect:view.bounds toView:host];
            const bool unit_axis_aligned =
                std::abs(host_rect.size.width - view.bounds.size.width) < 1e-3 &&
                std::abs(host_rect.size.height - view.bounds.size.height) < 1e-3;
            if (!unit_axis_aligned)
            {
                return;
            }
            const double sc = static_cast<double>(render_scale);
            const double hx0 = static_cast<double>(host_rect.origin.x) * sc;
            const double hy0 = static_cast<double>(host_rect.origin.y) * sc;
            const double hx1 = static_cast<double>(CGRectGetMaxX(host_rect)) * sc;
            const double hy1 = static_cast<double>(CGRectGetMaxY(host_rect)) * sc;
            const auto is_frac = [](double v) { return std::abs(v - std::round(v)) >= 1e-3; };
            if (!is_frac(hx0) && !is_frac(hy0) && !is_frac(hx1) && !is_frac(hy1))
            {
                return;
            }
            const int px0 = static_cast<int>(std::floor(hx0 + 0.5 - 1e-6));
            const int py0 = static_cast<int>(std::floor(hy0 + 0.5 - 1e-6));
            const int px1 = static_cast<int>(std::floor(hx1 + 0.5 - 1e-6));
            const int py1 = static_cast<int>(std::floor(hy1 + 0.5 - 1e-6));
            if (px1 <= px0 || py1 <= py0)
            {
                return;
            }
            CALayer* const super_layer = view.superview.layer;
            if (super_layer == nil)
            {
                return;
            }
            const NSUInteger idx = [super_layer.sublayers indexOfObjectIdenticalTo:layer];
            if (idx == NSNotFound)
            {
                return;
            }
            const CGRect snapped_host = CGRectMake(static_cast<CGFloat>(static_cast<double>(px0) / sc),
                                                   static_cast<CGFloat>(static_cast<double>(py0) / sc),
                                                   static_cast<CGFloat>(static_cast<double>(px1 - px0) / sc),
                                                   static_cast<CGFloat>(static_cast<double>(py1 - py0) / sc));
            const CGRect snapped_super = [host convertRect:snapped_host toView:view.superview];
            CALayer* const bg_layer = [CALayer layer];
            bg_layer.frame = snapped_super;
            bg_layer.backgroundColor = resolved_bg.CGColor;
            [super_layer insertSublayer:bg_layer atIndex:static_cast<unsigned int>(idx)];
            saved.push_back(saved_snapped_bg_state{view, orig_bg, bg_layer});
            view.backgroundColor = [UIColor clearColor];
        }

        struct saved_fractional_label_state
        {
            UILabel* label{nil};
            CALayer* temp_layer{nil};
            float prev_opacity{1.0F};
        };

        [[nodiscard]] bool extract_srgb_rgba(UIColor* color, UITraitCollection* traits, double& out_r, double& out_g,
                                             double& out_b, double& out_a)
        {
            if (color == nil)
            {
                return false;
            }
            UIColor* const resolved =
                (traits != nil) ? [color resolvedColorWithTraitCollection:traits] : color;
            if (resolved == nil || resolved.CGColor == nullptr)
            {
                return false;
            }
            CGColorSpaceRef const srgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
            if (srgb == nullptr)
            {
                return false;
            }
            CGColorRef const matched =
                CGColorCreateCopyByMatchingToColorSpace(srgb, kCGRenderingIntentDefault, resolved.CGColor, nullptr);
            CGColorSpaceRelease(srgb);
            if (matched == nullptr)
            {
                return false;
            }
            const std::size_t n = CGColorGetNumberOfComponents(matched);
            const CGFloat* const c = CGColorGetComponents(matched);
            bool ok = false;
            if (c != nullptr && n >= 4U)
            {
                out_r = std::clamp(static_cast<double>(c[0]), 0.0, 1.0);
                out_g = std::clamp(static_cast<double>(c[1]), 0.0, 1.0);
                out_b = std::clamp(static_cast<double>(c[2]), 0.0, 1.0);
                out_a = std::clamp(static_cast<double>(c[3]), 0.0, 1.0);
                ok = true;
            }
            else if (c != nullptr && n == 2U)
            {
                const double g = std::clamp(static_cast<double>(c[0]), 0.0, 1.0);
                out_r = g;
                out_g = g;
                out_b = g;
                out_a = std::clamp(static_cast<double>(c[1]), 0.0, 1.0);
                ok = true;
            }
            CGColorRelease(matched);
            return ok;
        }

        [[nodiscard]] bool color_has_intermediate_channel(UIColor* col, UITraitCollection* traits)
        {
            double r = 0.0;
            double g = 0.0;
            double b = 0.0;
            double a = 0.0;
            if (!extract_srgb_rgba(col, traits, r, g, b, a))
            {
                return false;
            }
#if TARGET_OS_MACCATALYST
            if (a < 0.998)
            {
                return false;
            }
#else
            if (a < 0.998)
            {
                return true;
            }
#endif
            return (r > 0.002 && r < 0.998) || (g > 0.002 && g < 0.998) || (b > 0.002 && b < 0.998);
        }

        [[nodiscard]] bool label_needs_16bit_color(UILabel* lbl, UIColor* safe_bg)
        {
            if (lbl == nil || safe_bg == nil)
            {
                return false;
            }
            if (lbl.attributedText != nil && lbl.attributedText.length > 0U)
            {
                __block bool has_colored_fg = false;
                __block bool has_unsupported_span = false;
                const NSRange full_range = NSMakeRange(0, lbl.attributedText.length);
                [lbl.attributedText
                    enumerateAttributesInRange:full_range
                                       options:0
                                    usingBlock:^(NSDictionary<NSAttributedStringKey, id>* attrs, NSRange range,
                                                 BOOL* stop) {
                                        if (range.length < full_range.length ||
                                            attrs[NSBackgroundColorAttributeName] != nil)
                                        {
                                            has_unsupported_span = true;
                                            *stop = YES;
                                            return;
                                        }
                                        id fg = attrs[NSForegroundColorAttributeName];
                                        if ([fg isKindOfClass:[UIColor class]] &&
                                            color_has_intermediate_channel(static_cast<UIColor*>(fg),
                                                                           lbl.traitCollection))
                                        {
                                            has_colored_fg = true;
                                        }
                                    }];
                if (has_unsupported_span)
                {
                    return false;
                }
#if TARGET_OS_MACCATALYST
                return has_colored_fg;
            }
            return color_has_intermediate_channel(lbl.textColor, lbl.traitCollection);
#else
                return has_colored_fg || color_has_intermediate_channel(safe_bg, lbl.traitCollection);
            }
            return color_has_intermediate_channel(lbl.textColor, lbl.traitCollection) ||
                   color_has_intermediate_channel(safe_bg, lbl.traitCollection);
#endif
        }

        [[nodiscard]] UIColor* resolve_safe_opaque_label_bg(UILabel* lbl, UIView* host, UIColor* host_bg,
                                                            std::vector<CGRect>* out_unsafe_host_rects = nullptr)
        {
            if (lbl == nil || host == nil)
            {
                return nil;
            }
            if (lbl.backgroundColor != nil)
            {
                double r = 0.0;
                double g = 0.0;
                double b = 0.0;
                double a = 0.0;
                if (extract_srgb_rgba(lbl.backgroundColor, lbl.traitCollection, r, g, b, a) && a >= 0.01)
                {
                    return nil;
                }
            }
            if (lbl.layer.backgroundColor != nullptr && CGColorGetAlpha(lbl.layer.backgroundColor) >= 0.01)
            {
                return nil;
            }
            UIView* cur = lbl;
            UIView* anc = lbl.superview;
            while (anc != nil)
            {
                if (anc.hidden || anc.alpha < 0.999 || anc.layer == nil || anc.layer.contents != nil ||
                    anc.layer.mask != nil)
                {
                    return nil;
                }
                const CGRect rect_in_anc = [lbl convertRect:lbl.bounds toView:anc];
                bool skip_corner_check = false;
                if ([anc isKindOfClass:[UIButton class]])
                {
                    UIButton* const btn = static_cast<UIButton*>(anc);
                    if (btn.currentBackgroundImage != nil || btn.configuration != nil)
                    {
                        return nil;
                    }
                    if (anc.layer.borderWidth <= 0.01 && anc.backgroundColor != nil &&
                        CGRectContainsRect(CGRectInset(anc.bounds, 3.0, 2.0), rect_in_anc))
                    {
                        double r = 0.0;
                        double g = 0.0;
                        double b = 0.0;
                        double a = 0.0;
                        if (extract_srgb_rgba(anc.backgroundColor, anc.traitCollection, r, g, b, a) && a >= 0.999)
                        {
                            for (UIView* sib in anc.subviews)
                            {
                                if (sib == cur)
                                {
                                    break;
                                }
                                if (!sib.hidden && sib.alpha > 0.001 && !CGRectIsEmpty(sib.frame))
                                {
                                    const CGRect check_frame =
                                        ([sib isKindOfClass:[UISearchBar class]] ||
                                         (sib.layer != nil && sib.layer.shadowOpacity > 0.001))
                                            ? CGRectInset(sib.frame, -40.0, -40.0)
                                            : sib.frame;
                                    if (CGRectIntersectsRect(check_frame, rect_in_anc))
                                    {
                                        return nil;
                                    }
                                }
                            }
                            for (CALayer* sl in anc.layer.sublayers)
                            {
                                if (sl == cur.layer)
                                {
                                    break;
                                }
                                if (sl.hidden || sl.opacity <= 0.001 || CGRectIsEmpty(sl.frame) ||
                                    !CGRectIntersectsRect(sl.frame, rect_in_anc))
                                {
                                    continue;
                                }
                                if ([sl isKindOfClass:[CAGradientLayer class]] ||
                                    [sl isKindOfClass:[CAShapeLayer class]] || sl.contents != nil)
                                {
                                    return nil;
                                }
                                if (sl.delegate == nil && sl.backgroundColor != nullptr)
                                {
                                    const CGFloat sla = CGColorGetAlpha(sl.backgroundColor) * sl.opacity;
                                    if (sla >= 0.999 && CGRectContainsRect(sl.frame, rect_in_anc))
                                    {
                                        return [UIColor colorWithCGColor:sl.backgroundColor];
                                    }
                                    return nil;
                                }
                            }
                            return [UIColor colorWithRed:r green:g blue:b alpha:1.0];
                        }
                    }
                    if (anc.layer.borderWidth <= 0.01 && anc.layer.shadowOpacity <= 0.001 &&
                        !anc.clipsToBounds && !anc.layer.masksToBounds)
                    {
                        double tr = 0.0;
                        double tg = 0.0;
                        double tb = 0.0;
                        double ta = 0.0;
                        const bool bg_clear =
                            (anc.backgroundColor == nil) ||
                            (extract_srgb_rgba(anc.backgroundColor, anc.traitCollection, tr, tg, tb, ta) &&
                             ta <= 0.001);
                        const bool lbg_clear =
                            (anc.layer.backgroundColor == nullptr) ||
                            (CGColorGetAlpha(anc.layer.backgroundColor) <= 0.001);
                        if (bg_clear && lbg_clear)
                        {
                            skip_corner_check = true;
                        }
                    }
                }
                if ((!skip_corner_check && anc.layer.cornerRadius > 0.01) || anc.layer.borderWidth > 0.01 ||
                    anc.layer.shadowOpacity > 0.001)
                {
                    return nil;
                }
                if ([anc isKindOfClass:[UIImageView class]] || [anc isKindOfClass:[NatuiShapeView class]] ||
                    [anc isKindOfClass:[NatuiBorderView class]])
                {
                    return nil;
                }
                for (UIView* sib in anc.subviews)
                {
                    if (sib == cur)
                    {
                        break;
                    }
                    if (!sib.hidden && sib.alpha > 0.001 && !CGRectIsEmpty(sib.frame))
                    {
                        const CGRect check_frame =
                            ([sib isKindOfClass:[UISearchBar class]] ||
                             (sib.layer != nil && sib.layer.shadowOpacity > 0.001))
                                ? CGRectInset(sib.frame, -40.0, -40.0)
                                : sib.frame;
                        if (CGRectIntersectsRect(check_frame, rect_in_anc))
                        {
                            if (out_unsafe_host_rects == nullptr)
                            {
                                return nil;
                            }
                            const CGRect excl = CGRectInset([anc convertRect:check_frame toView:host], -1.0, -1.0);
                            if (CGRectContainsRect(excl, [lbl convertRect:lbl.bounds toView:host]))
                            {
                                return nil;
                            }
                            out_unsafe_host_rects->push_back(excl);
                            continue;
                        }
                    }
                }
                for (CALayer* sl in anc.layer.sublayers)
                {
                    if (sl == cur.layer)
                    {
                        break;
                    }
                    if (sl.hidden || sl.opacity <= 0.001 || CGRectIsEmpty(sl.frame) ||
                        !CGRectIntersectsRect(sl.frame, rect_in_anc))
                    {
                        continue;
                    }
                    if (out_unsafe_host_rects != nullptr && sl.delegate != nil &&
                        [sl.delegate isKindOfClass:[UIView class]])
                    {
                        continue;
                    }
                    if ([sl isKindOfClass:[CAGradientLayer class]] || [sl isKindOfClass:[CAShapeLayer class]] ||
                        sl.contents != nil)
                    {
                        if (out_unsafe_host_rects == nullptr)
                        {
                            return nil;
                        }
                        const CGRect excl = CGRectInset([anc convertRect:sl.frame toView:host], -1.0, -1.0);
                        if (CGRectContainsRect(excl, [lbl convertRect:lbl.bounds toView:host]))
                        {
                            return nil;
                        }
                        out_unsafe_host_rects->push_back(excl);
                        continue;
                    }
                    if (sl.delegate == nil && sl.backgroundColor != nullptr)
                    {
                        const CGFloat sla = CGColorGetAlpha(sl.backgroundColor) * sl.opacity;
                        if (sla >= 0.999 && CGRectContainsRect(sl.frame, rect_in_anc))
                        {
                            return [UIColor colorWithCGColor:sl.backgroundColor];
                        }
                        if (out_unsafe_host_rects == nullptr)
                        {
                            return nil;
                        }
                        const CGRect excl = CGRectInset([anc convertRect:sl.frame toView:host], -1.0, -1.0);
                        if (CGRectContainsRect(excl, [lbl convertRect:lbl.bounds toView:host]))
                        {
                            return nil;
                        }
                        out_unsafe_host_rects->push_back(excl);
                        continue;
                    }
                }
                if (anc.backgroundColor != nil)
                {
                    double r = 0.0;
                    double g = 0.0;
                    double b = 0.0;
                    double a = 0.0;
                    if (extract_srgb_rgba(anc.backgroundColor, anc.traitCollection, r, g, b, a))
                    {
                        if (a >= 0.999)
                        {
                            return [UIColor colorWithRed:r green:g blue:b alpha:1.0];
                        }
                        if (a >= 0.01)
                        {
                            return nil;
                        }
                    }
                }
                if (anc.layer.backgroundColor != nullptr)
                {
                    const CGFloat la = CGColorGetAlpha(anc.layer.backgroundColor);
                    if (la >= 0.999)
                    {
                        return [UIColor colorWithCGColor:anc.layer.backgroundColor];
                    }
                    if (la >= 0.01)
                    {
                        return nil;
                    }
                }
                if (anc == host)
                {
                    return host_bg;
                }
                cur = anc;
                anc = anc.superview;
            }
            return nil;
        }

        [[nodiscard]] CGImageRef render_label_16bit_cgimage(UILabel* lbl, CGFloat render_scale, int px_w, int px_h,
                                                            double tx_pt, double ty_pt, UIColor* fill_bg)
        {
            if (lbl == nil || px_w <= 0 || px_h <= 0 || px_w > 4096 || px_h > 4096)
            {
                return nullptr;
            }
            CGColorSpaceRef const srgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
            if (srgb == nullptr)
            {
                return nullptr;
            }
            const std::size_t w = static_cast<std::size_t>(px_w);
            const std::size_t h = static_cast<std::size_t>(px_h);
            const std::size_t n_px = w * h;
            std::vector<std::uint16_t> buf16(n_px * 4U, 0U);
            constexpr CGBitmapInfo k_info16 =
                static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedLast) | kCGBitmapByteOrder16Host;
            CGContextRef const cg16 =
                CGBitmapContextCreate(buf16.data(), w, h, 16U, w * 8U, srgb, k_info16);
            if (cg16 == nullptr)
            {
                CGColorSpaceRelease(srgb);
                return nullptr;
            }
            CGContextTranslateCTM(cg16, 0.0, static_cast<CGFloat>(h));
            CGContextScaleCTM(cg16, render_scale, -render_scale);
#if TARGET_OS_MACCATALYST
            CGContextSetAllowsFontSmoothing(cg16, true);
            CGContextSetShouldSmoothFonts(cg16, true);
#else
            CGContextSetAllowsFontSmoothing(cg16, false);
            CGContextSetShouldSmoothFonts(cg16, false);
#endif
            CGContextSetShouldAntialias(cg16, true);
            UIGraphicsPushContext(cg16);
            CGContextTranslateCTM(cg16, static_cast<CGFloat>(tx_pt), static_cast<CGFloat>(ty_pt));
            CGContextClipToRect(cg16, lbl.bounds);
            [lbl drawTextInRect:lbl.bounds];
            UIGraphicsPopContext();
            CGContextRelease(cg16);

            bool has_bg = false;
            std::uint32_t bg_r16 = 0U;
            std::uint32_t bg_g16 = 0U;
            std::uint32_t bg_b16 = 0U;
            if (fill_bg != nil)
            {
                double br = 0.0;
                double bg = 0.0;
                double bb = 0.0;
                double ba = 0.0;
                if (extract_srgb_rgba(fill_bg, lbl.traitCollection, br, bg, bb, ba) && ba >= 0.999)
                {
                    bg_r16 = static_cast<std::uint32_t>(std::clamp<long>(std::lround(br * 65535.0), 0L, 65535L));
                    bg_g16 = static_cast<std::uint32_t>(std::clamp<long>(std::lround(bg * 65535.0), 0L, 65535L));
                    bg_b16 = static_cast<std::uint32_t>(std::clamp<long>(std::lround(bb * 65535.0), 0L, 65535L));
                    has_bg = true;
                }
            }

            std::vector<std::uint8_t> buf8(n_px * 4U, 0U);
            if (has_bg)
            {
                for (std::size_t i = 0U; i < n_px; ++i)
                {
                    const std::size_t o = i * 4U;
                    const std::uint32_t a16 = buf16[o + 3U];
                    if (a16 == 0U)
                    {
                        continue;
                    }
                    const std::uint32_t inv_a16 = 65535U - a16;
                    const std::uint32_t out_r16 = std::min<std::uint32_t>(
                        65535U, static_cast<std::uint32_t>(buf16[o + 0U]) + ((bg_r16 * inv_a16 + 32768U) / 65535U));
                    const std::uint32_t out_g16 = std::min<std::uint32_t>(
                        65535U, static_cast<std::uint32_t>(buf16[o + 1U]) + ((bg_g16 * inv_a16 + 32768U) / 65535U));
                    const std::uint32_t out_b16 = std::min<std::uint32_t>(
                        65535U, static_cast<std::uint32_t>(buf16[o + 2U]) + ((bg_b16 * inv_a16 + 32768U) / 65535U));
                    buf8[o + 0U] = static_cast<std::uint8_t>((out_r16 * 255U + 32768U) / 65535U);
                    buf8[o + 1U] = static_cast<std::uint8_t>((out_g16 * 255U + 32768U) / 65535U);
                    buf8[o + 2U] = static_cast<std::uint8_t>((out_b16 * 255U + 32768U) / 65535U);
                    buf8[o + 3U] = 255U;
                }
            }
            else
            {
                for (std::size_t i = 0U; i < n_px; ++i)
                {
                    const std::size_t o = i * 4U;
                    buf8[o + 0U] = static_cast<std::uint8_t>(
                        (static_cast<std::uint32_t>(buf16[o + 0U]) * 255U + 32768U) / 65535U);
                    buf8[o + 1U] = static_cast<std::uint8_t>(
                        (static_cast<std::uint32_t>(buf16[o + 1U]) * 255U + 32768U) / 65535U);
                    buf8[o + 2U] = static_cast<std::uint8_t>(
                        (static_cast<std::uint32_t>(buf16[o + 2U]) * 255U + 32768U) / 65535U);
                    buf8[o + 3U] = static_cast<std::uint8_t>(
                        (static_cast<std::uint32_t>(buf16[o + 3U]) * 255U + 32768U) / 65535U);
                }
            }
            constexpr CGBitmapInfo k_info8 =
                static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedLast) | kCGBitmapByteOrder32Big;
            CGContextRef const cg8 = CGBitmapContextCreate(buf8.data(), w, h, 8U, w * 4U, srgb, k_info8);
            CGImageRef out_cg = nullptr;
            if (cg8 != nullptr)
            {
                out_cg = CGBitmapContextCreateImage(cg8);
                CGContextRelease(cg8);
            }
            CGColorSpaceRelease(srgb);
            return out_cg;
        }

        void prepare_fractional_labels(UIView* view, UIView* host, CGFloat render_scale, UIColor* host_bg,
                                       std::vector<saved_fractional_label_state>& saved)
        {
            if (view == nil || view.hidden || view.alpha <= 0.0)
            {
                return;
            }
            if (([view isKindOfClass:[UIControl class]] && ![view isKindOfClass:[UIButton class]]) ||
                [view isKindOfClass:[UISearchBar class]] ||
                [view isKindOfClass:[UITextView class]] || [view isKindOfClass:[UIProgressView class]] ||
                [view isKindOfClass:[UIActivityIndicatorView class]] || [view isKindOfClass:[WKWebView class]] ||
                [view isKindOfClass:[NatuiTableCellView class]])
            {
                return;
            }
            for (UIView* sub in view.subviews)
            {
                prepare_fractional_labels(sub, host, render_scale, host_bg, saved);
            }
            if (![view isKindOfClass:[UILabel class]] || view == host || view.superview == nil ||
                view.alpha < 0.999 || view.bounds.size.width <= 0.0 || view.bounds.size.height <= 0.0 ||
                view.subviews.count > 0U)
            {
                return;
            }
            const bool has_local_transform = !CGAffineTransformIsIdentity(view.transform);
            UILabel* const lbl = static_cast<UILabel*>(view);
            CALayer* const layer = lbl.layer;
            if (layer == nil || layer.cornerRadius > 0.01 || layer.borderWidth > 0.01 || layer.mask != nil ||
                layer.shadowOpacity > 0.001)
            {
                return;
            }
            const CGRect host_rect = [lbl convertRect:lbl.bounds toView:host];
            if (!CGRectIntersectsRect(host_rect, host.bounds))
            {
                return;
            }
            const bool unit_axis_aligned =
                std::abs(host_rect.size.width - lbl.bounds.size.width) < 1e-3 &&
                std::abs(host_rect.size.height - lbl.bounds.size.height) < 1e-3;
            const bool is_transformed = has_local_transform || !unit_axis_aligned;
            const double sc = static_cast<double>(render_scale);
            if (is_transformed)
            {
                const CGPoint p00 = [lbl convertPoint:CGPointMake(0.0, 0.0) toView:host];
                const CGPoint p10 = [lbl convertPoint:CGPointMake(1.0, 0.0) toView:host];
                const CGPoint p01 = [lbl convertPoint:CGPointMake(0.0, 1.0) toView:host];
                const CGPoint p11 = [lbl convertPoint:CGPointMake(1.0, 1.0) toView:host];
                const double a = static_cast<double>(p10.x - p00.x);
                const double b = static_cast<double>(p10.y - p00.y);
                const double c = static_cast<double>(p01.x - p00.x);
                const double d = static_cast<double>(p01.y - p00.y);
                const double tx = static_cast<double>(p00.x);
                const double ty = static_cast<double>(p00.y);
                if (std::abs((tx + a + c) - static_cast<double>(p11.x)) > 1e-3 ||
                    std::abs((ty + b + d) - static_cast<double>(p11.y)) > 1e-3 ||
                    std::abs((a * d) - (b * c)) < 1e-4)
                {
                    return;
                }
                UIView* target_view = lbl.superview;
                UIView* anchor_child = lbl;
                while (target_view != nil && target_view != host)
                {
                    const CGPoint tp00 = [target_view convertPoint:CGPointMake(0.0, 0.0) toView:host];
                    const CGPoint tp10 = [target_view convertPoint:CGPointMake(1.0, 0.0) toView:host];
                    const CGPoint tp01 = [target_view convertPoint:CGPointMake(0.0, 1.0) toView:host];
                    const double aa = static_cast<double>(tp10.x - tp00.x);
                    const double ab = static_cast<double>(tp10.y - tp00.y);
                    const double ac = static_cast<double>(tp01.x - tp00.x);
                    const double ad = static_cast<double>(tp01.y - tp00.y);
                    if (std::abs(aa - 1.0) < 1e-3 && std::abs(ab) < 1e-3 && std::abs(ac) < 1e-3 &&
                        std::abs(ad - 1.0) < 1e-3)
                    {
                        break;
                    }
                    if (target_view.superview == nil ||
                        (target_view.clipsToBounds && ![target_view isKindOfClass:[UIButton class]]) ||
                        target_view.alpha < 0.999)
                    {
                        return;
                    }
                    anchor_child = target_view;
                    target_view = target_view.superview;
                }
                if (target_view == nil)
                {
                    return;
                }
                CALayer* const target_layer = target_view.layer;
                if (target_layer == nil)
                {
                    return;
                }
                const NSUInteger anchor_idx = [target_layer.sublayers indexOfObjectIdenticalTo:anchor_child.layer];
                if (anchor_idx == NSNotFound)
                {
                    return;
                }
                const double dst_w_f = static_cast<double>(lbl.bounds.size.width) * sc;
                const double dst_h_f = static_cast<double>(lbl.bounds.size.height) * sc;
                const int local_w = std::max(1, static_cast<int>(std::ceil(dst_w_f - 1e-4)));
                const int local_h = std::max(1, static_cast<int>(std::ceil(dst_h_f - 1e-4)));
                if (local_w > 4096 || local_h > 4096)
                {
                    return;
                }
                const int pad_w = local_w + 2;
                const int pad_h = local_h + 2;
                const double lx0 = -1.0 / sc;
                const double ly0 = -1.0 / sc;
                const double lx1 = static_cast<double>(local_w + 1) / sc;
                const double ly1 = static_cast<double>(local_h + 1) / sc;
                double min_hx_px = 1e30;
                double min_hy_px = 1e30;
                double max_hx_px = -1e30;
                double max_hy_px = -1e30;
                const double corners_x[4] = {lx0, lx1, lx0, lx1};
                const double corners_y[4] = {ly0, ly0, ly1, ly1};
                for (int ci = 0; ci < 4; ++ci)
                {
                    const double hx_px = ((a * corners_x[ci]) + (c * corners_y[ci]) + tx) * sc;
                    const double hy_px = ((b * corners_x[ci]) + (d * corners_y[ci]) + ty) * sc;
                    min_hx_px = std::min(min_hx_px, hx_px);
                    min_hy_px = std::min(min_hy_px, hy_px);
                    max_hx_px = std::max(max_hx_px, hx_px);
                    max_hy_px = std::max(max_hy_px, hy_px);
                }
                const int ix0_i = static_cast<int>(std::floor(min_hx_px)) - 1;
                const int iy0_i = static_cast<int>(std::floor(min_hy_px)) - 1;
                const int ix1_i = static_cast<int>(std::ceil(max_hx_px)) + 1;
                const int iy1_i = static_cast<int>(std::ceil(max_hy_px)) + 1;
                const int out_w = ix1_i - ix0_i;
                const int out_h = iy1_i - iy0_i;
                if (out_w < 1 || out_w > 4096 || out_h < 1 || out_h > 4096)
                {
                    return;
                }
                CGImageRef src_cg = nullptr;
                CGImageRef owned_src_cg = nullptr;
                const double* opaque_bg_ptr = nullptr;
                const CGRect* unsafe_px_ptr = nullptr;
                std::size_t unsafe_px_count = 0U;
                double bg_rgb[3] = {0.0, 0.0, 0.0};
                std::vector<CGRect> unsafe_px_rects;
                if ((lbl.text.length > 0U || lbl.attributedText.length > 0U) && lbl.shadowColor == nil)
                {
                    std::vector<CGRect> unsafe_host_rects;
                    UIColor* const safe_bg = resolve_safe_opaque_label_bg(lbl, host, host_bg, &unsafe_host_rects);
                    if (safe_bg != nil && label_needs_16bit_color(lbl, safe_bg))
                    {
                        double br = 0.0;
                        double bg = 0.0;
                        double bb = 0.0;
                        double ba = 0.0;
                        if (extract_srgb_rgba(safe_bg, lbl.traitCollection, br, bg, bb, ba) && ba >= 0.999)
                        {
                            owned_src_cg = render_label_16bit_cgimage(lbl, render_scale, pad_w, pad_h, 1.0 / sc,
                                                                      1.0 / sc, nil);
                            if (owned_src_cg != nullptr)
                            {
                                src_cg = owned_src_cg;
                                bg_rgb[0] = br * 255.0;
                                bg_rgb[1] = bg * 255.0;
                                bg_rgb[2] = bb * 255.0;
                                opaque_bg_ptr = bg_rgb;
                                unsafe_px_rects.reserve(unsafe_host_rects.size());
                                for (const CGRect& hr : unsafe_host_rects)
                                {
                                    unsafe_px_rects.push_back(CGRectMake(hr.origin.x * sc, hr.origin.y * sc,
                                                                         hr.size.width * sc, hr.size.height * sc));
                                }
                                if (!unsafe_px_rects.empty())
                                {
                                    unsafe_px_ptr = unsafe_px_rects.data();
                                    unsafe_px_count = unsafe_px_rects.size();
                                }
                            }
                        }
                    }
                }
                UIImage* local_img = nil;
                if (src_cg == nullptr)
                {
                    UIGraphicsImageRendererFormat* const lfmt = [UIGraphicsImageRendererFormat defaultFormat];
                    lfmt.scale = render_scale;
                    lfmt.opaque = NO;
                    lfmt.preferredRange = UIGraphicsImageRendererFormatRangeStandard;
                    UIGraphicsImageRenderer* const lren = [[UIGraphicsImageRenderer alloc]
                        initWithSize:CGSizeMake(static_cast<CGFloat>(static_cast<double>(pad_w) / sc),
                                                static_cast<CGFloat>(static_cast<double>(pad_h) / sc))
                              format:lfmt];
                    local_img = [lren imageWithActions:^(UIGraphicsImageRendererContext* lctx) {
                        CGContextRef const lcg = lctx.CGContext;
#if TARGET_OS_MACCATALYST
                        CGContextSetAllowsFontSmoothing(lcg, true);
                        CGContextSetShouldSmoothFonts(lcg, true);
#else
                        CGContextSetAllowsFontSmoothing(lcg, false);
                        CGContextSetShouldSmoothFonts(lcg, false);
#endif
                        CGContextSetShouldAntialias(lcg, true);
                        CGContextTranslateCTM(lcg, static_cast<CGFloat>(1.0 / sc), static_cast<CGFloat>(1.0 / sc));
                        CGContextClipToRect(lcg, lbl.bounds);
                        [layer renderInContext:lcg];
                    }];
                    if (local_img == nil || local_img.CGImage == nullptr)
                    {
                        return;
                    }
                    src_cg = local_img.CGImage;
                }
                CGImageRef const warped_cg = natui_uikit_detail::create_bilinear_affine_cgimage(
                    src_cg, out_w, out_h, static_cast<double>(ix0_i), static_cast<double>(iy0_i), sc, a, b, c, d, tx,
                    ty, opaque_bg_ptr, unsafe_px_ptr, unsafe_px_count);
                if (owned_src_cg != nullptr)
                {
                    CGImageRelease(owned_src_cg);
                }
                if (warped_cg == nullptr)
                {
                    return;
                }
                const CGRect snapped_host = CGRectMake(static_cast<CGFloat>(static_cast<double>(ix0_i) / sc),
                                                       static_cast<CGFloat>(static_cast<double>(iy0_i) / sc),
                                                       static_cast<CGFloat>(static_cast<double>(out_w) / sc),
                                                       static_cast<CGFloat>(static_cast<double>(out_h) / sc));
                CALayer* const txt_layer = [CALayer layer];
                txt_layer.frame = [host convertRect:snapped_host toView:target_view];
                txt_layer.contents = (__bridge id)warped_cg;
                txt_layer.contentsScale = render_scale;
                txt_layer.magnificationFilter = kCAFilterNearest;
                txt_layer.minificationFilter = kCAFilterNearest;
                CGImageRelease(warped_cg);
                const NSUInteger insert_idx = (target_view == lbl.superview) ? anchor_idx : (anchor_idx + 1U);
                [target_layer insertSublayer:txt_layer atIndex:static_cast<unsigned int>(insert_idx)];
                saved.push_back(saved_fractional_label_state{lbl, txt_layer, layer.opacity});
                layer.opacity = 0.0F;
                return;
            }
            const double hx = static_cast<double>(host_rect.origin.x) * sc;
            const double hy = static_cast<double>(host_rect.origin.y) * sc;
            const double ix0 = std::floor(hx + 1e-6);
            const double iy0 = std::floor(hy + 1e-6);
            const double fx = std::max(0.0, hx - ix0);
            const double fy = std::max(0.0, hy - iy0);
            if (fx < 1e-3 && fy < 1e-3)
            {
                if ((lbl.text.length > 0U || lbl.attributedText.length > 0U) && lbl.shadowColor == nil)
                {
                    UIColor* const safe_bg = resolve_safe_opaque_label_bg(lbl, host, host_bg);
                    if (safe_bg != nil && label_needs_16bit_color(lbl, safe_bg))
                    {
                        const double dst_w_f = static_cast<double>(lbl.bounds.size.width) * sc;
                        const double dst_h_f = static_cast<double>(lbl.bounds.size.height) * sc;
                        const int local_w = std::max(1, static_cast<int>(std::ceil(dst_w_f - 1e-4)));
                        const int local_h = std::max(1, static_cast<int>(std::ceil(dst_h_f - 1e-4)));
                        CALayer* const super_layer = lbl.superview.layer;
                        const NSUInteger idx =
                            (super_layer != nil) ? [super_layer.sublayers indexOfObjectIdenticalTo:layer] : NSNotFound;
                        if (local_w <= 4096 && local_h <= 4096 && idx != NSNotFound)
                        {
                            CGImageRef const cg8 =
                                render_label_16bit_cgimage(lbl, render_scale, local_w, local_h, 0.0, 0.0, safe_bg);
                            if (cg8 != nullptr)
                            {
                                CALayer* const txt_layer = [CALayer layer];
                                txt_layer.frame = CGRectMake(
                                    lbl.frame.origin.x, lbl.frame.origin.y,
                                    static_cast<CGFloat>(static_cast<double>(local_w) / sc),
                                    static_cast<CGFloat>(static_cast<double>(local_h) / sc));
                                txt_layer.contents = (__bridge id)cg8;
                                txt_layer.contentsScale = render_scale;
                                txt_layer.magnificationFilter = kCAFilterNearest;
                                txt_layer.minificationFilter = kCAFilterNearest;
                                CGImageRelease(cg8);
                                [super_layer insertSublayer:txt_layer atIndex:static_cast<unsigned int>(idx)];
                                saved.push_back(saved_fractional_label_state{lbl, txt_layer, layer.opacity});
                                layer.opacity = 0.0F;
                            }
                        }
                    }
                }
                return;
            }
            const double dst_w_f = static_cast<double>(lbl.bounds.size.width) * sc;
            const double dst_h_f = static_cast<double>(lbl.bounds.size.height) * sc;
            const int local_w = std::max(1, static_cast<int>(std::ceil(dst_w_f - 1e-4)));
            const int local_h = std::max(1, static_cast<int>(std::ceil(dst_h_f - 1e-4)));
            if (local_w > 4096 || local_h > 4096)
            {
                return;
            }
            const int pad_w = local_w + 2;
            const int pad_h = local_h + 2;
            const int out_w = std::max(1, static_cast<int>(std::ceil(hx + static_cast<double>(local_w) - 1e-4)) -
                                              static_cast<int>(ix0));
            const int out_h = std::max(1, static_cast<int>(std::ceil(hy + static_cast<double>(local_h) - 1e-4)) -
                                              static_cast<int>(iy0));
            CALayer* const super_layer = lbl.superview.layer;
            if (super_layer == nil)
            {
                return;
            }
            const NSUInteger idx = [super_layer.sublayers indexOfObjectIdenticalTo:layer];
            if (idx == NSNotFound)
            {
                return;
            }
            CGImageRef shifted_cg = nullptr;
            if ((lbl.text.length > 0U || lbl.attributedText.length > 0U) && lbl.shadowColor == nil)
            {
                UIColor* const safe_bg = resolve_safe_opaque_label_bg(lbl, host, host_bg);
                if (safe_bg != nil && label_needs_16bit_color(lbl, safe_bg))
                {
                    double br = 0.0;
                    double bg = 0.0;
                    double bb = 0.0;
                    double ba = 0.0;
                    if (extract_srgb_rgba(safe_bg, lbl.traitCollection, br, bg, bb, ba) && ba >= 0.999)
                    {
                        CGImageRef const local_cg = render_label_16bit_cgimage(lbl, render_scale, pad_w, pad_h,
                                                                               1.0 / sc, 1.0 / sc, nil);
                        if (local_cg != nullptr)
                        {
                            const double bg_rgb[3] = {br * 255.0, bg * 255.0, bb * 255.0};
                            shifted_cg = natui_uikit_detail::create_bilinear_upscaled_cgimage(
                                local_cg, out_w, out_h, fx - 1.0, fy - 1.0, static_cast<double>(pad_w),
                                static_cast<double>(pad_h), false, false, bg_rgb);
                            CGImageRelease(local_cg);
                        }
                    }
                }
            }
            if (shifted_cg == nullptr)
            {
                UIGraphicsImageRendererFormat* const lfmt = [UIGraphicsImageRendererFormat defaultFormat];
                lfmt.scale = render_scale;
                lfmt.opaque = NO;
                lfmt.preferredRange = UIGraphicsImageRendererFormatRangeStandard;
                UIGraphicsImageRenderer* const lren = [[UIGraphicsImageRenderer alloc]
                    initWithSize:CGSizeMake(static_cast<CGFloat>(static_cast<double>(pad_w) / sc),
                                            static_cast<CGFloat>(static_cast<double>(pad_h) / sc))
                          format:lfmt];
                UIImage* const local_img = [lren imageWithActions:^(UIGraphicsImageRendererContext* lctx) {
                    CGContextRef const lcg = lctx.CGContext;
#if TARGET_OS_MACCATALYST
                    CGContextSetAllowsFontSmoothing(lcg, true);
                    CGContextSetShouldSmoothFonts(lcg, true);
#else
                    CGContextSetAllowsFontSmoothing(lcg, false);
                    CGContextSetShouldSmoothFonts(lcg, false);
#endif
                    CGContextSetShouldAntialias(lcg, true);
                    CGContextTranslateCTM(lcg, static_cast<CGFloat>(1.0 / sc), static_cast<CGFloat>(1.0 / sc));
                    CGContextClipToRect(lcg, lbl.bounds);
                    [layer renderInContext:lcg];
                }];
                if (local_img == nil || local_img.CGImage == nullptr)
                {
                    return;
                }
                shifted_cg = natui_uikit_detail::create_bilinear_upscaled_cgimage(
                    local_img.CGImage, out_w, out_h, fx - 1.0, fy - 1.0, static_cast<double>(pad_w),
                    static_cast<double>(pad_h), false);
            }
            if (shifted_cg == nullptr)
            {
                return;
            }
            const CGRect snapped_host = CGRectMake(static_cast<CGFloat>(ix0 / sc),
                                                   static_cast<CGFloat>(iy0 / sc),
                                                   static_cast<CGFloat>(static_cast<double>(out_w) / sc),
                                                   static_cast<CGFloat>(static_cast<double>(out_h) / sc));
            const CGRect snapped_super = [host convertRect:snapped_host toView:lbl.superview];
            CALayer* const txt_layer = [CALayer layer];
            txt_layer.frame = snapped_super;
            txt_layer.contents = (__bridge id)shifted_cg;
            txt_layer.contentsScale = render_scale;
            txt_layer.magnificationFilter = kCAFilterNearest;
            txt_layer.minificationFilter = kCAFilterNearest;
            CGImageRelease(shifted_cg);
            [super_layer insertSublayer:txt_layer atIndex:static_cast<unsigned int>(idx)];
            saved.push_back(saved_fractional_label_state{lbl, txt_layer, layer.opacity});
            layer.opacity = 0.0F;
        }

#if !TARGET_OS_MACCATALYST
        void prepare_dark_placeholder_labels(UIView* view, UIView* host, CGFloat render_scale,
                                             std::vector<saved_fractional_label_state>& saved)
        {
            if (view == nil || view.hidden || view.alpha <= 0.0 || [view isKindOfClass:[WKWebView class]] ||
                [view isKindOfClass:[UIProgressView class]] || [view isKindOfClass:[UIActivityIndicatorView class]])
            {
                return;
            }
            for (UIView* sub in view.subviews)
            {
                prepare_dark_placeholder_labels(sub, host, render_scale, saved);
            }
            if (![view isKindOfClass:[UILabel class]] || view == host || view.superview == nil || view.alpha < 0.999 ||
                view.bounds.size.width <= 0.0 || view.bounds.size.height <= 0.0 || view.subviews.count > 0U)
            {
                return;
            }
            UILabel* const lbl = static_cast<UILabel*>(view);
            if (lbl.text.length == 0U && lbl.attributedText.length == 0U)
            {
                return;
            }
            bool is_placeholder = false;
            if ([lbl.superview isKindOfClass:[NatuiEditor class]])
            {
                NatuiEditor* const tv = static_cast<NatuiEditor*>(lbl.superview);
                if (lbl == tv.placeholderLabel)
                {
                    is_placeholder = true;
                }
            }
            if (!is_placeholder)
            {
                for (UIView* anc = lbl.superview; anc != nil && anc != host; anc = anc.superview)
                {
                    if ([anc isKindOfClass:[UITextField class]])
                    {
                        UITextField* const tf = static_cast<UITextField*>(anc);
                        if ((tf.text == nil || tf.text.length == 0U) &&
                            (tf.placeholder.length > 0U || tf.attributedPlaceholder.length > 0U))
                        {
                            is_placeholder = true;
                        }
                        break;
                    }
                }
            }
            if (!is_placeholder)
            {
                return;
            }
            CALayer* const layer = lbl.layer;
            if (layer == nil || layer.opacity <= 0.0F || layer.cornerRadius > 0.01 || layer.borderWidth > 0.01 ||
                layer.mask != nil || layer.shadowOpacity > 0.001 || lbl.shadowColor != nil)
            {
                return;
            }
            const CGRect host_rect = [lbl convertRect:lbl.bounds toView:host];
            if (!CGRectIntersectsRect(host_rect, host.bounds) ||
                std::abs(static_cast<double>(host_rect.size.width - lbl.bounds.size.width)) >= 1e-3 ||
                std::abs(static_cast<double>(host_rect.size.height - lbl.bounds.size.height)) >= 1e-3)
            {
                return;
            }
            UIColor* fg_col = lbl.textColor;
            if (lbl.attributedText != nil && lbl.attributedText.length > 0U)
            {
                __block bool unsupported = false;
                __block UIColor* attr_fg = nil;
                const NSRange full_range = NSMakeRange(0U, lbl.attributedText.length);
                [lbl.attributedText
                    enumerateAttributesInRange:full_range
                                       options:0
                                    usingBlock:^(NSDictionary<NSAttributedStringKey, id>* attrs, NSRange range,
                                                 BOOL* stop) {
                                        if (range.length < full_range.length ||
                                            attrs[NSBackgroundColorAttributeName] != nil)
                                        {
                                            unsupported = true;
                                            *stop = YES;
                                            return;
                                        }
                                        id fg = attrs[NSForegroundColorAttributeName];
                                        if ([fg isKindOfClass:[UIColor class]])
                                        {
                                            attr_fg = static_cast<UIColor*>(fg);
                                        }
                                    }];
                if (unsupported)
                {
                    return;
                }
                if (attr_fg != nil)
                {
                    fg_col = attr_fg;
                }
            }
            if (fg_col == nil)
            {
                return;
            }
            double fg_r = 0.0;
            double fg_g = 0.0;
            double fg_b = 0.0;
            double fg_a = 0.0;
            if (!extract_srgb_rgba(fg_col, lbl.traitCollection, fg_r, fg_g, fg_b, fg_a) || fg_a <= 0.05 ||
                fg_a >= 0.95)
            {
                return;
            }
            const double sc = std::max(1.0, static_cast<double>(render_scale));
            const int px_w =
                std::max(1, static_cast<int>(std::ceil(static_cast<double>(lbl.bounds.size.width) * sc - 1e-4)));
            const int px_h =
                std::max(1, static_cast<int>(std::ceil(static_cast<double>(lbl.bounds.size.height) * sc - 1e-4)));
            if (px_w > 4096 || px_h > 4096)
            {
                return;
            }
            CALayer* const super_layer = lbl.superview.layer;
            const NSUInteger idx =
                (super_layer != nil) ? [super_layer.sublayers indexOfObjectIdenticalTo:layer] : NSNotFound;
            if (idx == NSNotFound)
            {
                return;
            }
            CGColorSpaceRef const srgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
            if (srgb == nullptr)
            {
                return;
            }
            const std::size_t w = static_cast<std::size_t>(px_w);
            const std::size_t h = static_cast<std::size_t>(px_h);
            const std::size_t n_px = w * h;
            std::vector<std::uint8_t> buf8(n_px * 4U, 0U);
            constexpr CGBitmapInfo k_info8 =
                static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedLast) | kCGBitmapByteOrder32Big;
            CGContextRef const cg8 = CGBitmapContextCreate(buf8.data(), w, h, 8U, w * 4U, srgb, k_info8);
            if (cg8 == nullptr)
            {
                CGColorSpaceRelease(srgb);
                return;
            }
            CGContextTranslateCTM(cg8, 0.0, static_cast<CGFloat>(h));
            CGContextScaleCTM(cg8, render_scale, -render_scale);
            CGContextSetAllowsFontSmoothing(cg8, false);
            CGContextSetShouldSmoothFonts(cg8, false);
            CGContextSetShouldAntialias(cg8, true);
            [layer renderInContext:cg8];

            const std::uint32_t fg_r8 =
                static_cast<std::uint32_t>(std::clamp<long>(std::lround(fg_r * 255.0), 0L, 255L));
            const std::uint32_t fg_g8 =
                static_cast<std::uint32_t>(std::clamp<long>(std::lround(fg_g * 255.0), 0L, 255L));
            const std::uint32_t fg_b8 =
                static_cast<std::uint32_t>(std::clamp<long>(std::lround(fg_b * 255.0), 0L, 255L));
            for (std::size_t i = 0U; i < n_px; ++i)
            {
                const std::size_t o = i * 4U;
                const std::uint32_t a8 = buf8[o + 3U];
                if (a8 == 0U)
                {
                    continue;
                }
                buf8[o + 0U] = static_cast<std::uint8_t>(((a8 * fg_r8) + 127U) / 255U);
                buf8[o + 1U] = static_cast<std::uint8_t>(((a8 * fg_g8) + 127U) / 255U);
                buf8[o + 2U] = static_cast<std::uint8_t>(((a8 * fg_b8) + 127U) / 255U);
            }
            CGImageRef const cg_img = CGBitmapContextCreateImage(cg8);
            CGContextRelease(cg8);
            CGColorSpaceRelease(srgb);
            if (cg_img == nullptr)
            {
                return;
            }
            CALayer* const txt_layer = [CALayer layer];
            txt_layer.frame = CGRectMake(lbl.frame.origin.x, lbl.frame.origin.y,
                                         static_cast<CGFloat>(static_cast<double>(px_w) / sc),
                                         static_cast<CGFloat>(static_cast<double>(px_h) / sc));
            txt_layer.contents = (__bridge id)cg_img;
            txt_layer.contentsScale = render_scale;
            txt_layer.magnificationFilter = kCAFilterNearest;
            txt_layer.minificationFilter = kCAFilterNearest;
            CGImageRelease(cg_img);
            [super_layer insertSublayer:txt_layer atIndex:static_cast<unsigned int>(idx)];
            saved.push_back(saved_fractional_label_state{lbl, txt_layer, layer.opacity});
            layer.opacity = 0.0F;
        }
#endif

        struct saved_indicator_dot_state
        {
            CALayer* orig_layer{nil};
            CALayer* temp_layer{nil};
            float prev_opacity{1.0F};
        };

        void collect_indicator_dots(UIView* sub, UIView* ind, UIView* host, CGFloat render_scale, double anc_alpha,
                                    std::vector<saved_indicator_dot_state>& saved)
        {
            for (UIView* v in sub.subviews)
            {
                if (v == nil || v.hidden || v.alpha <= 0.0)
                {
                    continue;
                }
                if ([v isKindOfClass:[UIImageView class]])
                {
                    UIImageView* const iv = static_cast<UIImageView*>(v);
                    if (iv.bounds.size.width <= 0.0 || iv.bounds.size.height <= 0.0 || iv.layer == nil)
                    {
                        continue;
                    }
                    const CGRect host_rect = [iv convertRect:iv.bounds toView:host];
                    if (!CGRectIntersectsRect(host_rect, host.bounds))
                    {
                        continue;
                    }
                    const double sc = static_cast<double>(render_scale);
                    const double local_w_f = static_cast<double>(iv.bounds.size.width) * sc;
                    const double local_h_f = static_cast<double>(iv.bounds.size.height) * sc;
                    const double host_w_f = static_cast<double>(host_rect.size.width) * sc;
                    const double host_h_f = static_cast<double>(host_rect.size.height) * sc;
                    if (local_w_f <= 0.0 || local_h_f <= 0.0 || host_w_f <= 0.0 || host_h_f <= 0.0)
                    {
                        continue;
                    }
                    const double sx = host_w_f / local_w_f;
                    const double sy = host_h_f / local_h_f;
                    const double hx = static_cast<double>(host_rect.origin.x) * sc;
                    const double hy = static_cast<double>(host_rect.origin.y) * sc;
                    const double ix0 = std::floor(hx + 1e-6);
                    const double iy0 = std::floor(hy + 1e-6);
                    const double fx = std::max(0.0, hx - ix0);
                    const double fy = std::max(0.0, hy - iy0);
                    const bool needs_scale = (std::abs(sx - 1.0) > 1e-3 || std::abs(sy - 1.0) > 1e-3);
                    const bool needs_subpixel = (fx >= 1e-3 || fy >= 1e-3);
                    if (!needs_scale && !needs_subpixel)
                    {
                        continue;
                    }
                    const int local_w = std::max(1, static_cast<int>(std::ceil(local_w_f - 1e-4)));
                    const int local_h = std::max(1, static_cast<int>(std::ceil(local_h_f - 1e-4)));
                    if (local_w > 1024 || local_h > 1024)
                    {
                        continue;
                    }
                    UIGraphicsImageRendererFormat* const lfmt = [UIGraphicsImageRendererFormat defaultFormat];
                    lfmt.scale = render_scale;
                    lfmt.opaque = NO;
                    lfmt.preferredRange = UIGraphicsImageRendererFormatRangeStandard;
                    UIGraphicsImageRenderer* const lren = [[UIGraphicsImageRenderer alloc]
                        initWithSize:CGSizeMake(static_cast<CGFloat>(static_cast<double>(local_w) / sc),
                                                static_cast<CGFloat>(static_cast<double>(local_h) / sc))
                              format:lfmt];
                    UIImage* const local_img = [lren imageWithActions:^(UIGraphicsImageRendererContext* lctx) {
                        CGContextRef const lcg = lctx.CGContext;
                        CGContextSetShouldAntialias(lcg, true);
                        [iv.layer renderInContext:lcg];
                    }];
                    if (local_img == nil || local_img.CGImage == nullptr)
                    {
                        continue;
                    }
                    CGImageRef const full_cg = local_img.CGImage;
                    const int src_w = static_cast<int>(CGImageGetWidth(full_cg));
                    const int src_h = static_cast<int>(CGImageGetHeight(full_cg));
                    if (src_w <= 0 || src_h <= 0 || src_w > 1024 || src_h > 1024)
                    {
                        continue;
                    }
                    int min_x = src_w;
                    int min_y = src_h;
                    int max_x = -1;
                    int max_y = -1;
                    CGColorSpaceRef const cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
                    if (cs != nullptr)
                    {
                        const std::size_t stride = static_cast<std::size_t>(src_w) * 4U;
                        std::vector<std::uint8_t> rgba(stride * static_cast<std::size_t>(src_h), 0U);
                        constexpr CGBitmapInfo k_bmp_info =
                            static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedLast) | kCGBitmapByteOrder32Big;
                        CGContextRef const scan_ctx =
                            CGBitmapContextCreate(rgba.data(), static_cast<std::size_t>(src_w),
                                                  static_cast<std::size_t>(src_h), 8U, stride, cs, k_bmp_info);
                        if (scan_ctx != nullptr)
                        {
                            CGContextSetBlendMode(scan_ctx, kCGBlendModeCopy);
                            CGContextSetInterpolationQuality(scan_ctx, kCGInterpolationNone);
                            CGContextDrawImage(scan_ctx,
                                               CGRectMake(0.0, 0.0, static_cast<CGFloat>(src_w),
                                                          static_cast<CGFloat>(src_h)),
                                               full_cg);
                            CGContextRelease(scan_ctx);
                            for (int py = 0; py < src_h; ++py)
                            {
                                const std::uint8_t* const row = rgba.data() + static_cast<std::size_t>(py) * stride;
                                for (int px = 0; px < src_w; ++px)
                                {
                                    if (row[static_cast<std::size_t>(px) * 4U + 3U] > 0U)
                                    {
                                        min_x = std::min(min_x, px);
                                        max_x = std::max(max_x, px);
                                        min_y = std::min(min_y, py);
                                        max_y = std::max(max_y, py);
                                    }
                                }
                            }
                        }
                        CGColorSpaceRelease(cs);
                    }
                    if (min_x > max_x || min_y > max_y)
                    {
                        continue;
                    }
                    const int crop_w = max_x - min_x + 1;
                    const int crop_h = max_y - min_y + 1;
                    CGImageRef const cropped_cg = CGImageCreateWithImageInRect(
                        full_cg, CGRectMake(static_cast<CGFloat>(min_x), static_cast<CGFloat>(min_y),
                                            static_cast<CGFloat>(crop_w), static_cast<CGFloat>(crop_h)));
                    if (cropped_cg == nullptr)
                    {
                        continue;
                    }
                    const double px_sx = host_w_f / static_cast<double>(src_w);
                    const double px_sy = host_h_f / static_cast<double>(src_h);
                    const double qx0 = hx + (static_cast<double>(min_x) * px_sx);
                    const double qy0 = hy + (static_cast<double>(min_y) * px_sy);
                    const double qw = static_cast<double>(crop_w) * px_sx;
                    const double qh = static_cast<double>(crop_h) * px_sy;
                    const int out_x0 = static_cast<int>(std::floor(qx0 + 1e-6));
                    const int out_y0 = static_cast<int>(std::floor(qy0 + 1e-6));
                    const int out_x1 = static_cast<int>(std::ceil(qx0 + qw - 1e-6));
                    const int out_y1 = static_cast<int>(std::ceil(qy0 + qh - 1e-6));
                    const int out_w = std::max(1, out_x1 - out_x0);
                    const int out_h = std::max(1, out_y1 - out_y0);
                    const double dx0 = qx0 - static_cast<double>(out_x0);
                    const double dy0 = qy0 - static_cast<double>(out_y0);
                    CGImageRef const shifted_cg = natui_uikit_detail::create_bilinear_upscaled_cgimage(
                        cropped_cg, out_w, out_h, dx0, dy0, qw, qh, false, true);
                    CGImageRelease(cropped_cg);
                    if (shifted_cg != nullptr)
                    {
                        const CGRect host_out =
                            CGRectMake(static_cast<CGFloat>(static_cast<double>(out_x0) / sc),
                                       static_cast<CGFloat>(static_cast<double>(out_y0) / sc),
                                       static_cast<CGFloat>(static_cast<double>(out_w) / sc),
                                       static_cast<CGFloat>(static_cast<double>(out_h) / sc));
                        CALayer* const tmp = [CALayer layer];
                        tmp.frame = [host convertRect:host_out toView:ind];
                        tmp.contents = (__bridge id)shifted_cg;
                        tmp.contentsScale = render_scale;
                        tmp.magnificationFilter = kCAFilterNearest;
                        tmp.minificationFilter = kCAFilterNearest;
                        tmp.opacity = static_cast<float>(anc_alpha);
                        [ind.layer addSublayer:tmp];
                        saved.push_back(saved_indicator_dot_state{iv.layer, tmp, iv.layer.opacity});
                        iv.layer.opacity = 0.0F;
                        CGImageRelease(shifted_cg);
                    }
                }
                else if (v.subviews.count > 0U)
                {
                    collect_indicator_dots(v, ind, host, render_scale, anc_alpha * static_cast<double>(v.alpha), saved);
                }
            }
        }

        void prepare_indicator_dots(UIView* view, UIView* host, CGFloat render_scale,
                                    std::vector<saved_indicator_dot_state>& saved)
        {
            if (view == nil || view.hidden || view.alpha <= 0.0)
            {
                return;
            }
            if ([view isKindOfClass:[NatuiIndicatorView class]])
            {
                if (CGAffineTransformIsIdentity(view.transform))
                {
                    const CGRect ind_host = [view convertRect:view.bounds toView:host];
                    if (std::abs(ind_host.size.width - view.bounds.size.width) < 1e-3 &&
                        std::abs(ind_host.size.height - view.bounds.size.height) < 1e-3)
                    {
                        collect_indicator_dots(view, view, host, render_scale, 1.0, saved);
                    }
                }
                return;
            }
            for (UIView* sub in view.subviews)
            {
                prepare_indicator_dots(sub, host, render_scale, saved);
            }
        }

        void collect_visible_switches(UIView* view, std::vector<UISwitch*>& out)
        {
            if (view == nil || view.hidden || view.alpha <= 0.01)
            {
                return;
            }
            if ([view isKindOfClass:[UISwitch class]])
            {
                if (view.bounds.size.width > 0.0 && view.bounds.size.height > 0.0)
                {
                    out.push_back(static_cast<UISwitch*>(view));
                }
                return;
            }
            for (UIView* sub in view.subviews)
            {
                collect_visible_switches(sub, out);
            }
        }

#if TARGET_OS_MACCATALYST
        void collect_visible_date_pickers(UIView* view, std::vector<UIDatePicker*>& out)
        {
            if (view == nil || view.hidden || view.alpha < 0.01)
            {
                return;
            }
            if ([view isKindOfClass:[UIDatePicker class]])
            {
                out.push_back(static_cast<UIDatePicker*>(view));
                return;
            }
            for (UIView* sub in view.subviews)
            {
                collect_visible_date_pickers(sub, out);
            }
        }
#endif

        void collect_visible_steppers(UIView* view, std::vector<UIStepper*>& out)
        {
            if (view == nil || view.hidden || view.alpha <= 0.01)
            {
                return;
            }
#if TARGET_OS_MACCATALYST
            if ([view isKindOfClass:[NatuiStepperView class]])
            {
                UIStepper* const st = static_cast<NatuiStepperView*>(view).stepper;
                if (st != nil && !st.hidden && st.bounds.size.width > 0.0 && st.bounds.size.height > 0.0)
                {
                    out.push_back(st);
                }
                return;
            }
#endif
            if ([view isKindOfClass:[UIStepper class]])
            {
                if (view.bounds.size.width > 0.0 && view.bounds.size.height > 0.0)
                {
                    out.push_back(static_cast<UIStepper*>(view));
                }
                return;
            }
            for (UIView* sub in view.subviews)
            {
                collect_visible_steppers(sub, out);
            }
        }

        void collect_visible_sliders(UIView* view, std::vector<UISlider*>& out)
        {
            if (view == nil || view.hidden || view.alpha <= 0.01)
            {
                return;
            }
            if ([view isKindOfClass:[UISlider class]])
            {
                if (view.bounds.size.width > 0.0 && view.bounds.size.height > 0.0)
                {
                    out.push_back(static_cast<UISlider*>(view));
                }
                return;
            }
            for (UIView* sub in view.subviews)
            {
                collect_visible_sliders(sub, out);
            }
        }

        struct saved_slider_track_state
        {
            CALayer* orig_layer{nil};
            CALayer* temp_layer{nil};
            float prev_opacity{1.0F};
        };

        [[nodiscard]] UIView* find_slider_track_container(UIView* view, int depth)
        {
            if (view == nil || depth > 3)
            {
                return nil;
            }
            if (view.clipsToBounds && view.layer != nil && view.layer.cornerRadius >= 2.0 &&
                view.bounds.size.height > 2.0 && view.bounds.size.height <= 12.0 && view.subviews.count >= 2U &&
                view.superview != nil && view.superview.layer != nil)
            {
                return view;
            }
            for (UIView* sub in view.subviews)
            {
                UIView* const found = find_slider_track_container(sub, depth + 1);
                if (found != nil)
                {
                    return found;
                }
            }
            return nil;
        }

        void extract_resolved_rgba(UIView* view, double& out_r, double& out_g, double& out_b, double& out_a)
        {
            out_r = 0.0;
            out_g = 0.0;
            out_b = 0.0;
            out_a = 0.0;
            if (view == nil || view.backgroundColor == nil)
            {
                return;
            }
            UIColor* const resolved = [view.backgroundColor resolvedColorWithTraitCollection:view.traitCollection];
            if (resolved == nil)
            {
                return;
            }
            CGFloat cr = 0.0;
            CGFloat cgr = 0.0;
            CGFloat cb = 0.0;
            CGFloat ca = 0.0;
            if (![resolved getRed:&cr green:&cgr blue:&cb alpha:&ca])
            {
                CGFloat cw = 0.0;
                if ([resolved getWhite:&cw alpha:&ca])
                {
                    cr = cw;
                    cgr = cw;
                    cb = cw;
                }
            }
            out_r = std::clamp(static_cast<double>(cr), 0.0, 1.0);
            out_g = std::clamp(static_cast<double>(cgr), 0.0, 1.0);
            out_b = std::clamp(static_cast<double>(cb), 0.0, 1.0);
            out_a = std::clamp(static_cast<double>(ca), 0.0, 1.0);
        }

        void prepare_slider_tracks(UIView* host, CGFloat render_scale, std::vector<saved_slider_track_state>& saved)
        {
            if (host == nil)
            {
                return;
            }
            if (@available(iOS 26.0, macCatalyst 26.0, *))
            {
                std::vector<UISlider*> sliders;
                collect_visible_sliders(host, sliders);
                const double sc = std::max(1.0, static_cast<double>(render_scale));
                for (UISlider* const& sl : sliders)
                {
                    if (sl.currentMinimumTrackImage != nil || sl.currentMaximumTrackImage != nil)
                    {
                        continue;
                    }
                    UIView* const track_container = find_slider_track_container(sl, 0);
                    if (track_container == nil || track_container.hidden || track_container.alpha <= 0.0)
                    {
                        continue;
                    }
                    UIView* max_view = nil;
                    UIView* min_view = nil;
                    for (UIView* sub in track_container.subviews)
                    {
                        if (sub == nil || sub.hidden || sub.layer == nil || sub.layer.contents != nil ||
                            sub.backgroundColor == nil)
                        {
                            continue;
                        }
                        if (max_view == nil && sub.layer.cornerRadius < 1.0)
                        {
                            max_view = sub;
                        }
                        else if (min_view == nil && sub.layer.cornerRadius >= 2.0)
                        {
                            min_view = sub;
                        }
                    }
                    if (max_view == nil || min_view == nil)
                    {
                        continue;
                    }

                    double max_r = 0.0;
                    double max_g = 0.0;
                    double max_b = 0.0;
                    double max_a = 0.0;
                    double min_r = 0.0;
                    double min_g = 0.0;
                    double min_b = 0.0;
                    double min_a = 0.0;
                    extract_resolved_rgba(max_view, max_r, max_g, max_b, max_a);
                    extract_resolved_rgba(min_view, min_r, min_g, min_b, min_a);
                    max_a *= static_cast<double>(max_view.alpha);
                    min_a *= static_cast<double>(min_view.alpha);

                    const CGRect tb = track_container.bounds;
                    const double track_w_px = static_cast<double>(tb.size.width) * sc;
                    const double track_h_px = static_cast<double>(tb.size.height) * sc;
                    if (track_w_px <= 0.0 || track_h_px <= 0.0)
                    {
                        continue;
                    }

                    const CGRect host_rect = [track_container convertRect:tb toView:host];
                    const CGPoint host_p0 = [track_container convertPoint:tb.origin toView:host];
                    const CGPoint host_px =
                        [track_container convertPoint:CGPointMake(tb.origin.x + tb.size.width, tb.origin.y)
                                               toView:host];
                    const CGPoint host_py =
                        [track_container convertPoint:CGPointMake(tb.origin.x, tb.origin.y + tb.size.height)
                                               toView:host];
                    const bool axis_aligned_unit =
                        std::abs(static_cast<double>(host_rect.size.width - tb.size.width)) < 1e-3 &&
                        std::abs(static_cast<double>(host_rect.size.height - tb.size.height)) < 1e-3 &&
                        std::abs(static_cast<double>((host_px.x - host_p0.x) - tb.size.width)) < 1e-3 &&
                        std::abs(static_cast<double>(host_px.y - host_p0.y)) < 1e-3 &&
                        std::abs(static_cast<double>(host_py.x - host_p0.x)) < 1e-3 &&
                        std::abs(static_cast<double>((host_py.y - host_p0.y) - tb.size.height)) < 1e-3;

                    int buf_w = 0;
                    int buf_h = 0;
                    double x_off = 1.0;
                    double y_off = 1.0;
                    CGRect temp_frame = CGRectZero;
                    if (axis_aligned_unit)
                    {
                        const double hx = static_cast<double>(host_rect.origin.x) * sc;
                        const double hy = static_cast<double>(host_rect.origin.y) * sc;
                        const int ix0 = static_cast<int>(std::floor(hx)) - 1;
                        const int iy0 = static_cast<int>(std::floor(hy)) - 1;
                        const int ix1 = static_cast<int>(std::ceil(hx + track_w_px)) + 1;
                        const int iy1 = static_cast<int>(std::ceil(hy + track_h_px)) + 1;
                        buf_w = ix1 - ix0;
                        buf_h = iy1 - iy0;
                        x_off = hx - static_cast<double>(ix0);
                        y_off = hy - static_cast<double>(iy0);
                        const CGRect snapped_host = CGRectMake(static_cast<CGFloat>(static_cast<double>(ix0) / sc),
                                                               static_cast<CGFloat>(static_cast<double>(iy0) / sc),
                                                               static_cast<CGFloat>(static_cast<double>(buf_w) / sc),
                                                               static_cast<CGFloat>(static_cast<double>(buf_h) / sc));
                        temp_frame = [host convertRect:snapped_host toView:track_container.superview];
                    }
                    else
                    {
                        buf_w = static_cast<int>(std::ceil(track_w_px)) + 2;
                        buf_h = static_cast<int>(std::ceil(track_h_px)) + 2;
                        temp_frame = CGRectInset(track_container.frame, static_cast<CGFloat>(-1.0 / sc),
                                                 static_cast<CGFloat>(-1.0 / sc));
                    }
                    if (buf_w <= 0 || buf_h <= 0 || buf_w > 4096 || buf_h > 128)
                    {
                        continue;
                    }

                    const CGRect max_f = max_view.frame;
                    const double max_x0 = (static_cast<double>(max_f.origin.x - tb.origin.x)) * sc;
                    const double max_y0 = (static_cast<double>(max_f.origin.y - tb.origin.y)) * sc;
                    const double max_x1 = max_x0 + (static_cast<double>(max_f.size.width) * sc);
                    const double max_y1 = max_y0 + (static_cast<double>(max_f.size.height) * sc);

                    const CGRect min_f = min_view.frame;
                    const double min_x0 = (static_cast<double>(min_f.origin.x - tb.origin.x)) * sc;
                    const double min_y0 = (static_cast<double>(min_f.origin.y - tb.origin.y)) * sc;
                    const double min_w_px = static_cast<double>(min_f.size.width) * sc;
                    const double min_h_px = static_cast<double>(min_f.size.height) * sc;

                    const std::vector<slider_capsule_segment> outer_segs =
                        build_continuous_capsule_segments(track_w_px, track_h_px);
                    const std::vector<slider_capsule_segment> min_segs =
                        build_continuous_capsule_segments(min_w_px, min_h_px);

                    const std::size_t stride = static_cast<std::size_t>(buf_w) * 4U;
                    std::vector<std::uint8_t> rgba(stride * static_cast<std::size_t>(buf_h), 0U);
                    for (int by = 0; by < buf_h; ++by)
                    {
                        const double ry = (static_cast<double>(by) + 0.5) - y_off;
                        std::uint8_t* const dst_row = rgba.data() + (static_cast<std::size_t>(by) * stride);
                        for (int bx = 0; bx < buf_w; ++bx)
                        {
                            const double rx = (static_cast<double>(bx) + 0.5) - x_off;
                            const double cov_outer = eval_capsule_fwidth_cov(rx, ry, track_w_px, track_h_px, outer_segs);
                            if (cov_outer <= 0.0)
                            {
                                continue;
                            }
                            double pr = 0.0;
                            double pg = 0.0;
                            double pb = 0.0;
                            double pa = 0.0;
                            if (rx >= max_x0 && rx <= max_x1 && ry >= max_y0 && ry <= max_y1 && max_a > 0.0)
                            {
                                pr = max_r * max_a;
                                pg = max_g * max_a;
                                pb = max_b * max_a;
                                pa = max_a;
                            }
                            if (min_a > 0.0 && min_w_px > 0.0 && min_h_px > 0.0)
                            {
                                const double cov_min =
                                    eval_capsule_fwidth_cov(rx - min_x0, ry - min_y0, min_w_px, min_h_px, min_segs);
                                if (cov_min > 0.0)
                                {
                                    const double ma = cov_min * min_a;
                                    const double inv_ma = 1.0 - ma;
                                    pr = (min_r * ma) + (pr * inv_ma);
                                    pg = (min_g * ma) + (pg * inv_ma);
                                    pb = (min_b * ma) + (pb * inv_ma);
                                    pa = ma + (pa * inv_ma);
                                }
                            }
                            pr *= cov_outer;
                            pg *= cov_outer;
                            pb *= cov_outer;
                            pa *= cov_outer;
                            if (pa > 0.0)
                            {
                                const std::size_t o = static_cast<std::size_t>(bx) * 4U;
                                dst_row[o + 0U] =
                                    static_cast<std::uint8_t>(std::clamp(std::lround(pr * 255.0), 0L, 255L));
                                dst_row[o + 1U] =
                                    static_cast<std::uint8_t>(std::clamp(std::lround(pg * 255.0), 0L, 255L));
                                dst_row[o + 2U] =
                                    static_cast<std::uint8_t>(std::clamp(std::lround(pb * 255.0), 0L, 255L));
                                dst_row[o + 3U] =
                                    static_cast<std::uint8_t>(std::clamp(std::lround(pa * 255.0), 0L, 255L));
                            }
                        }
                    }

                    CGColorSpaceRef const cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
                    if (cs == nullptr)
                    {
                        continue;
                    }
                    constexpr CGBitmapInfo k_bmp_info =
                        static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedLast) | kCGBitmapByteOrder32Big;
                    CGContextRef const ctx =
                        CGBitmapContextCreate(rgba.data(), static_cast<std::size_t>(buf_w),
                                              static_cast<std::size_t>(buf_h), 8U, stride, cs, k_bmp_info);
                    CGImageRef const cg_img = (ctx != nullptr) ? CGBitmapContextCreateImage(ctx) : nullptr;
                    if (ctx != nullptr)
                    {
                        CGContextRelease(ctx);
                    }
                    CGColorSpaceRelease(cs);
                    if (cg_img == nullptr)
                    {
                        continue;
                    }

                    CALayer* const tmp = [CALayer layer];
                    tmp.frame = temp_frame;
                    tmp.contents = (__bridge id)cg_img;
                    tmp.contentsScale = render_scale;
                    if (axis_aligned_unit)
                    {
                        tmp.magnificationFilter = kCAFilterNearest;
                        tmp.minificationFilter = kCAFilterNearest;
                    }
                    CGImageRelease(cg_img);
                    [track_container.superview.layer insertSublayer:tmp above:track_container.layer];
                    saved.push_back(saved_slider_track_state{track_container.layer, tmp, track_container.layer.opacity});
                    track_container.layer.opacity = 0.0F;
                }
            }
        }

        struct saved_slider_shadow_state
        {
            CALayer* temp_layer{nil};
            std::vector<std::pair<UIView*, BOOL>> saved_clips;
        };

        [[nodiscard]] UIView* find_slider_thumb_view(UIView* view, UISlider* sl, CGRect th_in_sl, int depth)
        {
            if (view == nil || depth > 4)
            {
                return nil;
            }
            UIImage* const cur_thumb = sl.currentThumbImage;
            for (UIView* sub in view.subviews)
            {
                if (sub == nil || sub.hidden || sub.alpha <= 0.01)
                {
                    continue;
                }
                if ([sub isKindOfClass:[UIImageView class]])
                {
                    UIImageView* const iv = static_cast<UIImageView*>(sub);
                    if (cur_thumb != nil && iv.image == cur_thumb)
                    {
                        return iv;
                    }
                    const CGRect r = [sub convertRect:sub.bounds toView:sl];
                    if (std::abs(static_cast<double>(r.origin.x - th_in_sl.origin.x)) < 2.0 &&
                        std::abs(static_cast<double>(r.size.width - th_in_sl.size.width)) < 2.0 &&
                        std::abs(static_cast<double>(r.size.height - th_in_sl.size.height)) < 2.0)
                    {
                        return iv;
                    }
                }
                UIView* const found = find_slider_thumb_view(sub, sl, th_in_sl, depth + 1);
                if (found != nil)
                {
                    return found;
                }
            }
            return nil;
        }

        void prepare_slider_thumb_shadows(UIView* host, CGFloat render_scale,
                                          std::vector<saved_slider_shadow_state>& saved)
        {
            if (host == nil)
            {
                return;
            }
            if (@available(iOS 26.0, macCatalyst 26.0, *))
            {
                std::vector<UISlider*> sliders;
                collect_visible_sliders(host, sliders);
                if (sliders.empty())
                {
                    return;
                }
#if TARGET_OS_MACCATALYST
                constexpr double k_sigma_pt = 5.08;
                constexpr double k_dy_pt = 1.03;
                constexpr double k_shadow_alpha = 0.142;
#else
                constexpr double k_sigma_pt = 5.2;
                constexpr double k_dy_pt = 1.0;
                constexpr double k_shadow_alpha = 0.1375;
#endif
                using shadow_key_t = std::tuple<int, int, long, long>;
                std::vector<std::pair<shadow_key_t, CGImageRef>> img_cache;
                const double sc = std::max(1.0, static_cast<double>(render_scale));
                const double pad_pt = std::ceil(3.6 * k_sigma_pt) + 2.0;

                for (UISlider* const& sl : sliders)
                {
                    const CGRect tr = [sl trackRectForBounds:sl.bounds];
                    const CGRect th = [sl thumbRectForBounds:sl.bounds trackRect:tr value:sl.value];
                    const CGRect pill_sl =
                        CGRectMake(CGRectGetMinX(th), CGRectGetMidY(th) - 12.0, th.size.width, 24.0);
                    if (pill_sl.size.width <= 0.0 || pill_sl.size.height <= 0.0)
                    {
                        continue;
                    }

                    UIView* const thumb_view = find_slider_thumb_view(sl, sl, th, 0);
                    UIView* parent_view = nil;
                    CALayer* insert_below = nil;
                    CALayer* insert_above = nil;
                    if (thumb_view != nil && thumb_view.superview != nil && thumb_view.superview.layer != nil)
                    {
                        parent_view = thumb_view.superview;
                        insert_below = thumb_view.layer;
                    }
                    else
                    {
                        UIView* const track_container = find_slider_track_container(sl, 0);
                        if (track_container != nil && track_container.superview != nil &&
                            track_container.superview.layer != nil)
                        {
                            parent_view = track_container.superview;
                            insert_above = track_container.layer;
                            NSArray<CALayer*>* const siblings = parent_view.layer.sublayers;
                            if (siblings != nil)
                            {
                                const CGRect tc_frame = track_container.layer.frame;
                                for (CALayer* sib in siblings)
                                {
                                    if (sib == track_container.layer)
                                    {
                                        insert_above = sib;
                                    }
                                    else if (sib.delegate == nil &&
                                             CGRectIntersectsRect(sib.frame, tc_frame))
                                    {
                                        insert_above = sib;
                                    }
                                }
                            }
                        }
                        else if (sl.layer != nil)
                        {
                            parent_view = sl;
                        }
                    }
                    if (parent_view == nil || parent_view.layer == nil)
                    {
                        continue;
                    }

                    const CGRect pill_parent = [sl convertRect:pill_sl toView:parent_view];
                    const CGRect shadow_frame =
                        CGRectInset(pill_parent, static_cast<CGFloat>(-pad_pt), static_cast<CGFloat>(-pad_pt));
                    const double pill_w_px = static_cast<double>(pill_parent.size.width) * sc;
                    const double pill_h_px = static_cast<double>(pill_parent.size.height) * sc;
                    const int buf_w = static_cast<int>(std::lround(static_cast<double>(shadow_frame.size.width) * sc));
                    const int buf_h = static_cast<int>(std::lround(static_cast<double>(shadow_frame.size.height) * sc));
                    if (buf_w <= 0 || buf_h <= 0 || buf_w > 1024 || buf_h > 1024)
                    {
                        continue;
                    }

                    const shadow_key_t key{buf_w, buf_h, std::lround(pill_w_px * 16.0), std::lround(pill_h_px * 16.0)};
                    CGImageRef cg_img = nullptr;
                    for (const auto& entry : img_cache)
                    {
                        if (entry.first == key)
                        {
                            cg_img = entry.second;
                            break;
                        }
                    }
                    if (cg_img == nullptr)
                    {
                        const std::vector<slider_capsule_segment> segs =
                            build_continuous_capsule_segments(pill_w_px, pill_h_px);
                        const std::size_t pixel_count =
                            static_cast<std::size_t>(buf_w) * static_cast<std::size_t>(buf_h);
                        std::vector<float> buf(pixel_count, 0.0F);
                        const double x0 = pad_pt * sc;
                        const double y0 = (pad_pt + k_dy_pt) * sc;
                        for (int by = 0; by < buf_h; ++by)
                        {
                            const double ry = (static_cast<double>(by) + 0.5) - y0;
                            const std::size_t row_off = static_cast<std::size_t>(by) * static_cast<std::size_t>(buf_w);
                            for (int bx = 0; bx < buf_w; ++bx)
                            {
                                const double rx = (static_cast<double>(bx) + 0.5) - x0;
                                buf[row_off + static_cast<std::size_t>(bx)] = static_cast<float>(
                                    eval_capsule_fwidth_cov(rx, ry, pill_w_px, pill_h_px, segs));
                            }
                        }

                        const double sigma_px = k_sigma_pt * sc;
                        const int kr = static_cast<int>(std::ceil(3.5 * sigma_px));
                        const std::size_t klen = static_cast<std::size_t>((2 * kr) + 1);
                        std::vector<float> kernel(klen, 0.0F);
                        double ksum = 0.0;
                        const double inv_2s2 = 0.5 / (sigma_px * sigma_px);
                        for (int i = -kr; i <= kr; ++i)
                        {
                            const double v = std::exp(-static_cast<double>(i * i) * inv_2s2);
                            kernel[static_cast<std::size_t>(i + kr)] = static_cast<float>(v);
                            ksum += v;
                        }
                        if (ksum > 0.0)
                        {
                            const float inv_sum = static_cast<float>(1.0 / ksum);
                            for (float& kv : kernel)
                            {
                                kv *= inv_sum;
                            }
                        }

                        std::vector<float> tmp(pixel_count, 0.0F);
                        for (int by = 0; by < buf_h; ++by)
                        {
                            const std::size_t row_off = static_cast<std::size_t>(by) * static_cast<std::size_t>(buf_w);
                            for (int bx = 0; bx < buf_w; ++bx)
                            {
                                const int x_lo = std::max(0, bx - kr);
                                const int x_hi = std::min(buf_w - 1, bx + kr);
                                float acc = 0.0F;
                                for (int xx = x_lo; xx <= x_hi; ++xx)
                                {
                                    acc += buf[row_off + static_cast<std::size_t>(xx)] *
                                           kernel[static_cast<std::size_t>((xx - bx) + kr)];
                                }
                                tmp[row_off + static_cast<std::size_t>(bx)] = acc;
                            }
                        }
                        for (int by = 0; by < buf_h; ++by)
                        {
                            const int y_lo = std::max(0, by - kr);
                            const int y_hi = std::min(buf_h - 1, by + kr);
                            const std::size_t dst_row = static_cast<std::size_t>(by) * static_cast<std::size_t>(buf_w);
                            for (int bx = 0; bx < buf_w; ++bx)
                            {
                                float acc = 0.0F;
                                for (int yy = y_lo; yy <= y_hi; ++yy)
                                {
                                    acc += tmp[(static_cast<std::size_t>(yy) * static_cast<std::size_t>(buf_w)) +
                                               static_cast<std::size_t>(bx)] *
                                           kernel[static_cast<std::size_t>((yy - by) + kr)];
                                }
                                buf[dst_row + static_cast<std::size_t>(bx)] = acc;
                            }
                        }

                        const std::vector<slider_capsule_segment> outer_segs =
                            build_continuous_capsule_segments(pill_w_px + 2.0, pill_h_px + 2.0);
                        const double px0 = pad_pt * sc;
                        const double py0 = pad_pt * sc;
                        const std::size_t stride = static_cast<std::size_t>(buf_w) * 4U;
                        std::vector<std::uint8_t> rgba(stride * static_cast<std::size_t>(buf_h), 0U);
                        for (int by = 0; by < buf_h; ++by)
                        {
                            const double ry = (static_cast<double>(by) + 0.5) - py0;
                            const std::size_t row_off = static_cast<std::size_t>(by) * static_cast<std::size_t>(buf_w);
                            for (int bx = 0; bx < buf_w; ++bx)
                            {
                                const double rx = (static_cast<double>(bx) + 0.5) - px0;
                                const double outer_cov = eval_capsule_fwidth_cov(rx + 1.0, ry + 1.0, pill_w_px + 2.0,
                                                                                 pill_h_px + 2.0, outer_segs);
                                const double inner_cov =
                                    eval_capsule_fwidth_cov(rx, ry, pill_w_px, pill_h_px, segs);
                                const double keep = (1.0 - (0.32 * outer_cov)) * (1.0 - inner_cov);
                                const std::size_t idx = row_off + static_cast<std::size_t>(bx);
                                const long a = std::clamp(
                                    std::lround(static_cast<double>(buf[idx]) * keep * k_shadow_alpha * 255.0), 0L,
                                    255L);
                                rgba[(idx * 4U) + 3U] = static_cast<std::uint8_t>(a);
                            }
                        }

                        CGColorSpaceRef const cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
                        if (cs != nullptr)
                        {
                            constexpr CGBitmapInfo k_bmp_info =
                                static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedLast) | kCGBitmapByteOrder32Big;
                            CGContextRef const ctx = CGBitmapContextCreate(
                                rgba.data(), static_cast<std::size_t>(buf_w), static_cast<std::size_t>(buf_h), 8U,
                                stride, cs, k_bmp_info);
                            if (ctx != nullptr)
                            {
                                cg_img = CGBitmapContextCreateImage(ctx);
                                CGContextRelease(ctx);
                            }
                            CGColorSpaceRelease(cs);
                        }
                        if (cg_img == nullptr)
                        {
                            continue;
                        }
                        img_cache.emplace_back(key, cg_img);
                    }

                    CALayer* const shadow_layer = [CALayer layer];
                    shadow_layer.frame = shadow_frame;
                    shadow_layer.contents = (__bridge id)cg_img;
                    shadow_layer.contentsScale = render_scale;
                    float cum_opacity = 1.0F;
                    for (CALayer* lay = parent_view.layer; lay != nil; lay = lay.superlayer)
                    {
                        cum_opacity *= lay.opacity;
                        if (lay == sl.layer)
                        {
                            break;
                        }
                    }
                    shadow_layer.opacity = (!sl.enabled && cum_opacity > 0.9F) ? 0.5F : 1.0F;
                    if (insert_below != nil)
                    {
                        [parent_view.layer insertSublayer:shadow_layer below:insert_below];
                    }
                    else if (insert_above != nil)
                    {
                        [parent_view.layer insertSublayer:shadow_layer above:insert_above];
                    }
                    else
                    {
                        [parent_view.layer insertSublayer:shadow_layer atIndex:0U];
                    }

                    saved_slider_shadow_state st{shadow_layer, {}};
                    for (UIView* v = parent_view; v != nil && v != sl; v = v.superview)
                    {
                        if (v.clipsToBounds)
                        {
                            st.saved_clips.emplace_back(v, YES);
                            v.clipsToBounds = NO;
                        }
                    }
                    saved.push_back(std::move(st));
                }

                for (const auto& entry : img_cache)
                {
                    CGImageRelease(entry.second);
                }
            }
        }

        struct saved_continuous_corner_state
        {
            UIView* view{nil};
            CALayer* temp_layer{nil};
            UIColor* prev_bg_color{nil};
            CGColorRef prev_layer_bg{nullptr};
            CGFloat prev_border_width{0.0};
            CGFloat prev_corner_radius{0.0};
            BOOL prev_masks_to_bounds{NO};
            float prev_shadow_opacity{0.0F};
            bool restore_shadow_opacity{false};
        };

        [[nodiscard]] bool extract_uicolor_rgba(UIColor* color, UITraitCollection* traits, double& r, double& g,
                                                double& b, double& a)
        {
            if (color == nil)
            {
                r = 0.0;
                g = 0.0;
                b = 0.0;
                a = 0.0;
                return false;
            }
            UIColor* const resolved = (traits != nil) ? [color resolvedColorWithTraitCollection:traits] : color;
            if (resolved == nil)
            {
                return false;
            }
            CGFloat cr = 0.0;
            CGFloat cg = 0.0;
            CGFloat cb = 0.0;
            CGFloat ca = 0.0;
            if (![resolved getRed:&cr green:&cg blue:&cb alpha:&ca])
            {
                CGFloat cw = 0.0;
                if ([resolved getWhite:&cw alpha:&ca])
                {
                    cr = cw;
                    cg = cw;
                    cb = cw;
                }
                else
                {
                    return false;
                }
            }
            r = std::clamp(static_cast<double>(cr), 0.0, 1.0);
            g = std::clamp(static_cast<double>(cg), 0.0, 1.0);
            b = std::clamp(static_cast<double>(cb), 0.0, 1.0);
            a = std::clamp(static_cast<double>(ca), 0.0, 1.0);
            return true;
        }

        void prepare_continuous_corner_layers(UIView* view, UIView* host, CGFloat render_scale,
                                              std::vector<saved_continuous_corner_state>& saved)
        {
            if (view == nil || view.hidden || view.alpha <= 0.0)
            {
                return;
            }
            if ([view isKindOfClass:[UISearchBar class]] || [view isKindOfClass:[UISlider class]] ||
                [view isKindOfClass:[UISwitch class]] || [view isKindOfClass:[UIDatePicker class]] ||
                [view isKindOfClass:[UIProgressView class]] || [view isKindOfClass:[UIActivityIndicatorView class]] ||
                [view isKindOfClass:[WKWebView class]] || [view isKindOfClass:[UIStepper class]])
            {
                return;
            }
            for (UIView* sub in view.subviews)
            {
                prepare_continuous_corner_layers(sub, host, render_scale, saved);
            }
            const bool is_frame_view = ([view class] == [UIView class]);
            const bool is_button_view =
                [view isKindOfClass:[UIButton class]] && (static_cast<UIButton*>(view).currentBackgroundImage == nil);
            const bool is_tf_view = [view isKindOfClass:[NatuiTextField class]];
            if ((!is_frame_view && !is_button_view && !is_tf_view) || view == host || view.superview == nil ||
                !CGAffineTransformIsIdentity(view.transform) || view.bounds.size.width <= 0.0 ||
                view.bounds.size.height <= 0.0)
            {
                return;
            }
            CALayer* const layer = view.layer;
            const bool is_continuous_curve =
                (layer != nil) && [layer.cornerCurve isEqualToString:kCACornerCurveContinuous];
            const bool is_circular_button =
                is_button_view && (layer != nil) && [layer.cornerCurve isEqualToString:kCACornerCurveCircular];
            if (layer == nil || layer.cornerRadius <= 0.01 ||
                (!is_continuous_curve && !is_circular_button) || layer.mask != nil ||
                layer.contents != nil)
            {
                return;
            }
            for (CALayer* sl in layer.sublayers)
            {
                if ([sl isKindOfClass:[CAGradientLayer class]])
                {
                    return;
                }
            }
            const CGRect host_rect = [view convertRect:view.bounds toView:host];
            if (!CGRectIntersectsRect(host_rect, host.bounds))
            {
                return;
            }
            const bool unit_axis_aligned =
                std::abs(host_rect.size.width - view.bounds.size.width) < 1e-3 &&
                std::abs(host_rect.size.height - view.bounds.size.height) < 1e-3;
            if (!unit_axis_aligned)
            {
                return;
            }
            UIColor* const orig_bg_color = view.backgroundColor;
            UIColor* const bg_src =
                (orig_bg_color != nil)
                    ? orig_bg_color
                    : ((layer.backgroundColor != nullptr) ? [UIColor colorWithCGColor:layer.backgroundColor] : nil);
            double bg_r = 0.0;
            double bg_g = 0.0;
            double bg_b = 0.0;
            double bg_a = 0.0;
            const bool has_bg =
                extract_uicolor_rgba(bg_src, host.traitCollection, bg_r, bg_g, bg_b, bg_a) && (bg_a > 0.001);

            const double bw_pt = static_cast<double>(layer.borderWidth);
            double bd_r = 0.0;
            double bd_g = 0.0;
            double bd_b = 0.0;
            double bd_a = 0.0;
            const bool has_border =
                (bw_pt > 0.001) && (layer.borderColor != nullptr) &&
                extract_uicolor_rgba([UIColor colorWithCGColor:layer.borderColor], host.traitCollection, bd_r, bd_g, bd_b,
                                     bd_a) &&
                (bd_a > 0.001);
            if (!has_bg && !has_border)
            {
                return;
            }
            if (layer.masksToBounds)
            {
                const CGRect safe_h = CGRectInset(view.bounds, layer.cornerRadius, 0.0);
                const CGRect safe_v = CGRectInset(view.bounds, 0.0, layer.cornerRadius);
                for (UIView* sub in view.subviews)
                {
                    if (sub.hidden || sub.alpha <= 0.001)
                    {
                        continue;
                    }
                    const bool fits_safe =
                        CGRectContainsRect(safe_h, sub.frame) || CGRectContainsRect(safe_v, sub.frame);
                    bool transparent_label = false;
                    if ([sub isKindOfClass:[UILabel class]])
                    {
                        if (sub.backgroundColor == nil)
                        {
                            transparent_label = true;
                        }
                        else
                        {
                            UIColor* const sbg =
                                [sub.backgroundColor resolvedColorWithTraitCollection:host.traitCollection];
                            transparent_label = (sbg == nil || CGColorGetAlpha(sbg.CGColor) <= 0.001);
                        }
                    }
                    if (!fits_safe && !transparent_label)
                    {
                        return;
                    }
                }
            }

            const double sc = std::max(1.0, static_cast<double>(render_scale));
            const double hx = static_cast<double>(host_rect.origin.x) * sc;
            const double hy = static_cast<double>(host_rect.origin.y) * sc;
            const double w_px = static_cast<double>(host_rect.size.width) * sc;
            const double h_px = static_cast<double>(host_rect.size.height) * sc;
            const int ix0 = static_cast<int>(std::floor(hx)) - 1;
            const int iy0 = static_cast<int>(std::floor(hy)) - 1;
            const int ix1 = static_cast<int>(std::ceil(hx + w_px)) + 1;
            const int iy1 = static_cast<int>(std::ceil(hy + h_px)) + 1;
            const int buf_w = ix1 - ix0;
            const int buf_h = iy1 - iy0;
            if (buf_w <= 0 || buf_h <= 0 || buf_w > 4096 || buf_h > 4096)
            {
                return;
            }
            const double x_off = hx - static_cast<double>(ix0);
            const double y_off = hy - static_cast<double>(iy0);
            const double r_px =
                std::min(static_cast<double>(layer.cornerRadius) * sc, std::min(w_px, h_px) * 0.5);
            const double bw_px = has_border ? (bw_pt * sc) : 0.0;
            std::vector<slider_capsule_segment> outer_segs;
            double p0x_out = 1.0;
            double p0y_out = 1.0;
            if (is_continuous_curve)
            {
                outer_segs = build_continuous_rect_segments(w_px, h_px, r_px);
                if (outer_segs.empty())
                {
                    return;
                }
                p0x_out = std::min(k_cont_corner_p0, w_px / (2.0 * r_px));
                p0y_out = std::min(k_cont_corner_p0, h_px / (2.0 * r_px));
            }
            else if (r_px <= 0.01)
            {
                return;
            }

            const double in_w = w_px - (2.0 * bw_px);
            const double in_h = h_px - (2.0 * bw_px);
            const double in_r = std::max(0.0, r_px - bw_px);
            std::vector<slider_capsule_segment> inner_segs;
            double p0x_in = 1.0;
            double p0y_in = 1.0;
            if (is_continuous_curve && has_border && in_w > 0.0 && in_h > 0.0 && in_r > 0.01)
            {
                inner_segs = build_continuous_rect_segments(in_w, in_h, in_r);
                p0x_in = std::min(k_cont_corner_p0, in_w / (2.0 * in_r));
                p0y_in = std::min(k_cont_corner_p0, in_h / (2.0 * in_r));
            }

            const bool use_double_mask = is_frame_view && !has_border;
            const double interior_x = (p0x_out * r_px) + 2.0;
            const double interior_y = (p0y_out * r_px) + 2.0;
            const double fill_edge = bw_px + 2.0;
            const std::uint8_t bg_pr_u8 =
                static_cast<std::uint8_t>(std::clamp(std::lround(bg_r * bg_a * 255.0), 0L, 255L));
            const std::uint8_t bg_pg_u8 =
                static_cast<std::uint8_t>(std::clamp(std::lround(bg_g * bg_a * 255.0), 0L, 255L));
            const std::uint8_t bg_pb_u8 =
                static_cast<std::uint8_t>(std::clamp(std::lround(bg_b * bg_a * 255.0), 0L, 255L));
            const std::uint8_t bg_pa_u8 =
                static_cast<std::uint8_t>(std::clamp(std::lround(bg_a * 255.0), 0L, 255L));

            double sh_r = 0.0;
            double sh_g = 0.0;
            double sh_b = 0.0;
            double sh_a = 0.0;
            bool bake_shadow =
                is_frame_view && has_bg && (bg_a >= 0.999) &&
                (layer.shadowOpacity > 0.001F) && (layer.shadowRadius > 0.01) &&
                (layer.shadowColor != nullptr) && (layer.shadowPath == nullptr) &&
                extract_uicolor_rgba([UIColor colorWithCGColor:layer.shadowColor], host.traitCollection,
                                     sh_r, sh_g, sh_b, sh_a) &&
                (sh_a > 0.001);
#if TARGET_OS_MACCATALYST
            constexpr double k_frame_shadow_sigma_scale = 0.933;
            constexpr double k_frame_shadow_subpixel_bias = 0.0;
#else
            constexpr double k_frame_shadow_sigma_scale = 0.930;
            constexpr double k_frame_shadow_subpixel_bias = 0.005;
#endif
            const double sh_sigma_px =
                bake_shadow ? (k_frame_shadow_sigma_scale * static_cast<double>(layer.shadowRadius) * sc) : 0.0;
            const double sh_ox_px =
                bake_shadow ? ((static_cast<double>(layer.shadowOffset.width) * sc) + k_frame_shadow_subpixel_bias)
                            : 0.0;
            const double sh_oy_px =
                bake_shadow ? ((static_cast<double>(layer.shadowOffset.height) * sc) + k_frame_shadow_subpixel_bias)
                            : 0.0;
            const int sh_rad = bake_shadow ? std::max(1, static_cast<int>(std::ceil(3.4 * sh_sigma_px))) : 0;
            const int sh_pad_x = bake_shadow ? (sh_rad + static_cast<int>(std::ceil(std::abs(sh_ox_px)))) : 0;
            const int sh_pad_y = bake_shadow ? (sh_rad + static_cast<int>(std::ceil(std::abs(sh_oy_px)))) : 0;
            if (bake_shadow && ((buf_w + (2 * sh_pad_x)) > 4096 || (buf_h + (2 * sh_pad_y)) > 4096))
            {
                bake_shadow = false;
            }

            const auto eval_circular_rect_cov = [](double qx, double qy, double r_eff) -> double {
                if (qx < -1.5 || qy < -1.5)
                {
                    return 0.0;
                }
                if (qx >= r_eff)
                {
                    return std::clamp(qy + 0.5, 0.0, 1.0);
                }
                if (qy >= r_eff)
                {
                    return std::clamp(qx + 0.5, 0.0, 1.0);
                }
                const double dx = r_eff - qx;
                const double dy = r_eff - qy;
                const double d = std::hypot(dx, dy);
                const double sdf = r_eff - d;
                const double aa = (d > 1e-6) ? ((dx + dy) / d) : 1.0;
                return std::clamp((sdf / aa) + 0.5, 0.0, 1.0);
            };
            const std::size_t stride = static_cast<std::size_t>(buf_w) * 4U;
            std::vector<std::uint8_t> rgba(stride * static_cast<std::size_t>(buf_h), 0U);
            std::vector<float> fg_alpha(
                bake_shadow ? (static_cast<std::size_t>(buf_w) * static_cast<std::size_t>(buf_h)) : 0U, 0.0F);
            for (int by = 0; by < buf_h; ++by)
            {
                const double ry = (static_cast<double>(by) + 0.5) - y_off;
                if (ry < -1.5 || ry > h_px + 1.5)
                {
                    continue;
                }
                const double qy = std::min(ry, h_px - ry);
                std::uint8_t* const dst_row = rgba.data() + (static_cast<std::size_t>(by) * stride);
                float* const alpha_row =
                    bake_shadow ? (fg_alpha.data() + (static_cast<std::size_t>(by) * static_cast<std::size_t>(buf_w)))
                                : nullptr;
                for (int bx = 0; bx < buf_w; ++bx)
                {
                    const double rx = (static_cast<double>(bx) + 0.5) - x_off;
                    if (rx < -1.5 || rx > w_px + 1.5)
                    {
                        continue;
                    }
                    const double qx = std::min(rx, w_px - rx);
                    if (has_bg && qx > fill_edge && qy > fill_edge && (qx > interior_x || qy > interior_y))
                    {
                        const std::size_t o = static_cast<std::size_t>(bx) * 4U;
                        dst_row[o + 0U] = bg_pr_u8;
                        dst_row[o + 1U] = bg_pg_u8;
                        dst_row[o + 2U] = bg_pb_u8;
                        dst_row[o + 3U] = bg_pa_u8;
                        if (alpha_row != nullptr)
                        {
                            alpha_row[bx] = static_cast<float>(bg_a);
                        }
                        continue;
                    }
                    const double cov_out =
                        is_continuous_curve ? eval_continuous_rect_cov(qx, qy, r_px, p0x_out, p0y_out, outer_segs)
                                            : eval_circular_rect_cov(qx, qy, r_px);
                    if (cov_out <= 0.0)
                    {
                        continue;
                    }
                    double pr = 0.0;
                    double pg = 0.0;
                    double pb = 0.0;
                    double pa = 0.0;
                    if (has_border)
                    {
                        double cov_in = 0.0;
                        if (in_w > 0.0 && in_h > 0.0)
                        {
                            if (in_r <= 0.01)
                            {
                                cov_in = std::clamp(std::min(qx - bw_px, qy - bw_px) + 0.5, 0.0, 1.0);
                            }
                            else if (is_continuous_curve && !inner_segs.empty())
                            {
                                cov_in = eval_continuous_rect_cov(qx - bw_px, qy - bw_px, in_r, p0x_in, p0y_in,
                                                                  inner_segs);
                            }
                            else if (!is_continuous_curve)
                            {
                                cov_in = eval_circular_rect_cov(qx - bw_px, qy - bw_px, in_r);
                            }
                        }
                        const double bd_cov = std::max(0.0, cov_out - cov_in);
                        if (bd_a >= 0.999)
                        {
                            const double bg_cov = has_bg ? cov_in : 0.0;
                            const double ba = bg_a * bg_cov;
                            pr = (bg_r * ba) + (bd_r * bd_cov);
                            pg = (bg_g * ba) + (bd_g * bd_cov);
                            pb = (bg_b * ba) + (bd_b * bd_cov);
                            pa = ba + bd_cov;
                        }
                        else
                        {
                            const double bg_cov = has_bg ? (is_frame_view ? (cov_out * cov_out) : cov_out) : 0.0;
                            const double ma = bd_a * bd_cov;
                            const double ba = bg_a * bg_cov;
                            const double inv_ma = 1.0 - ma;
                            pr = (bd_r * ma) + (bg_r * ba * inv_ma);
                            pg = (bd_g * ma) + (bg_g * ba * inv_ma);
                            pb = (bd_b * ma) + (bg_b * ba * inv_ma);
                            pa = ma + (ba * inv_ma);
                        }
                    }
                    else
                    {
                        const double bg_cov = use_double_mask ? (cov_out * cov_out) : cov_out;
                        pa = bg_a * bg_cov;
                        pr = bg_r * pa;
                        pg = bg_g * pa;
                        pb = bg_b * pa;
                    }
                    if (pa > 0.0)
                    {
                        if (alpha_row != nullptr)
                        {
                            alpha_row[bx] = static_cast<float>(pa);
                        }
                        const std::size_t o = static_cast<std::size_t>(bx) * 4U;
                        dst_row[o + 0U] = static_cast<std::uint8_t>(std::clamp(std::lround(pr * 255.0), 0L, 255L));
                        dst_row[o + 1U] = static_cast<std::uint8_t>(std::clamp(std::lround(pg * 255.0), 0L, 255L));
                        dst_row[o + 2U] = static_cast<std::uint8_t>(std::clamp(std::lround(pb * 255.0), 0L, 255L));
                        dst_row[o + 3U] = static_cast<std::uint8_t>(std::clamp(std::lround(pa * 255.0), 0L, 255L));
                    }
                }
            }

            std::vector<std::uint8_t> out_rgba;
            std::uint8_t* img_data = rgba.data();
            int img_w = buf_w;
            int img_h = buf_h;
            std::size_t img_stride = stride;
            double img_x_off = x_off;
            double img_y_off = y_off;

            if (bake_shadow)
            {
                const int out_w = buf_w + (2 * sh_pad_x);
                const int out_h = buf_h + (2 * sh_pad_y);
                const std::size_t out_stride = static_cast<std::size_t>(out_w) * 4U;
                bool use_ds = false;
                std::vector<float> blur_low;
                int low_x0 = 0;
                int low_y0 = 0;
                int low_w = 0;
                int low_h = 0;
                int ds = 1;
#if TARGET_OS_MACCATALYST
                if (sh_sigma_px >= 3.0)
                {
                    ds = 2;
                }
#else
                if (sh_sigma_px >= 6.0)
                {
                    ds = 4;
                }
#endif
                std::vector<float> ky;
                std::vector<float> tmp;
                int ish_x = 0;
                int ish_y = 0;
                if (ds > 1)
                {
                    use_ds = true;
                    const int orig_x = static_cast<int>(std::floor(x_off + 0.5));
                    const int orig_y = static_cast<int>(std::floor(y_off + 0.5));
                    const double sigma_ds = sh_sigma_px / static_cast<double>(ds);
                    const double rad_mult = (ds == 2) ? 2.55 : 2.85;
                    const int rad_ds = std::max(1, static_cast<int>(std::ceil(rad_mult * sigma_ds)));
                    const int pad_ds =
                        rad_ds + 4 +
                        static_cast<int>(std::ceil(std::max(std::abs(sh_ox_px), std::abs(sh_oy_px)) /
                                                   static_cast<double>(ds)));
                    low_x0 = orig_x - (pad_ds * ds);
                    low_y0 = orig_y - (pad_ds * ds);
                    const int low_x1 = orig_x + (((buf_w - orig_x + (pad_ds * ds) + ds - 1) / ds) * ds);
                    const int low_y1 = orig_y + (((buf_h - orig_y + (pad_ds * ds) + ds - 1) / ds) * ds);
                    low_w = (low_x1 - low_x0) / ds;
                    low_h = (low_y1 - low_y0) / ds;

                    std::vector<float> low(static_cast<std::size_t>(low_w) * static_cast<std::size_t>(low_h), 0.0F);
                    const float inv_ds2 = 1.0F / static_cast<float>(ds * ds);
                    for (int ly = 0; ly < low_h; ++ly)
                    {
                        const int base_y = low_y0 + (ly * ds);
                        float* const low_row =
                            low.data() + (static_cast<std::size_t>(ly) * static_cast<std::size_t>(low_w));
                        for (int lx = 0; lx < low_w; ++lx)
                        {
                            const int base_x = low_x0 + (lx * ds);
                            float sum = 0.0F;
                            for (int sy = 0; sy < ds; ++sy)
                            {
                                const int by = base_y + sy;
                                if (by < 0 || by >= buf_h)
                                {
                                    continue;
                                }
                                const float* const fg_row =
                                    fg_alpha.data() + (static_cast<std::size_t>(by) * static_cast<std::size_t>(buf_w));
                                for (int sx = 0; sx < ds; ++sx)
                                {
                                    const int bx = base_x + sx;
                                    if (bx >= 0 && bx < buf_w)
                                    {
                                        sum += fg_row[static_cast<std::size_t>(bx)];
                                    }
                                }
                            }
                            low_row[static_cast<std::size_t>(lx)] = sum * inv_ds2;
                        }
                    }

                    const std::size_t klen_ds = static_cast<std::size_t>((2 * rad_ds) + 1);
                    std::vector<float> kd(klen_ds, 0.0F);
                    double kd_sum = 0.0;
                    for (int d = -rad_ds; d <= rad_ds; ++d)
                    {
                        const double ratio = static_cast<double>(d) / sigma_ds;
                        const double w = std::exp(-0.5 * ratio * ratio);
                        kd[static_cast<std::size_t>(d + rad_ds)] = static_cast<float>(w);
                        kd_sum += w;
                    }
                    if (kd_sum > 0.0)
                    {
                        const float inv_kd = static_cast<float>(1.0 / kd_sum);
                        for (float& w : kd)
                        {
                            w *= inv_kd;
                        }
                    }

                    std::vector<float> tmp_low(static_cast<std::size_t>(low_h) * static_cast<std::size_t>(low_w), 0.0F);
                    for (int ly = 0; ly < low_h; ++ly)
                    {
                        const float* const src_row =
                            low.data() + (static_cast<std::size_t>(ly) * static_cast<std::size_t>(low_w));
                        float* const dst_row =
                            tmp_low.data() + (static_cast<std::size_t>(ly) * static_cast<std::size_t>(low_w));
                        for (int lx = 0; lx < low_w; ++lx)
                        {
                            const int d_lo = std::max(-rad_ds, -lx);
                            const int d_hi = std::min(rad_ds, (low_w - 1) - lx);
                            float sum = 0.0F;
                            for (int d = d_lo; d <= d_hi; ++d)
                            {
                                sum += src_row[static_cast<std::size_t>(lx + d)] *
                                       kd[static_cast<std::size_t>(d + rad_ds)];
                            }
                            dst_row[static_cast<std::size_t>(lx)] = sum;
                        }
                    }

                    blur_low.assign(static_cast<std::size_t>(low_h) * static_cast<std::size_t>(low_w), 0.0F);
                    for (int ly = 0; ly < low_h; ++ly)
                    {
                        float* const dst_row =
                            blur_low.data() + (static_cast<std::size_t>(ly) * static_cast<std::size_t>(low_w));
                        const int d_lo = std::max(-rad_ds, -ly);
                        const int d_hi = std::min(rad_ds, (low_h - 1) - ly);
                        for (int d = d_lo; d <= d_hi; ++d)
                        {
                            const float wy = kd[static_cast<std::size_t>(d + rad_ds)];
                            const float* const src_row =
                                tmp_low.data() +
                                (static_cast<std::size_t>(ly + d) * static_cast<std::size_t>(low_w));
                            for (int lx = 0; lx < low_w; ++lx)
                            {
                                dst_row[static_cast<std::size_t>(lx)] += src_row[static_cast<std::size_t>(lx)] * wy;
                            }
                        }
                    }
#if !TARGET_OS_MACCATALYST
                    for (float& bv : blur_low)
                    {
                        bv = static_cast<float>(
                                 std::lround(std::clamp(static_cast<double>(bv), 0.0, 1.0) * 255.0)) /
                             255.0F;
                    }
#endif
                }
                if (!use_ds)
                {
                    ish_x = static_cast<int>(std::lround(sh_ox_px));
                    ish_y = static_cast<int>(std::lround(sh_oy_px));
                    const double fsh_x = sh_ox_px - static_cast<double>(ish_x);
                    const double fsh_y = sh_oy_px - static_cast<double>(ish_y);
                    const std::size_t klen = static_cast<std::size_t>((2 * sh_rad) + 1);
                    std::vector<float> kx(klen, 0.0F);
                    ky.assign(klen, 0.0F);
                    double kx_sum = 0.0;
                    double ky_sum = 0.0;
                    const double inv_2s2 = 0.5 / (sh_sigma_px * sh_sigma_px);
                    for (int d = -sh_rad; d <= sh_rad; ++d)
                    {
                        const double dx = static_cast<double>(d) + fsh_x;
                        const double dy = static_cast<double>(d) + fsh_y;
                        const double wx = std::exp(-(dx * dx) * inv_2s2);
                        const double wy = std::exp(-(dy * dy) * inv_2s2);
                        kx[static_cast<std::size_t>(d + sh_rad)] = static_cast<float>(wx);
                        ky[static_cast<std::size_t>(d + sh_rad)] = static_cast<float>(wy);
                        kx_sum += wx;
                        ky_sum += wy;
                    }
                    if (kx_sum > 0.0)
                    {
                        const float inv_x = static_cast<float>(1.0 / kx_sum);
                        for (float& w : kx)
                        {
                            w *= inv_x;
                        }
                    }
                    if (ky_sum > 0.0)
                    {
                        const float inv_y = static_cast<float>(1.0 / ky_sum);
                        for (float& w : ky)
                        {
                            w *= inv_y;
                        }
                    }

                    tmp.assign(static_cast<std::size_t>(buf_h) * static_cast<std::size_t>(out_w), 0.0F);
                    for (int by = 0; by < buf_h; ++by)
                    {
                        const float* const fg_row =
                            fg_alpha.data() + (static_cast<std::size_t>(by) * static_cast<std::size_t>(buf_w));
                        float* const tmp_row =
                            tmp.data() + (static_cast<std::size_t>(by) * static_cast<std::size_t>(out_w));
                        for (int ox = 0; ox < out_w; ++ox)
                        {
                            const int center_bx = ox - sh_pad_x - ish_x;
                            const int d_lo = std::max(-sh_rad, -center_bx);
                            const int d_hi = std::min(sh_rad, (buf_w - 1) - center_bx);
                            float sum = 0.0F;
                            for (int d = d_lo; d <= d_hi; ++d)
                            {
                                sum += fg_row[static_cast<std::size_t>(center_bx + d)] *
                                       kx[static_cast<std::size_t>(d + sh_rad)];
                            }
                            tmp_row[static_cast<std::size_t>(ox)] = sum;
                        }
                    }
                }

                out_rgba.assign(out_stride * static_cast<std::size_t>(out_h), 0U);
                std::vector<float> blur_row(static_cast<std::size_t>(out_w), 0.0F);
                const double sh_eff_a = sh_a * static_cast<double>(layer.shadowOpacity);
                for (int oy = 0; oy < out_h; ++oy)
                {
                    const int by = oy - sh_pad_y;
                    if (use_ds)
                    {
                        const double v =
                            ((static_cast<double>(by - low_y0) + 0.5 - sh_oy_px) / static_cast<double>(ds)) - 0.5;
                        const double v_fl = std::floor(v);
                        const int y0 = std::clamp(static_cast<int>(v_fl), 0, low_h - 1);
                        const int y1 = std::min(y0 + 1, low_h - 1);
                        const double fy = std::clamp(v - v_fl, 0.0, 1.0);
                        const float* const row0 =
                            blur_low.data() + (static_cast<std::size_t>(y0) * static_cast<std::size_t>(low_w));
                        const float* const row1 =
                            blur_low.data() + (static_cast<std::size_t>(y1) * static_cast<std::size_t>(low_w));
                        for (int ox = 0; ox < out_w; ++ox)
                        {
                            const int bx = ox - sh_pad_x;
                            const double u =
                                ((static_cast<double>(bx - low_x0) + 0.5 - sh_ox_px) / static_cast<double>(ds)) - 0.5;
                            const double u_fl = std::floor(u);
                            const int x0 = std::clamp(static_cast<int>(u_fl), 0, low_w - 1);
                            const int x1 = std::min(x0 + 1, low_w - 1);
                            const double fx = std::clamp(u - u_fl, 0.0, 1.0);
                            const double b00 = static_cast<double>(row0[static_cast<std::size_t>(x0)]);
                            const double b10 = static_cast<double>(row0[static_cast<std::size_t>(x1)]);
                            const double b01 = static_cast<double>(row1[static_cast<std::size_t>(x0)]);
                            const double b11 = static_cast<double>(row1[static_cast<std::size_t>(x1)]);
                            const double b0 = b00 + ((b10 - b00) * fx);
                            const double b1 = b01 + ((b11 - b01) * fx);
                            blur_row[static_cast<std::size_t>(ox)] = static_cast<float>(b0 + ((b1 - b0) * fy));
                        }
                    }
                    else
                    {
                        std::fill(blur_row.begin(), blur_row.end(), 0.0F);
                        const int center_by = oy - sh_pad_y - ish_y;
                        const int d_lo = std::max(-sh_rad, -center_by);
                        const int d_hi = std::min(sh_rad, (buf_h - 1) - center_by);
                        for (int d = d_lo; d <= d_hi; ++d)
                        {
                            const float wy = ky[static_cast<std::size_t>(d + sh_rad)];
                            const float* const tmp_row =
                                tmp.data() +
                                (static_cast<std::size_t>(center_by + d) * static_cast<std::size_t>(out_w));
                            for (int ox = 0; ox < out_w; ++ox)
                            {
                                blur_row[static_cast<std::size_t>(ox)] += tmp_row[static_cast<std::size_t>(ox)] * wy;
                            }
                        }
                    }

                    const bool in_y = (by >= 0 && by < buf_h);
                    const std::uint8_t* const fg_row =
                        in_y ? (rgba.data() + (static_cast<std::size_t>(by) * stride)) : nullptr;
                    std::uint8_t* const out_row = out_rgba.data() + (static_cast<std::size_t>(oy) * out_stride);
                    for (int ox = 0; ox < out_w; ++ox)
                    {
                        const double sa =
                            std::clamp(static_cast<double>(blur_row[static_cast<std::size_t>(ox)]) * sh_eff_a, 0.0,
                                       1.0);
                        const int bx = ox - sh_pad_x;
                        const std::size_t oo = static_cast<std::size_t>(ox) * 4U;
                        if (in_y && bx >= 0 && bx < buf_w)
                        {
                            const std::size_t fo = static_cast<std::size_t>(bx) * 4U;
                            const std::uint8_t fg_r = fg_row[fo + 0U];
                            const std::uint8_t fg_g = fg_row[fo + 1U];
                            const std::uint8_t fg_b = fg_row[fo + 2U];
                            const std::uint8_t fg_a = fg_row[fo + 3U];
                            if (fg_a == 255U)
                            {
                                out_row[oo + 0U] = fg_r;
                                out_row[oo + 1U] = fg_g;
                                out_row[oo + 2U] = fg_b;
                                out_row[oo + 3U] = 255U;
                            }
                            else if (fg_a == 0U)
                            {
                                if (sa > 0.0)
                                {
                                    out_row[oo + 0U] = static_cast<std::uint8_t>(
                                        std::clamp(std::lround(sh_r * sa * 255.0), 0L, 255L));
                                    out_row[oo + 1U] = static_cast<std::uint8_t>(
                                        std::clamp(std::lround(sh_g * sa * 255.0), 0L, 255L));
                                    out_row[oo + 2U] = static_cast<std::uint8_t>(
                                        std::clamp(std::lround(sh_b * sa * 255.0), 0L, 255L));
                                    out_row[oo + 3U] =
                                        static_cast<std::uint8_t>(std::clamp(std::lround(sa * 255.0), 0L, 255L));
                                }
                            }
                            else
                            {
                                const double pr = static_cast<double>(fg_r) / 255.0;
                                const double pg = static_cast<double>(fg_g) / 255.0;
                                const double pb = static_cast<double>(fg_b) / 255.0;
                                const double pa = static_cast<double>(fg_a) / 255.0;
                                const double inv_pa = 1.0 - pa;
                                const double or_v = pr + (sh_r * sa * inv_pa);
                                const double og_v = pg + (sh_g * sa * inv_pa);
                                const double ob_v = pb + (sh_b * sa * inv_pa);
                                const double oa_v = pa + (sa * inv_pa);
                                out_row[oo + 0U] = static_cast<std::uint8_t>(
                                    std::clamp(std::lround(or_v * 255.0), 0L, 255L));
                                out_row[oo + 1U] = static_cast<std::uint8_t>(
                                    std::clamp(std::lround(og_v * 255.0), 0L, 255L));
                                out_row[oo + 2U] = static_cast<std::uint8_t>(
                                    std::clamp(std::lround(ob_v * 255.0), 0L, 255L));
                                out_row[oo + 3U] = static_cast<std::uint8_t>(
                                    std::clamp(std::lround(oa_v * 255.0), 0L, 255L));
                            }
                        }
                        else if (sa > 0.0)
                        {
                            out_row[oo + 0U] = static_cast<std::uint8_t>(
                                std::clamp(std::lround(sh_r * sa * 255.0), 0L, 255L));
                            out_row[oo + 1U] = static_cast<std::uint8_t>(
                                std::clamp(std::lround(sh_g * sa * 255.0), 0L, 255L));
                            out_row[oo + 2U] = static_cast<std::uint8_t>(
                                std::clamp(std::lround(sh_b * sa * 255.0), 0L, 255L));
                            out_row[oo + 3U] =
                                static_cast<std::uint8_t>(std::clamp(std::lround(sa * 255.0), 0L, 255L));
                        }
                    }
                }
                img_data = out_rgba.data();
                img_w = out_w;
                img_h = out_h;
                img_stride = out_stride;
                img_x_off = x_off + static_cast<double>(sh_pad_x);
                img_y_off = y_off + static_cast<double>(sh_pad_y);
            }

            CGColorSpaceRef const cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
            if (cs == nullptr)
            {
                return;
            }
            constexpr CGBitmapInfo k_bmp_info =
                static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedLast) | kCGBitmapByteOrder32Big;
            CGContextRef const ctx = CGBitmapContextCreate(img_data, static_cast<std::size_t>(img_w),
                                                           static_cast<std::size_t>(img_h), 8U, img_stride, cs,
                                                           k_bmp_info);
            CGImageRef const cg_img = (ctx != nullptr) ? CGBitmapContextCreateImage(ctx) : nullptr;
            if (ctx != nullptr)
            {
                CGContextRelease(ctx);
            }
            CGColorSpaceRelease(cs);
            if (cg_img == nullptr)
            {
                return;
            }

            CALayer* const temp_layer = [CALayer layer];
            temp_layer.contentsScale = render_scale;
            temp_layer.contents = (__bridge id)cg_img;
            temp_layer.magnificationFilter = kCAFilterNearest;
            temp_layer.minificationFilter = kCAFilterNearest;
            temp_layer.frame = CGRectMake(static_cast<CGFloat>(-img_x_off / sc), static_cast<CGFloat>(-img_y_off / sc),
                                          static_cast<CGFloat>(static_cast<double>(img_w) / sc),
                                          static_cast<CGFloat>(static_cast<double>(img_h) / sc));
            CGImageRelease(cg_img);
            [layer insertSublayer:temp_layer atIndex:0U];

            CGColorRef retained_bg = (layer.backgroundColor != nullptr) ? CGColorRetain(layer.backgroundColor) : nullptr;
            saved.push_back(saved_continuous_corner_state{view, temp_layer, orig_bg_color, retained_bg,
                                                          layer.borderWidth, layer.cornerRadius, layer.masksToBounds,
                                                          layer.shadowOpacity, bake_shadow});
            if (bake_shadow)
            {
                layer.shadowOpacity = 0.0F;
            }
            view.backgroundColor = nil;
            layer.backgroundColor = nil;
            layer.borderWidth = 0.0;
            layer.cornerRadius = 0.0;
            layer.masksToBounds = NO;
        }
    } // namespace

    std::unique_ptr<platform_runtime> create_platform_runtime()
    {
        auto rt = std::make_unique<platform_runtime>();
        auto quit_flag = std::make_shared<std::atomic<bool>>(false);

        rt->backend_name = "apple_uikit";
        rt->grouped_grid_omits_text_header_footer = true;
        rt->default_collection_item_font_size = 17.0;
        rt->collection_grid_items_keep_desired_height = true;
#if TARGET_OS_MACCATALYST
        rt->collection_header_height_ceil = true;
        rt->collection_default_header_min_height = 20.50;
        rt->default_collection_item_min_height = 20.50;
        rt->collection_grid_col_pixel_scale = 2.0;
        if (@available(macCatalyst 26.0, *))
        {
            rt->title_bar_content_margin = gfx::thickness{90.0, 0.0, 0.0, 0.0};
        }
        else
        {
            rt->title_bar_content_margin = gfx::thickness{80.0, 0.0, 0.0, 0.0};
        }
#else
        rt->collection_grid_col_pixel_scale = 3.0;
#endif
        rt->dispatcher = std::make_unique<uikit_dispatcher>();
        rt->frame_clock = std::make_unique<uikit_frame_clock>();
        rt->peer_factory = std::make_unique<uikit_peer_factory>();
        rt->request_quit = [quit_flag]() {
            quit_flag->store(true, std::memory_order_release);
            dispatch_async(dispatch_get_main_queue(), ^{
                CFRunLoopStop(CFRunLoopGetMain());
            });
        };
        rt->run_loop = [quit_flag](const std::function<void()>& on_ready) -> int {
            @autoreleasepool
            {
                if (on_ready)
                {
                    on_ready();
                }
                while (!quit_flag->load(std::memory_order_acquire))
                {
                    (void)CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, TRUE);
                }
            }
            return 0;
        };
        rt->capture_png = [](ui::node& root, gfx::size viewport, double top_inset, double scale, bool dark_theme,
                             std::string_view png_path, double ui_scale, double bottom_inset) -> bool {
            @autoreleasepool
            {
                auto* const peer = root.peer();
                if (peer == nullptr)
                {
                    return false;
                }
                UIView* const root_view = (__bridge UIView*)peer->native_widget_handle();
                if (root_view == nil)
                {
                    return false;
                }
                __block BOOL ok = NO;
                const double eff_ui_scale = (std::isfinite(ui_scale) && ui_scale > 0.0) ? ui_scale : 1.0;
                double eff_top_inset = std::isfinite(top_inset) ? std::max(0.0, top_inset) : 0.0;
                double eff_bottom_inset = std::isfinite(bottom_inset) ? std::max(0.0, bottom_inset) : 0.0;
#if !TARGET_OS_MACCATALYST
                if (root.kind() == core::control_kind::content_page && !root.children().empty())
                {
                    const auto front_kind = root.children().front()->kind();
                    if (front_kind == core::control_kind::border)
                    {
                        eff_top_inset = 0.0;
                        eff_bottom_inset = 0.0;
                    }
                    else if (front_kind == core::control_kind::scroll_view ||
                             front_kind == core::control_kind::table_view ||
                             front_kind == core::control_kind::web_view)
                    {
                        eff_bottom_inset = 0.0;
                    }
                    if (eff_top_inset > 0.0)
                    {
                        const double child_mt = std::max(0.0, root.children().front()->margin().top);
                        eff_top_inset = std::max(0.0, eff_top_inset - (child_mt * eff_ui_scale));
                    }
                    if (eff_bottom_inset > 0.0)
                    {
                        const double child_mb = std::max(0.0, root.children().front()->margin().bottom);
                        eff_bottom_inset = std::max(0.0, eff_bottom_inset - (child_mb * eff_ui_scale));
                    }
                }
#endif
#if TARGET_OS_MACCATALYST
                apply_catalyst_ns_appearance(dark_theme);
                if ([UIApplication sharedApplication] != nil)
                {
                    for (UIScene* sc in [UIApplication sharedApplication].connectedScenes)
                    {
                        if ([sc isKindOfClass:[UIWindowScene class]])
                        {
                            UIWindowScene* const ws = static_cast<UIWindowScene*>(sc);
                            UIWindow* const kw = ws.keyWindow != nil ? ws.keyWindow : ws.windows.firstObject;
                            if (kw != nil)
                            {
                                kw.overrideUserInterfaceStyle =
                                    dark_theme ? UIUserInterfaceStyleDark : UIUserInterfaceStyleLight;
                                if (@available(macCatalyst 17.0, *))
                                {
                                    kw.traitOverrides.userInterfaceStyle =
                                        dark_theme ? UIUserInterfaceStyleDark : UIUserInterfaceStyleLight;
                                    kw.traitOverrides.displayScale = static_cast<CGFloat>(std::max(1.0, scale));
                                }
                            }
                            break;
                        }
                    }
                }
#endif
#if TARGET_OS_MACCATALYST
                const double raw_logical_w = std::max(1.0, viewport.width / eff_ui_scale);
                const double logical_w = (eff_ui_scale < 0.999) ? std::ceil(raw_logical_w) : raw_logical_w;
                const double full_logical_h =
                    (eff_ui_scale < 0.999) ? std::ceil(std::max(1.0, viewport.height / eff_ui_scale))
                                           : std::max(1.0, viewport.height / eff_ui_scale);
                const double top_logical =
                    (eff_ui_scale < 0.999) ? std::round(eff_top_inset / eff_ui_scale) : (eff_top_inset / eff_ui_scale);
                const double bottom_logical = (eff_ui_scale < 0.999) ? std::round(eff_bottom_inset / eff_ui_scale)
                                                                     : (eff_bottom_inset / eff_ui_scale);
                const double logical_h = std::max(1.0, full_logical_h - top_logical - bottom_logical);
#else
                const double logical_w = std::max(1.0, viewport.width / eff_ui_scale);
                const double logical_h =
                    std::max(1.0, (viewport.height - eff_top_inset - eff_bottom_inset) / eff_ui_scale);
#endif
                UITraitCollection* const style_traits = [UITraitCollection
                    traitCollectionWithUserInterfaceStyle:dark_theme ? UIUserInterfaceStyleDark
                                                                     : UIUserInterfaceStyleLight];
                UITraitCollection* const idiom_traits = [UITraitCollection
#if TARGET_OS_MACCATALYST
                    traitCollectionWithUserInterfaceIdiom:UIUserInterfaceIdiomPad];
#else
                    traitCollectionWithUserInterfaceIdiom:UIUserInterfaceIdiomPhone];
#endif
                UITraitCollection* const scale_traits =
                    [UITraitCollection traitCollectionWithDisplayScale:static_cast<CGFloat>(std::max(1.0, scale))];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
                UITraitCollection* const traits = [UITraitCollection
                    traitCollectionWithTraitsFromCollections:@[ idiom_traits, style_traits, scale_traits ]];
#pragma clang diagnostic pop
                [traits performAsCurrentTraitCollection:^{
                    layout::layout_subtree(root, gfx::rect{0.0, 0.0, logical_w, logical_h});
                    root.flush_native();

                    UIView* const host =
                        [[UIView alloc] initWithFrame:CGRectMake(0.0, 0.0, static_cast<CGFloat>(logical_w),
                                                                 static_cast<CGFloat>(logical_h))];
                    host.overrideUserInterfaceStyle =
                        dark_theme ? UIUserInterfaceStyleDark : UIUserInterfaceStyleLight;
                    if (@available(iOS 17.0, macCatalyst 17.0, *))
                    {
                        host.traitOverrides.userInterfaceStyle =
                            dark_theme ? UIUserInterfaceStyleDark : UIUserInterfaceStyleLight;
                    }
                    host.tintColor = [[UIColor systemBlueColor] resolvedColorWithTraitCollection:traits];
                    host.tintAdjustmentMode = UIViewTintAdjustmentModeNormal;
                    UIColor* bg_resolved = [[UIColor systemBackgroundColor] resolvedColorWithTraitCollection:traits];
                    if (root.kind() == core::control_kind::content_page)
                    {
                        const auto& bg_paint = root.get<gfx::paint>(core::prop_id::background);
                        if (const auto pc = gfx::try_solid_color(bg_paint); pc.has_value() && pc->a >= 0.99F)
                        {
                            bg_resolved = to_ui_color(*pc);
                        }
                        else if (root.is_prop_set(core::prop_id::background_color))
                        {
                            const auto bc = root.get<gfx::color>(core::prop_id::background_color);
                            if (bc.a >= 0.99F)
                            {
                                bg_resolved = to_ui_color(bc);
                            }
                        }
                    }
                    if (!root.is_prop_set(core::prop_id::background) &&
                        !root.is_prop_set(core::prop_id::background_color) && !root.children().empty() &&
                        root.children().front()->kind() == core::control_kind::table_view)
                    {
                        bg_resolved =
                            [[UIColor systemGroupedBackgroundColor] resolvedColorWithTraitCollection:traits];
                    }
                    host.backgroundColor = bg_resolved;
                    [host addSubview:root_view];
#if TARGET_OS_MACCATALYST
                    const CGFloat target_scale = static_cast<CGFloat>(std::max(1.0, scale));
                    if (@available(macCatalyst 17.0, *))
                    {
                        host.traitOverrides.displayScale = target_scale;
                    }
                    const auto apply_target_scale = [&]() {
                        std::vector<UIView*> vstack;
                        vstack.push_back(host);
                        while (!vstack.empty())
                        {
                            UIView* const v = vstack.back();
                            vstack.pop_back();
                            if (std::abs(v.contentScaleFactor - target_scale) > 0.01)
                            {
                                v.contentScaleFactor = target_scale;
                                [v setNeedsDisplay];
                            }
                            std::vector<CALayer*> lstack;
                            if (v.layer != nil)
                            {
                                lstack.push_back(v.layer);
                            }
                            while (!lstack.empty())
                            {
                                CALayer* const l = lstack.back();
                                lstack.pop_back();
                                if (std::abs(l.contentsScale - target_scale) > 0.01)
                                {
                                    l.contentsScale = target_scale;
                                    [l setNeedsDisplay];
                                }
                                for (CALayer* sl in l.sublayers)
                                {
                                    lstack.push_back(sl);
                                }
                            }
                            for (UIView* sv in v.subviews)
                            {
                                vstack.push_back(sv);
                            }
                        }
                    };
                    apply_target_scale();
#endif
                    [host setNeedsLayout];
                    [host layoutIfNeeded];
                    [CATransaction flush];
#if TARGET_OS_MACCATALYST
                    apply_target_scale();
                    [host setNeedsLayout];
                    [host layoutIfNeeded];
                    [CATransaction flush];
#endif

                    struct web_snapshot_entry
                    {
                        UIImage* image{nil};
                        CGRect frame{};
                        CGRect clip{};
                    };
                    std::vector<WKWebView*> webviews;
                    collect_visible_webviews(host, webviews);
                    std::vector<web_snapshot_entry> web_snapshots;
                    if (!webviews.empty())
                    {
#if !TARGET_OS_MACCATALYST
                        if (!dark_theme)
                        {
                            UIColor* const native_ph =
                                [[UIColor placeholderTextColor] resolvedColorWithTraitCollection:traits];
                            const auto restore_native_ph = [&](auto&& self, UIView* v) -> void {
                                if (v == nil)
                                {
                                    return;
                                }
                                if ([v isKindOfClass:[UITextField class]])
                                {
                                    UITextField* const tf = static_cast<UITextField*>(v);
                                    NSAttributedString* const ap = tf.attributedPlaceholder;
                                    if (ap != nil && ap.length > 0U)
                                    {
                                        id const fg = [ap attribute:NSForegroundColorAttributeName
                                                            atIndex:0U
                                                     effectiveRange:nullptr];
                                        if ([fg isKindOfClass:[UIColor class]])
                                        {
                                            CGFloat r = 0.0;
                                            CGFloat g = 0.0;
                                            CGFloat b = 0.0;
                                            CGFloat a = 0.0;
                                            if ([static_cast<UIColor*>(fg) getRed:&r green:&g blue:&b alpha:&a] != NO &&
                                                std::abs(r - (62.0 / 255.0)) < 0.002 &&
                                                std::abs(g - (62.0 / 255.0)) < 0.002 &&
                                                std::abs(b - (68.0 / 255.0)) < 0.002 && std::abs(a - 0.299) < 0.002)
                                            {
                                                NSMutableAttributedString* const mut = [ap mutableCopy];
                                                [mut addAttribute:NSForegroundColorAttributeName
                                                            value:native_ph
                                                            range:NSMakeRange(0U, mut.length)];
                                                tf.attributedPlaceholder = mut;
                                            }
                                        }
                                    }
                                }
                                for (UIView* sub in v.subviews)
                                {
                                    self(self, sub);
                                }
                            };
                            restore_native_ph(restore_native_ph, host);
                        }
#endif
#if TARGET_OS_MACCATALYST
                        apply_catalyst_ns_appearance(dark_theme);
#endif
                        for (WKWebView* const& wv : webviews)
                        {
                            wv.overrideUserInterfaceStyle =
                                dark_theme ? UIUserInterfaceStyleDark : UIUserInterfaceStyleLight;
                            if (@available(iOS 17.0, macCatalyst 17.0, *))
                            {
                                wv.traitOverrides.userInterfaceStyle =
                                    dark_theme ? UIUserInterfaceStyleDark : UIUserInterfaceStyleLight;
                            }
                            [traits performAsCurrentTraitCollection:^{
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
                                [wv traitCollectionDidChange:nil];
#pragma clang diagnostic pop
                            }];
#if TARGET_OS_MACCATALYST
                            apply_catalyst_view_ns_appearance(wv, dark_theme);
#endif
                        }
                        UIWindow* snap_win = nil;
                        bool reused_scene_win = false;
                        UIUserInterfaceStyle prev_win_style = UIUserInterfaceStyleUnspecified;
                        UIUserInterfaceStyle prev_win_trait_style = UIUserInterfaceStyleUnspecified;
#if TARGET_OS_MACCATALYST
                        if (@available(macCatalyst 26.0, *))
                        {
                            std::vector<UIView*> edge_stack;
                            edge_stack.push_back(host);
                            while (!edge_stack.empty())
                            {
                                UIView* const v = edge_stack.back();
                                edge_stack.pop_back();
                                if ([v isKindOfClass:[UIScrollView class]])
                                {
                                    UIScrollView* const sv = static_cast<UIScrollView*>(v);
                                    sv.topEdgeEffect.hidden = YES;
                                    sv.bottomEdgeEffect.hidden = YES;
                                    sv.leftEdgeEffect.hidden = YES;
                                    sv.rightEdgeEffect.hidden = YES;
                                }
                                for (UIView* sub in v.subviews)
                                {
                                    edge_stack.push_back(sub);
                                }
                            }
                        }
                        const bool can_create_window = ([UIApplication sharedApplication] != nil);
#else
                        const bool can_create_window = true;
#endif
                        if (can_create_window)
                        {
                            UIWindowScene* active_scene = nil;
                            if ([UIApplication sharedApplication] != nil)
                            {
                                for (UIScene* sc in [UIApplication sharedApplication].connectedScenes)
                                {
                                    if ([sc isKindOfClass:[UIWindowScene class]])
                                    {
                                        active_scene = static_cast<UIWindowScene*>(sc);
                                        break;
                                    }
                                }
                            }
                            UIWindow* const existing =
                                (active_scene != nil)
                                    ? (active_scene.keyWindow != nil ? active_scene.keyWindow
                                                                     : active_scene.windows.firstObject)
                                    : nil;
                            if (existing != nil)
                            {
                                snap_win = existing;
                                reused_scene_win = true;
                                prev_win_style = snap_win.overrideUserInterfaceStyle;
                                snap_win.overrideUserInterfaceStyle = host.overrideUserInterfaceStyle;
                                if (@available(iOS 17.0, macCatalyst 17.0, *))
                                {
                                    prev_win_trait_style = snap_win.traitOverrides.userInterfaceStyle;
                                    snap_win.traitOverrides.userInterfaceStyle = host.overrideUserInterfaceStyle;
                                }
#if TARGET_OS_MACCATALYST
                                apply_catalyst_ns_appearance(dark_theme);
                                apply_catalyst_view_ns_appearance(snap_win, dark_theme);
#endif
                                UIView* const snap_container =
                                    (snap_win.rootViewController != nil) ? snap_win.rootViewController.view : snap_win;
                                host.frame = CGRectMake(0.0, 0.0, static_cast<CGFloat>(logical_w),
                                                        static_cast<CGFloat>(logical_h));
                                [snap_container addSubview:host];
                                [snap_win layoutIfNeeded];
#if TARGET_OS_MACCATALYST
                                for (WKWebView* const& wv : webviews)
                                {
                                    NSString* const sch =
                                        (wv.URL != nil && wv.URL.scheme != nil) ? wv.URL.scheme.lowercaseString : nil;
                                    if (sch != nil && ([sch isEqualToString:@"http"] || [sch isEqualToString:@"https"]))
                                    {
                                        id<WKNavigationDelegate> const nav = wv.navigationDelegate;
                                        if ([nav isKindOfClass:[NatuiWebDelegate class]])
                                        {
                                            static_cast<NatuiWebDelegate*>(nav).loadPending = YES;
                                            static_cast<NatuiWebDelegate*>(nav).loadFinished = NO;
                                        }
                                        [wv reload];
                                    }
                                }
#endif
                            }
                            else
                            {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
                                snap_win = [[UIWindow alloc] initWithFrame:host.bounds];
#pragma clang diagnostic pop
                                snap_win.overrideUserInterfaceStyle = host.overrideUserInterfaceStyle;
                                if (@available(iOS 17.0, macCatalyst 17.0, *))
                                {
                                    snap_win.traitOverrides.userInterfaceStyle = host.overrideUserInterfaceStyle;
                                }
#if TARGET_OS_MACCATALYST
                                apply_catalyst_view_ns_appearance(snap_win, dark_theme);
#endif
                                [snap_win addSubview:host];
                                [snap_win layoutIfNeeded];
                            }
                        }

                        const auto load_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
                        while (std::chrono::steady_clock::now() < load_deadline)
                        {
                            bool any_loading = false;
                            for (WKWebView* const& wv : webviews)
                            {
                                id<WKNavigationDelegate> const nav = wv.navigationDelegate;
                                const bool del_pending = [nav isKindOfClass:[NatuiWebDelegate class]] &&
                                                         static_cast<NatuiWebDelegate*>(nav).loadPending != NO;
                                if (wv.isLoading || del_pending)
                                {
                                    any_loading = true;
                                    break;
                                }
                            }
                            if (!any_loading)
                            {
                                break;
                            }
                            (void)CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.02, false);
                        }
                        for (int settle = 0; settle < 8; ++settle)
                        {
                            (void)CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.04, false);
                        }
                        if (snap_win != nil)
                        {
                            [snap_win layoutIfNeeded];
                        }
                        else
                        {
                            [host layoutIfNeeded];
                        }
                        [CATransaction flush];

                        web_snapshots.reserve(webviews.size());
                        for (WKWebView* const& wv : webviews)
                        {
                            WKSnapshotConfiguration* const snap_cfg = [[WKSnapshotConfiguration alloc] init];
                            snap_cfg.rect = wv.bounds;
                            snap_cfg.snapshotWidth = @(wv.bounds.size.width);
                            snap_cfg.afterScreenUpdates = (snap_win != nil) ? YES : NO;
                            __block UIImage* captured_img = nil;
                            __block BOOL snap_done = NO;
                            [wv takeSnapshotWithConfiguration:snap_cfg
                                            completionHandler:^(UIImage* image, NSError* error) {
                                                (void)error;
                                                captured_img = image;
                                                snap_done = YES;
                                            }];
                            const auto snap_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
                            while (!snap_done && std::chrono::steady_clock::now() < snap_deadline)
                            {
                                (void)CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.02, false);
                            }
                            if (captured_img != nil)
                            {
                                web_snapshots.push_back(web_snapshot_entry{captured_img,
                                                                           [wv convertRect:wv.bounds toView:host],
                                                                           clip_rect_in_host(wv, host)});
                            }
                        }
                        if (snap_win != nil)
                        {
                            [host removeFromSuperview];
                            if (reused_scene_win)
                            {
                                snap_win.overrideUserInterfaceStyle = prev_win_style;
                                if (@available(iOS 17.0, macCatalyst 17.0, *))
                                {
                                    snap_win.traitOverrides.userInterfaceStyle = prev_win_trait_style;
                                }
                            }
                            else
                            {
                                snap_win.hidden = YES;
                                snap_win.rootViewController = nil;
                            }
                        }
                    }

                    struct mc_stepper_snapshot_entry
                    {
                        UIImage* image{nil};
                        CGRect frame{};
                        CGRect clip{};
                        CGFloat alpha{1.0};
                    };
                    std::vector<UIStepper*> mc_steppers;
                    std::vector<mc_stepper_snapshot_entry> mc_stepper_snapshots;
#if TARGET_OS_MACCATALYST
                    if (@available(macCatalyst 26.0, *))
                    {
                        collect_visible_steppers(host, mc_steppers);
                        if (!mc_steppers.empty() && [UIApplication sharedApplication] != nil)
                        {
                            UIWindowScene* active_scene = nil;
                            for (UIScene* sc in [UIApplication sharedApplication].connectedScenes)
                            {
                                if ([sc isKindOfClass:[UIWindowScene class]])
                                {
                                    active_scene = static_cast<UIWindowScene*>(sc);
                                    break;
                                }
                            }
                            UIWindow* const snap_win =
                                (active_scene != nil)
                                    ? (active_scene.keyWindow != nil ? active_scene.keyWindow
                                                                     : active_scene.windows.firstObject)
                                    : nil;
                            if (snap_win != nil)
                            {
                                const CGFloat stepper_scale = static_cast<CGFloat>(std::max(1.0, scale));
                                const UIUserInterfaceStyle target_style =
                                    dark_theme ? UIUserInterfaceStyleDark : UIUserInterfaceStyleLight;
                                const UIUserInterfaceStyle prev_win_style = snap_win.overrideUserInterfaceStyle;
                                UIUserInterfaceStyle prev_win_trait_style = UIUserInterfaceStyleUnspecified;
                                snap_win.overrideUserInterfaceStyle = target_style;
                                if (@available(iOS 17.0, macCatalyst 17.0, *))
                                {
                                    prev_win_trait_style = snap_win.traitOverrides.userInterfaceStyle;
                                    snap_win.traitOverrides.userInterfaceStyle = target_style;
                                }
#if TARGET_OS_MACCATALYST
                                apply_catalyst_ns_appearance(dark_theme);
                                apply_catalyst_view_ns_appearance(snap_win, dark_theme);
#endif

                                UIView* const snap_container =
                                    (snap_win.rootViewController != nil) ? snap_win.rootViewController.view : snap_win;
                                CGFloat total_h = 0.0;
                                CGFloat max_w = 1.0;
                                for (UIStepper* const& st : mc_steppers)
                                {
                                    max_w = std::max(max_w, st.bounds.size.width);
                                    total_h += st.bounds.size.height + 8.0;
                                }
#if TARGET_OS_MACCATALYST
                                const CGFloat scratch_x = 100.0;
#else
                                const CGFloat scratch_x = 20.0;
#endif
                                UIView* const scratch = [[UIView alloc]
                                    initWithFrame:CGRectMake(scratch_x, 100.0, max_w, std::max(1.0, total_h))];
                                scratch.opaque = NO;
                                scratch.backgroundColor = [UIColor clearColor];
                                scratch.overrideUserInterfaceStyle = target_style;
                                if (@available(iOS 17.0, macCatalyst 17.0, *))
                                {
                                    scratch.traitOverrides.userInterfaceStyle = target_style;
                                    scratch.traitOverrides.displayScale = stepper_scale;
                                }
                                std::vector<UIStepper*> proxies;
                                proxies.reserve(mc_steppers.size());
                                CGFloat cur_y = 0.0;
                                for (UIStepper* const& st : mc_steppers)
                                {
                                    UIStepper* const px = [[UIStepper alloc]
                                        initWithFrame:CGRectMake(0.0, cur_y, st.bounds.size.width,
                                                                 st.bounds.size.height)];
                                    px.minimumValue = st.minimumValue;
                                    px.maximumValue = st.maximumValue;
                                    px.stepValue = st.stepValue;
                                    px.value = st.value;
                                    px.wraps = st.wraps;
                                    px.autorepeat = st.autorepeat;
                                    px.continuous = st.continuous;
                                    px.enabled = st.enabled;
                                    if (st.tintColor != nil)
                                    {
                                        px.tintColor = st.tintColor;
                                    }
                                    px.overrideUserInterfaceStyle = target_style;
                                    if (@available(iOS 17.0, macCatalyst 17.0, *))
                                    {
                                        px.traitOverrides.userInterfaceStyle = target_style;
                                        px.traitOverrides.displayScale = stepper_scale;
                                    }
                                    px.contentScaleFactor = stepper_scale;
                                    if (px.layer != nil)
                                    {
                                        px.layer.contentsScale = stepper_scale;
                                    }
                                    [scratch addSubview:px];
#if TARGET_OS_MACCATALYST
                                    apply_catalyst_view_ns_appearance(px, dark_theme);
#endif
                                    proxies.push_back(px);
                                    cur_y += st.bounds.size.height + 8.0;
                                }
                                [snap_container addSubview:scratch];
                                for (int settle = 0; settle < 3; ++settle)
                                {
                                    (void)CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.02, false);
                                }
                                [snap_win layoutIfNeeded];
                                [CATransaction flush];

                                UIGraphicsImageRendererFormat* const pfmt =
                                    [UIGraphicsImageRendererFormat defaultFormat];
                                pfmt.scale = stepper_scale;
                                pfmt.opaque = NO;
                                pfmt.preferredRange = UIGraphicsImageRendererFormatRangeStandard;

                                // Warmup pass so SwiftUI DesignLibraryStepper commits its initial tile.
                                UIStepper* const first_px = proxies.front();
                                if (first_px.bounds.size.width > 0.0 && first_px.bounds.size.height > 0.0)
                                {
                                    UIGraphicsImageRenderer* const warm_r =
                                        [[UIGraphicsImageRenderer alloc] initWithSize:first_px.bounds.size format:pfmt];
                                    (void)[warm_r imageWithActions:^(UIGraphicsImageRendererContext* wctx) {
                                        (void)wctx;
                                        (void)[first_px drawViewHierarchyInRect:first_px.bounds
                                                             afterScreenUpdates:YES];
                                    }];
                                    (void)CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.02, false);
                                    [CATransaction flush];
                                }

                                mc_stepper_snapshots.reserve(mc_steppers.size());
                                for (std::size_t idx = 0U; idx < mc_steppers.size(); ++idx)
                                {
                                    UIStepper* const st = mc_steppers[idx];
                                    UIStepper* const px = proxies[idx];
                                    const CGRect clip = clip_rect_in_host(st, host);
                                    if (CGRectIsEmpty(clip) || px.bounds.size.width <= 0.0 ||
                                        px.bounds.size.height <= 0.0)
                                    {
                                        continue;
                                    }
                                    CGFloat eff_alpha = 1.0;
                                    UIView* start_anc = [st.superview isKindOfClass:[NatuiStepperView class]]
                                                            ? st.superview
                                                            : st;
                                    for (UIView* anc = start_anc; anc != nil && anc != host; anc = anc.superview)
                                    {
                                        eff_alpha *= anc.alpha;
                                    }
                                    if (eff_alpha <= 0.01)
                                    {
                                        continue;
                                    }
                                    UIGraphicsImageRenderer* const px_r =
                                        [[UIGraphicsImageRenderer alloc] initWithSize:px.bounds.size format:pfmt];
                                    UIImage* const px_img =
                                        [px_r imageWithActions:^(UIGraphicsImageRendererContext* pctx) {
                                            (void)pctx;
                                            (void)[px drawViewHierarchyInRect:px.bounds afterScreenUpdates:YES];
                                        }];
                                    if (px_img != nil)
                                    {
                                        mc_stepper_snapshots.push_back(mc_stepper_snapshot_entry{
                                            px_img, [st convertRect:st.bounds toView:host], clip, eff_alpha});
                                    }
                                }
                                [scratch removeFromSuperview];
                                snap_win.overrideUserInterfaceStyle = prev_win_style;
                                if (@available(iOS 17.0, macCatalyst 17.0, *))
                                {
                                    snap_win.traitOverrides.userInterfaceStyle = prev_win_trait_style;
                                }
                            }
                        }
                    }
#endif

#if TARGET_OS_MACCATALYST
                    std::vector<UISlider*> mc_sliders;
                    std::vector<UISearchBar*> mc_search_bars;
                    UIWindow* mc_slider_win = nil;
                    if (@available(macCatalyst 26.0, *))
                    {
                        const auto has_mc_ancestor_transform = [&](UIView* view) -> bool {
                            for (UIView* anc = view; anc != nil && anc != host; anc = anc.superview)
                            {
                                if (!CGAffineTransformIsIdentity(anc.transform) ||
                                    (anc.layer != nil && !CATransform3DIsIdentity(anc.layer.transform)))
                                {
                                    return true;
                                }
                            }
                            return false;
                        };
                        std::vector<UIView*> mc_sl_stack;
                        mc_sl_stack.push_back(host);
                        while (!mc_sl_stack.empty())
                        {
                            UIView* const v = mc_sl_stack.back();
                            mc_sl_stack.pop_back();
                            if (v == nil || v.hidden || v.alpha <= 0.01)
                            {
                                continue;
                            }
                            if ([v isKindOfClass:[UISlider class]])
                            {
                                if (!has_mc_ancestor_transform(v) && v.bounds.size.width > 0.0 &&
                                    v.bounds.size.height > 0.0 && v.layer.borderWidth <= 0.0 &&
                                    v.layer.cornerRadius <= 0.0)
                                {
                                    mc_sliders.push_back(static_cast<UISlider*>(v));
                                }
                                continue;
                            }
                            if ([v isKindOfClass:[UISearchBar class]])
                            {
                                UISearchBar* const sb = static_cast<UISearchBar*>(v);
                                const bool has_custom_bg =
                                    (sb.backgroundColor != nil &&
                                     CGColorGetAlpha(sb.backgroundColor.CGColor) >= 0.01) ||
                                    (sb.barTintColor != nil && CGColorGetAlpha(sb.barTintColor.CGColor) >= 0.01);
                                if (!has_custom_bg && !has_mc_ancestor_transform(sb) &&
                                    sb.bounds.size.width > 0.0 && sb.bounds.size.height > 0.0)
                                {
                                    mc_search_bars.push_back(sb);
                                }
                                continue;
                            }
                            for (UIView* sub in v.subviews)
                            {
                                mc_sl_stack.push_back(sub);
                            }
                        }
                        if ((!mc_sliders.empty() || !mc_search_bars.empty()) && [UIApplication sharedApplication] != nil)
                        {
                            UIWindowScene* active_scene = nil;
                            for (UIScene* sc in [UIApplication sharedApplication].connectedScenes)
                            {
                                if ([sc isKindOfClass:[UIWindowScene class]])
                                {
                                    active_scene = static_cast<UIWindowScene*>(sc);
                                    break;
                                }
                            }
                            mc_slider_win = (active_scene != nil)
                                                ? (active_scene.keyWindow != nil ? active_scene.keyWindow
                                                                                 : active_scene.windows.firstObject)
                                                : nil;
                        }
                        if (mc_slider_win == nil)
                        {
                            mc_sliders.clear();
                            mc_search_bars.clear();
                        }
                    }
#endif

#if !TARGET_OS_MACCATALYST
                    std::vector<UISearchBar*> all_ios_sbs;
                    std::vector<UISearchBar*> ios_sbs;
                    std::vector<UISlider*> ios_sliders;
                    std::vector<UISwitch*> ios_switches;
                    std::vector<UIStepper*> ios_steppers;
                    std::vector<NatuiTextField*> ios_grad_tfs;
                    std::vector<UIView*> ios_masked_views;
                    std::vector<NatuiShapeView*> ios_ellipse_shapes;
                    std::vector<NatuiBorderView*> ios_border_views;
                    std::vector<NatuiBorderLayer*> ios_border_layers;
                    std::vector<UIView*> ios_shadow_frames;
                    std::vector<std::pair<UIView*, UIImage*>> ios_frame_child_imgs;
                    std::vector<UIView*> ios_overlays;
                    UIWindow* ios_sb_win = nil;
                    if (@available(iOS 26.0, *))
                    {
                        const auto has_ancestor_transform = [&](UIView* view) -> bool {
                            for (UIView* anc = view; anc != nil && anc != host; anc = anc.superview)
                            {
                                if (!CGAffineTransformIsIdentity(anc.transform) ||
                                    !CATransform3DIsIdentity(anc.layer.transform))
                                {
                                    return true;
                                }
                            }
                            return false;
                        };
                        std::vector<UIView*> sb_collect_stack;
                        sb_collect_stack.push_back(host);
                        while (!sb_collect_stack.empty())
                        {
                            UIView* const v = sb_collect_stack.back();
                            sb_collect_stack.pop_back();
                            if (v == nil || v.hidden || v.alpha <= 0.01)
                            {
                                continue;
                            }
                            if ([v isKindOfClass:[UISlider class]])
                            {
                                if (!has_ancestor_transform(v) && v.bounds.size.width > 0.0 &&
                                    v.bounds.size.height > 0.0 && v.layer.borderWidth <= 0.0 &&
                                    v.layer.cornerRadius <= 0.0)
                                {
                                    ios_sliders.push_back(static_cast<UISlider*>(v));
                                    ios_overlays.push_back(v);
                                }
                                continue;
                            }
                            if ([v isKindOfClass:[UISwitch class]])
                            {
                                UISwitch* const sw = static_cast<UISwitch*>(v);
                                if (!has_ancestor_transform(v) && sw.thumbTintColor == nil &&
                                    v.bounds.size.width > 0.0 && v.bounds.size.height > 0.0 &&
                                    v.layer.borderWidth <= 0.0 && v.layer.cornerRadius <= 0.0)
                                {
                                    ios_switches.push_back(sw);
                                    ios_overlays.push_back(sw);
                                }
                                continue;
                            }
                            if ([v isKindOfClass:[UIStepper class]])
                            {
                                if (!has_ancestor_transform(v) && v.bounds.size.width > 0.0 &&
                                    v.bounds.size.height > 0.0)
                                {
                                    ios_steppers.push_back(static_cast<UIStepper*>(v));
                                    ios_overlays.push_back(v);
                                }
                                continue;
                            }
                            if ([v isKindOfClass:[UISearchBar class]])
                            {
                                UISearchBar* const sb = static_cast<UISearchBar*>(v);
                                if (sb.bounds.size.width > 0.0 && sb.bounds.size.height > 0.0)
                                {
                                    all_ios_sbs.push_back(sb);
                                }
                                const bool has_custom_bg =
                                    (sb.backgroundColor != nil &&
                                     CGColorGetAlpha(sb.backgroundColor.CGColor) >= 0.01) ||
                                    (sb.barTintColor != nil && CGColorGetAlpha(sb.barTintColor.CGColor) >= 0.01);
                                bool has_transform = false;
                                for (UIView* anc = sb; anc != nil && anc != host; anc = anc.superview)
                                {
                                    if (!CGAffineTransformIsIdentity(anc.transform))
                                    {
                                        has_transform = true;
                                        break;
                                    }
                                }
                                if (!has_custom_bg && !has_transform && sb.bounds.size.width > 0.0 &&
                                    sb.bounds.size.height > 0.0)
                                {
                                    ios_sbs.push_back(sb);
                                    ios_overlays.push_back(sb);
                                }
                                continue;
                            }
                            if ([v isKindOfClass:[NatuiTextField class]])
                            {
                                NatuiTextField* const tf = static_cast<NatuiTextField*>(v);
                                if (!has_ancestor_transform(v) && v.bounds.size.width > 0.0 &&
                                    v.bounds.size.height > 0.0)
                                {
                                    bool has_linear_grad = false;
                                    for (CALayer* sub in tf.layer.sublayers)
                                    {
                                        if ([sub isKindOfClass:[NatuiGradientLayer class]])
                                        {
                                            NatuiGradientLayer* const gl = static_cast<NatuiGradientLayer*>(sub);
                                            if (gl.isRadial == NO && gl.stopColors.count >= 2U)
                                            {
                                                has_linear_grad = true;
                                                break;
                                            }
                                        }
                                    }
                                    if (has_linear_grad)
                                    {
                                        ios_grad_tfs.push_back(tf);
                                        ios_overlays.push_back(tf);
                                        continue;
                                    }
                                }
                            }
                            if (([v isKindOfClass:[UIImageView class]] || [v isKindOfClass:[NatuiLabel class]]) &&
                                [v.layer.mask isKindOfClass:[CAShapeLayer class]])
                            {
                                CAShapeLayer* const sm = static_cast<CAShapeLayer*>(v.layer.mask);
                                if (sm.path != nullptr && !has_ancestor_transform(v) && v.bounds.size.width > 0.0 &&
                                    v.bounds.size.height > 0.0 && v.layer.borderWidth <= 0.0 &&
                                    v.layer.shadowOpacity <= 0.001F && v.subviews.count == 0U &&
                                    v.layer.sublayers.count == 0U)
                                {
                                    ios_masked_views.push_back(v);
                                    ios_overlays.push_back(v);
                                    continue;
                                }
                            }
                            if ([v isKindOfClass:[NatuiShapeView class]])
                            {
                                NatuiShapeView* const sv = static_cast<NatuiShapeView*>(v);
                                if (sv.shapeKind == natui::core::control_kind::ellipse && !has_ancestor_transform(v) &&
                                    v.bounds.size.width > 0.0 && v.bounds.size.height > 0.0 && v.layer.mask == nil &&
                                    v.subviews.count == 0U)
                                {
                                    ios_ellipse_shapes.push_back(sv);
                                    ios_overlays.push_back(sv);
                                    continue;
                                }
                            }
                            if ([v isKindOfClass:[NatuiBorderView class]] && !has_ancestor_transform(v) &&
                                v.bounds.size.width > 0.0 && v.bounds.size.height > 0.0 && v.layer.mask == nil)
                            {
                                NatuiBorderLayer* bl = nil;
                                for (CALayer* sl in v.layer.sublayers)
                                {
                                    if ([sl isKindOfClass:[NatuiBorderLayer class]] && !sl.hidden &&
                                        [static_cast<NatuiBorderLayer*>(sl) clipPath] != nullptr)
                                    {
                                        bl = static_cast<NatuiBorderLayer*>(sl);
                                        break;
                                    }
                                }
                                if (bl != nil)
                                {
                                    bool all_subs_overlay = true;
                                    for (UIView* bsub in v.subviews)
                                    {
                                        if (bsub.hidden || bsub.alpha <= 0.0)
                                        {
                                            continue;
                                        }
                                        const bool is_masked_leaf =
                                            ([bsub isKindOfClass:[UIImageView class]] ||
                                             [bsub isKindOfClass:[NatuiLabel class]]) &&
                                            !has_ancestor_transform(bsub) && bsub.bounds.size.width > 0.0 &&
                                            bsub.bounds.size.height > 0.0 &&
                                            [bsub.layer.mask isKindOfClass:[CAShapeLayer class]] &&
                                            bsub.subviews.count == 0U;
                                        if (!is_masked_leaf)
                                        {
                                            all_subs_overlay = false;
                                            break;
                                        }
                                    }
                                    if (all_subs_overlay)
                                    {
                                        ios_border_views.push_back(static_cast<NatuiBorderView*>(v));
                                        ios_border_layers.push_back(bl);
                                        ios_overlays.push_back(v);
                                    }
                                }
                            }
                            if (v != host && [v class] == [UIView class] && !has_ancestor_transform(v) &&
                                v.bounds.size.width > 0.0 && v.bounds.size.height > 0.0 && v.layer != nil &&
                                v.layer.shadowOpacity > 0.001F && v.layer.shadowRadius > 0.01 &&
                                v.layer.shadowColor != nullptr && v.layer.shadowPath == nullptr &&
                                v.layer.cornerRadius > 0.01 &&
                                [v.layer.cornerCurve isEqualToString:kCACornerCurveContinuous] &&
                                v.layer.mask == nil && v.backgroundColor != nil &&
                                CGColorGetAlpha(v.backgroundColor.CGColor) >= 0.999)
                            {
                                bool has_overlay_desc = false;
                                std::vector<UIView*> fstack;
                                for (UIView* fsub in v.subviews)
                                {
                                    fstack.push_back(fsub);
                                }
                                while (!fstack.empty() && !has_overlay_desc)
                                {
                                    UIView* const fv = fstack.back();
                                    fstack.pop_back();
                                    if (fv == nil)
                                    {
                                        continue;
                                    }
                                    if ([fv isKindOfClass:[UISlider class]] || [fv isKindOfClass:[UISwitch class]] ||
                                        [fv isKindOfClass:[UIStepper class]] ||
                                        [fv isKindOfClass:[UISearchBar class]] || [fv isKindOfClass:[WKWebView class]])
                                    {
                                        has_overlay_desc = true;
                                        break;
                                    }
                                    if ([fv isKindOfClass:[NatuiTextField class]])
                                    {
                                        for (CALayer* lsub in fv.layer.sublayers)
                                        {
                                            if ([lsub isKindOfClass:[NatuiGradientLayer class]])
                                            {
                                                has_overlay_desc = true;
                                                break;
                                            }
                                        }
                                    }
                                    if (([fv isKindOfClass:[UIImageView class]] ||
                                         [fv isKindOfClass:[NatuiLabel class]]) &&
                                        [fv.layer.mask isKindOfClass:[CAShapeLayer class]])
                                    {
                                        has_overlay_desc = true;
                                        break;
                                    }
                                    if ([fv isKindOfClass:[NatuiShapeView class]] &&
                                        static_cast<NatuiShapeView*>(fv).shapeKind ==
                                            natui::core::control_kind::ellipse)
                                    {
                                        has_overlay_desc = true;
                                        break;
                                    }
                                    for (UIView* fsub in fv.subviews)
                                    {
                                        fstack.push_back(fsub);
                                    }
                                }
                                if (!has_overlay_desc)
                                {
                                    ios_shadow_frames.push_back(v);
                                    ios_overlays.push_back(v);
                                    continue;
                                }
                            }
                            NSArray<UIView*>* const subs = v.subviews;
                            for (NSInteger i = static_cast<NSInteger>(subs.count) - 1; i >= 0; --i)
                            {
                                sb_collect_stack.push_back(subs[static_cast<NSUInteger>(i)]);
                            }
                        }
                        if (!ios_overlays.empty() && [UIApplication sharedApplication] != nil)
                        {
                            UIWindowScene* active_scene = nil;
                            for (UIScene* sc in [UIApplication sharedApplication].connectedScenes)
                            {
                                if ([sc isKindOfClass:[UIWindowScene class]])
                                {
                                    active_scene = static_cast<UIWindowScene*>(sc);
                                    break;
                                }
                            }
                            ios_sb_win = (active_scene != nil)
                                             ? (active_scene.keyWindow != nil ? active_scene.keyWindow
                                                                              : active_scene.windows.firstObject)
                                             : nil;
                        }
                        if (ios_sb_win == nil)
                        {
                            ios_sbs.clear();
                            ios_sliders.clear();
                            ios_switches.clear();
                            ios_steppers.clear();
                            ios_grad_tfs.clear();
                            ios_masked_views.clear();
                            ios_ellipse_shapes.clear();
                            ios_border_views.clear();
                            ios_border_layers.clear();
                            ios_shadow_frames.clear();
                            ios_frame_child_imgs.clear();
                            ios_overlays.clear();
                        }
                    }
#endif

                    UIGraphicsImageRendererFormat* const fmt = [UIGraphicsImageRendererFormat defaultFormat];
                    fmt.scale = static_cast<CGFloat>(std::max(1.0, scale));
                    fmt.opaque = YES;
                    fmt.preferredRange = UIGraphicsImageRendererFormatRangeStandard;
                    UIGraphicsImageRenderer* const renderer = [[UIGraphicsImageRenderer alloc]
                        initWithSize:CGSizeMake(static_cast<CGFloat>(viewport.width),
                                                static_cast<CGFloat>(viewport.height))
                              format:fmt];
                    const auto draw_host_contents = [&](CGContextRef cg) {
#if TARGET_OS_MACCATALYST
                        CGContextSetAllowsFontSmoothing(cg, true);
                        CGContextSetShouldSmoothFonts(cg, true);
#else
                        CGContextSetAllowsFontSmoothing(cg, false);
                        CGContextSetShouldSmoothFonts(cg, false);
#endif
                        CGContextSetShouldAntialias(cg, true);
                        std::vector<saved_image_state> saved_images;
                        prepare_bilinear_upscaled_images(host, host, fmt.scale, saved_images);
                        std::vector<saved_snapped_bg_state> saved_bgs;
                        prepare_snapped_solid_backgrounds(host, host, fmt.scale, saved_bgs);
                        std::vector<saved_fractional_label_state> saved_labels;
                        prepare_fractional_labels(host, host, fmt.scale, bg_resolved, saved_labels);
#if !TARGET_OS_MACCATALYST
                        if (dark_theme)
                        {
                            prepare_dark_placeholder_labels(host, host, fmt.scale, saved_labels);
                        }
#endif
                        std::vector<saved_indicator_dot_state> saved_indicator_dots;
                        prepare_indicator_dots(host, host, fmt.scale, saved_indicator_dots);
#if !TARGET_OS_MACCATALYST
                        std::vector<std::pair<UIView*, BOOL>> saved_ios_slider_hidden;
                        for (UISlider* const& sl : ios_sliders)
                        {
                            saved_ios_slider_hidden.emplace_back(sl, sl.hidden);
                            sl.hidden = YES;
                        }
#else
                        std::vector<std::pair<UIView*, BOOL>> saved_mc_slider_hidden;
                        for (UISlider* const& sl : mc_sliders)
                        {
                            saved_mc_slider_hidden.emplace_back(sl, sl.hidden);
                            sl.hidden = YES;
                        }
                        for (UISearchBar* const& sb : mc_search_bars)
                        {
                            saved_mc_slider_hidden.emplace_back(sb, sb.hidden);
                            sb.hidden = YES;
                        }
#endif
                        std::vector<saved_slider_track_state> saved_slider_tracks;
                        prepare_slider_tracks(host, fmt.scale, saved_slider_tracks);
                        std::vector<saved_slider_shadow_state> saved_slider_shadows;
                        prepare_slider_thumb_shadows(host, fmt.scale, saved_slider_shadows);
#if !TARGET_OS_MACCATALYST
                        std::vector<std::pair<UIView*, CALayerCornerCurve>> saved_ios_frame_curves;
                        for (UIView* const& fv : ios_shadow_frames)
                        {
                            saved_ios_frame_curves.emplace_back(fv, fv.layer.cornerCurve);
                            fv.layer.cornerCurve = kCACornerCurveCircular;
                        }
#endif
                        std::vector<saved_continuous_corner_state> saved_cont;
                        prepare_continuous_corner_layers(host, host, fmt.scale, saved_cont);
#if !TARGET_OS_MACCATALYST
                        for (const auto& entry : saved_ios_frame_curves)
                        {
                            entry.first.layer.cornerCurve = entry.second;
                        }
#endif
#if TARGET_OS_MACCATALYST
                        std::vector<std::pair<UIView*, BOOL>> saved_dp_subview_hidden;
                        {
                            std::vector<UIDatePicker*> dp_views;
                            collect_visible_date_pickers(host, dp_views);
                            for (UIDatePicker* const& dp : dp_views)
                            {
                                for (UIView* sub in dp.subviews)
                                {
                                    saved_dp_subview_hidden.emplace_back(sub, sub.hidden);
                                    sub.hidden = YES;
                                }
                            }
                            std::vector<UISwitch*> sw_views;
                            collect_visible_switches(host, sw_views);
                            for (UISwitch* const& sw : sw_views)
                            {
                                for (UIView* sub in sw.subviews)
                                {
                                    saved_dp_subview_hidden.emplace_back(sub, sub.hidden);
                                    sub.hidden = YES;
                                }
                            }
                            if (!mc_stepper_snapshots.empty())
                            {
                                for (UIStepper* const& st : mc_steppers)
                                {
                                    saved_dp_subview_hidden.emplace_back(st, st.hidden);
                                    st.hidden = YES;
                                    if ([st.superview isKindOfClass:[NatuiStepperView class]])
                                    {
                                        NatuiStepperView* const sv = static_cast<NatuiStepperView*>(st.superview);
                                        sv.suppressFallbackDraw = YES;
                                        [sv setNeedsDisplay];
                                    }
                                }
                            }
                        }
                        apply_target_scale();
                        [host.layer renderInContext:cg];
                        for (const auto& entry : saved_dp_subview_hidden)
                        {
                            entry.first.hidden = entry.second;
                        }
                        for (const auto& entry : saved_mc_slider_hidden)
                        {
                            entry.first.hidden = entry.second;
                        }
                        if (!mc_stepper_snapshots.empty())
                        {
                            for (UIStepper* const& st : mc_steppers)
                            {
                                if ([st.superview isKindOfClass:[NatuiStepperView class]])
                                {
                                    NatuiStepperView* const sv = static_cast<NatuiStepperView*>(st.superview);
                                    sv.suppressFallbackDraw = NO;
                                    [sv setNeedsDisplay];
                                }
                            }
                        }
#else
                        update_subpixel_text_field_borders(host, host, fmt.scale);
                        std::vector<std::pair<UIView*, BOOL>> saved_ios_sw_subview_hidden;
                        std::vector<std::pair<CALayer*, BOOL>> saved_ios_border_layer_hidden;
                        if (@available(iOS 26.0, *))
                        {
                            for (NatuiBorderLayer* const& bl : ios_border_layers)
                            {
                                saved_ios_border_layer_hidden.emplace_back(bl, bl.hidden);
                                bl.hidden = YES;
                            }
                            for (UISwitch* const& sw : ios_switches)
                            {
                                saved_ios_sw_subview_hidden.emplace_back(sw, sw.hidden);
                                sw.hidden = YES;
                            }
                            for (UIStepper* const& st : ios_steppers)
                            {
                                saved_ios_sw_subview_hidden.emplace_back(st, st.hidden);
                                st.hidden = YES;
                            }
                            for (NatuiTextField* const& tf : ios_grad_tfs)
                            {
                                saved_ios_sw_subview_hidden.emplace_back(tf, tf.hidden);
                                tf.hidden = YES;
                            }
                            for (UIView* const& mv : ios_masked_views)
                            {
                                saved_ios_sw_subview_hidden.emplace_back(mv, mv.hidden);
                                mv.hidden = YES;
                            }
                            for (NatuiShapeView* const& sv : ios_ellipse_shapes)
                            {
                                saved_ios_sw_subview_hidden.emplace_back(sv, sv.hidden);
                                sv.hidden = YES;
                            }
                            if (!ios_shadow_frames.empty())
                            {
                                UIGraphicsImageRendererFormat* const ffmt =
                                    [UIGraphicsImageRendererFormat defaultFormat];
                                ffmt.scale = fmt.scale;
                                ffmt.opaque = NO;
                                ffmt.preferredRange = UIGraphicsImageRendererFormatRangeStandard;
                                for (UIView* const& fv : ios_shadow_frames)
                                {
                                    UIColor* const prev_bg = fv.backgroundColor;
                                    const CGFloat prev_bw = fv.layer.borderWidth;
                                    const float prev_so = fv.layer.shadowOpacity;
                                    fv.backgroundColor = [UIColor clearColor];
                                    fv.layer.borderWidth = 0.0;
                                    fv.layer.shadowOpacity = 0.0F;
                                    UIGraphicsImageRenderer* const fr =
                                        [[UIGraphicsImageRenderer alloc] initWithSize:fv.bounds.size format:ffmt];
                                    UIImage* const fimg =
                                        [fr imageWithActions:^(UIGraphicsImageRendererContext* fctx) {
                                            CGContextRef const fcg = fctx.CGContext;
                                            CGContextSetAllowsFontSmoothing(fcg, false);
                                            CGContextSetShouldSmoothFonts(fcg, false);
                                            CGContextSetShouldAntialias(fcg, true);
                                            [fv.layer renderInContext:fcg];
                                        }];
                                    fv.backgroundColor = prev_bg;
                                    fv.layer.borderWidth = prev_bw;
                                    fv.layer.shadowOpacity = prev_so;
                                    ios_frame_child_imgs.emplace_back(fv, fimg);
                                    saved_ios_sw_subview_hidden.emplace_back(fv, fv.hidden);
                                    fv.hidden = YES;
                                }
                            }
                            std::vector<UISwitch*> sw_views;
                            collect_visible_switches(host, sw_views);
                            for (UISwitch* const& sw : sw_views)
                            {
                                for (UIView* sub in sw.subviews)
                                {
                                    saved_ios_sw_subview_hidden.emplace_back(sub, sub.hidden);
                                    sub.hidden = YES;
                                }
                            }
                            if (!mc_stepper_snapshots.empty())
                            {
                                for (UIStepper* const& st : mc_steppers)
                                {
                                    saved_ios_sw_subview_hidden.emplace_back(st, st.hidden);
                                    st.hidden = YES;
                                }
                            }
                            if (!ios_sbs.empty())
                            {
                                for (UISearchBar* const& sb : ios_sbs)
                                {
                                    saved_ios_sw_subview_hidden.emplace_back(sb, sb.hidden);
                                    sb.hidden = YES;
                                }
                            }
                        }
                        [host.layer renderInContext:cg];
                        for (const auto& entry : saved_ios_border_layer_hidden)
                        {
                            entry.first.hidden = entry.second;
                        }
                        for (const auto& entry : saved_ios_sw_subview_hidden)
                        {
                            entry.first.hidden = entry.second;
                        }
                        for (const auto& entry : saved_ios_slider_hidden)
                        {
                            entry.first.hidden = entry.second;
                        }
#endif
                        for (const auto& st : saved_images)
                        {
                            if (st.temp_layer != nil)
                            {
                                [st.temp_layer removeFromSuperlayer];
                            }
                            for (const auto& entry : st.hidden_sublayers)
                            {
                                entry.first.hidden = entry.second;
                            }
                            if (st.restore_contents)
                            {
                                st.view.layer.contents = st.saved_contents;
                            }
                            else
                            {
                                st.view.image = st.image;
                                st.view.contentMode = st.mode;
                            }
                            st.view.clipsToBounds = st.clips_to_bounds;
                        }
                        for (const auto& st : saved_labels)
                        {
                            if (st.temp_layer != nil)
                            {
                                [st.temp_layer removeFromSuperlayer];
                            }
                            st.label.layer.opacity = st.prev_opacity;
                        }
                        for (const auto& st : saved_indicator_dots)
                        {
                            if (st.temp_layer != nil)
                            {
                                [st.temp_layer removeFromSuperlayer];
                            }
                            st.orig_layer.opacity = st.prev_opacity;
                        }
                        for (const auto& st : saved_slider_tracks)
                        {
                            if (st.temp_layer != nil)
                            {
                                [st.temp_layer removeFromSuperlayer];
                            }
                            st.orig_layer.opacity = st.prev_opacity;
                        }
                        for (const auto& st : saved_slider_shadows)
                        {
                            if (st.temp_layer != nil)
                            {
                                [st.temp_layer removeFromSuperlayer];
                            }
                            for (const auto& clip_entry : st.saved_clips)
                            {
                                clip_entry.first.clipsToBounds = clip_entry.second;
                            }
                        }
                        for (const auto& st : saved_bgs)
                        {
                            if (st.temp_bg_layer != nil)
                            {
                                [st.temp_bg_layer removeFromSuperlayer];
                            }
                            st.view.backgroundColor = st.background_color;
                        }
                        for (const auto& st : saved_cont)
                        {
                            if (st.temp_layer != nil)
                            {
                                [st.temp_layer removeFromSuperlayer];
                            }
                            st.view.backgroundColor = st.prev_bg_color;
                            if (st.prev_bg_color == nil && st.prev_layer_bg != nullptr)
                            {
                                st.view.layer.backgroundColor = st.prev_layer_bg;
                            }
                            if (st.prev_layer_bg != nullptr)
                            {
                                CGColorRelease(st.prev_layer_bg);
                            }
                            st.view.layer.borderWidth = st.prev_border_width;
                            st.view.layer.cornerRadius = st.prev_corner_radius;
                            st.view.layer.masksToBounds = st.prev_masks_to_bounds;
                            if (st.restore_shadow_opacity)
                            {
                                st.view.layer.shadowOpacity = st.prev_shadow_opacity;
                            }
                        }
#if !TARGET_OS_MACCATALYST
                        if (@available(iOS 26.0, *))
                        {
                            std::vector<UISwitch*> switches;
                            collect_visible_switches(host, switches);
                            for (UISwitch* const& sw : switches)
                            {
                                if (std::find(ios_switches.begin(), ios_switches.end(), sw) != ios_switches.end())
                                {
                                    continue;
                                }
                                const CGRect clip = clip_rect_in_host(sw, host);
                                if (CGRectIsEmpty(clip))
                                {
                                    continue;
                                }
                                const CGRect r = [sw convertRect:sw.bounds toView:host];
                                const CGFloat inset = 2.0;
                                const CGFloat thumb_w = std::clamp<CGFloat>(r.size.width * (37.0 / 63.0), 24.0,
                                                                            std::max<CGFloat>(1.0, r.size.width - 4.0));
                                const CGFloat thumb_h = std::max<CGFloat>(1.0, r.size.height - 4.0);
                                const CGFloat thumb_x =
                                    sw.isOn ? (CGRectGetMaxX(r) - inset - thumb_w) : (CGRectGetMinX(r) + inset);
                                const CGRect thumb_rect =
                                    CGRectMake(thumb_x, CGRectGetMinY(r) + inset, thumb_w, thumb_h);
                                UIColor* const base_fill =
                                    sw.thumbTintColor != nil ? sw.thumbTintColor : [UIColor whiteColor];
                                CGFloat eff_alpha = sw.enabled ? 1.0 : 0.5;
                                for (UIView* anc = sw; anc != nil && anc != host; anc = anc.superview)
                                {
                                    eff_alpha *= anc.alpha;
                                }
                                UIColor* const off_underlay =
                                    dark_theme ? [UIColor colorWithRed:(235.0 / 255.0)
                                                                 green:(235.0 / 255.0)
                                                                  blue:(245.0 / 255.0)
                                                                 alpha:(70.0 / 235.0)]
                                               : [UIColor colorWithRed:(60.0 / 255.0)
                                                                 green:(60.0 / 255.0)
                                                                  blue:(67.0 / 255.0)
                                                                 alpha:(76.0 / 255.0)];
                                CGContextSaveGState(cg);
                                CGContextClipToRect(cg, clip);
                                const bool use_layer = (eff_alpha < 0.999);
                                if (use_layer)
                                {
                                    const CGRect layer_rect = CGRectIntersection(clip, CGRectInset(r, -2.0, -2.0));
                                    CGContextSetAlpha(cg, eff_alpha);
                                    CGContextBeginTransparencyLayerWithRect(cg, layer_rect, nullptr);
                                }
                                draw_continuous_capsule_fwidth(cg, r, off_underlay, fmt.scale);
                                if (sw.isOn)
                                {
                                    UIColor* const on_fill =
                                        sw.onTintColor != nil
                                            ? sw.onTintColor
                                            : (dark_theme ? [UIColor colorWithRed:(48.0 / 255.0)
                                                                            green:(209.0 / 255.0)
                                                                             blue:(88.0 / 255.0)
                                                                            alpha:1.0]
                                                          : [UIColor colorWithRed:(52.0 / 255.0)
                                                                            green:(199.0 / 255.0)
                                                                             blue:(89.0 / 255.0)
                                                                            alpha:1.0]);
                                    draw_continuous_capsule_fwidth(cg, r, on_fill, fmt.scale);
                                }
                                draw_continuous_capsule_fwidth(cg, thumb_rect, base_fill, fmt.scale);
                                if (use_layer)
                                {
                                    CGContextEndTransparencyLayer(cg);
                                }
                                CGContextRestoreGState(cg);
                            }

                            if (mc_stepper_snapshots.empty())
                            {
                                std::vector<UIStepper*> steppers;
                                collect_visible_steppers(host, steppers);
                                for (UIStepper* const& st : steppers)
                            {
                                if (std::find(ios_steppers.begin(), ios_steppers.end(), st) != ios_steppers.end())
                                {
                                    continue;
                                }
                                const CGRect clip = clip_rect_in_host(st, host);
                                if (CGRectIsEmpty(clip))
                                {
                                    continue;
                                }
                                const CGRect r = [st convertRect:st.bounds toView:host];
                                const CGFloat pill_w = std::min<CGFloat>(r.size.width, 94.0);
                                const CGFloat pill_h = std::min<CGFloat>(r.size.height, 32.0);
                                const CGFloat sc = fmt.scale;
                                const CGFloat pill_x = std::floor((CGRectGetMinX(r) + 0.5) * sc + 0.5) / sc;
                                const CGRect pill_rect = CGRectMake(pill_x, CGRectGetMidY(r) - pill_h * 0.5,
                                                                    std::max<CGFloat>(0.0, pill_w - 1.0), pill_h);
                                UIColor* const bg_col =
                                    dark_theme ? [UIColor colorWithRed:(235.0 / 255.0)
                                                                 green:(235.0 / 255.0)
                                                                  blue:(245.0 / 255.0)
                                                                 alpha:0.078]
                                               : [UIColor colorWithRed:(60.0 / 255.0)
                                                                 green:(60.0 / 255.0)
                                                                  blue:(67.0 / 255.0)
                                                                 alpha:0.087];
                                const bool can_dec = (st.value > st.minimumValue);
                                const bool can_inc = (st.value < st.maximumValue);
                                UIColor* const sym_on = dark_theme ? [UIColor whiteColor] : [UIColor blackColor];
                                UIColor* const sym_off =
                                    dark_theme ? [UIColor colorWithRed:(235.0 / 255.0)
                                                                 green:(235.0 / 255.0)
                                                                  blue:(245.0 / 255.0)
                                                                 alpha:0.298]
                                               : [UIColor colorWithRed:(60.0 / 255.0)
                                                                 green:(60.0 / 255.0)
                                                                  blue:(67.0 / 255.0)
                                                                 alpha:0.298];
                                UIColor* const div_col =
                                    dark_theme ? [UIColor colorWithRed:(235.0 / 255.0)
                                                                 green:(235.0 / 255.0)
                                                                  blue:(245.0 / 255.0)
                                                                 alpha:0.298]
                                               : [UIColor colorWithRed:(60.0 / 255.0)
                                                                 green:(60.0 / 255.0)
                                                                  blue:(67.0 / 255.0)
                                                                 alpha:0.298];
                                CGContextSaveGState(cg);
                                CGContextClipToRect(cg, clip);
                                draw_continuous_capsule_fwidth(cg, pill_rect, bg_col, fmt.scale);
                                const CGRect div_rect = CGRectMake(CGRectGetMidX(pill_rect) - 0.5,
                                                                   CGRectGetMinY(pill_rect) + 4.0, 1.0,
                                                                   std::max<CGFloat>(0.0, pill_h - 8.0));
                                draw_continuous_capsule_fwidth(cg, div_rect, div_col, fmt.scale);
                                const CGFloat width_ratio = pill_rect.size.width / 93.0;
                                const CGFloat cx_dec =
                                    CGRectGetMinX(pill_rect) + (can_dec ? 22.87 : 22.94) * width_ratio;
                                const CGFloat cx_inc = CGRectGetMinX(pill_rect) + 69.537 * width_ratio;
                                const CGFloat cy_en = CGRectGetMidY(pill_rect) + 0.125;
                                const CGFloat cy_dec = can_dec ? cy_en : (CGRectGetMidY(pill_rect) + 0.07);
                                const CGFloat dec_lw = can_dec ? 1.75 : 1.86;
                                const CGFloat dec_hl = can_dec ? 5.65 : 6.00;
                                CGContextSetLineCap(cg, kCGLineCapRound);
                                CGContextSetLineWidth(cg, dec_lw);
                                CGContextSetStrokeColorWithColor(cg, (can_dec ? sym_on : sym_off).CGColor);
                                CGContextMoveToPoint(cg, cx_dec - dec_hl, cy_dec);
                                CGContextAddLineToPoint(cg, cx_dec + dec_hl, cy_dec);
                                CGContextStrokePath(cg);
                                CGContextSetLineWidth(cg, 1.75);
                                CGContextSetStrokeColorWithColor(cg, (can_inc ? sym_on : sym_off).CGColor);
                                CGContextMoveToPoint(cg, cx_inc - 5.65, cy_en);
                                CGContextAddLineToPoint(cg, cx_inc + 5.65, cy_en);
                                CGContextMoveToPoint(cg, cx_inc, cy_en - 5.65);
                                CGContextAddLineToPoint(cg, cx_inc, cy_en + 5.65);
                                CGContextStrokePath(cg);
                                CGContextRestoreGState(cg);
                            }
                            }
                        }
#else
                        {
                            std::vector<UISwitch*> switches;
                            collect_visible_switches(host, switches);
                            for (UISwitch* const& sw : switches)
                            {
                                const CGRect clip = clip_rect_in_host(sw, host);
                                if (CGRectIsEmpty(clip))
                                {
                                    continue;
                                }
                                const CGRect r = [sw convertRect:sw.bounds toView:host];
                                CGContextSaveGState(cg);
                                CGContextClipToRect(cg, clip);
                                if (sw.backgroundColor != nil && CGColorGetAlpha(sw.backgroundColor.CGColor) > 0.01)
                                {
                                    CGContextSetFillColorWithColor(cg, sw.backgroundColor.CGColor);
                                    CGContextFillRect(cg, r);
                                }
                                else
                                {
                                    UIColor* base_bg = bg_resolved;
                                    for (UIView* anc = sw.superview; anc != nil; anc = anc.superview)
                                    {
                                        if (anc.backgroundColor != nil &&
                                            CGColorGetAlpha(anc.backgroundColor.CGColor) > 0.99)
                                        {
                                            base_bg = anc.backgroundColor;
                                            break;
                                        }
                                        if (anc == host)
                                        {
                                            break;
                                        }
                                    }
                                    draw_continuous_capsule_fwidth(cg, r, base_bg, fmt.scale);
                                }
                                UIColor* const off_underlay =
                                    dark_theme ? [UIColor colorWithWhite:1.0 alpha:(sw.enabled ? 0.25 : 0.125)]
                                               : [UIColor colorWithWhite:0.0
                                                                   alpha:(sw.enabled ? (66.0 / 255.0) : 0.128)];
                                draw_continuous_capsule_fwidth(cg, r, off_underlay, fmt.scale);
                                if (sw.isOn)
                                {
                                    UIColor* on_fill = nil;
                                    if (sw.onTintColor != nil)
                                    {
                                        on_fill =
                                            sw.enabled ? sw.onTintColor : [sw.onTintColor colorWithAlphaComponent:0.5];
                                    }
                                    else
                                    {
                                        const CGFloat a1 = dark_theme ? (sw.enabled ? 0.25 : 0.125)
                                                                      : (sw.enabled ? (66.0 / 255.0) : 0.128);
                                        const CGFloat a_tot = dark_theme ? (sw.enabled ? (169.0 / 255.0) : 0.33)
                                                                         : (sw.enabled ? (160.0 / 255.0) : 0.32);
                                        const CGFloat a2 = (a_tot - a1) / (1.0 - a1);
                                        on_fill = [UIColor colorWithWhite:(dark_theme ? 1.0 : 0.0) alpha:a2];
                                    }
                                    draw_continuous_capsule_fwidth(cg, r, on_fill, fmt.scale);
                                }
                                const CGFloat inset = 2.0;
                                const CGFloat thumb_w = std::clamp<CGFloat>(r.size.width * (37.0 / 63.0), 20.0,
                                                                            std::max<CGFloat>(1.0, r.size.width - 4.0));
                                const CGFloat thumb_h = std::max<CGFloat>(1.0, r.size.height - 4.0);
                                const CGFloat thumb_x =
                                    sw.isOn ? (CGRectGetMaxX(r) - inset - thumb_w) : (CGRectGetMinX(r) + inset);
                                const CGRect thumb_rect =
                                    CGRectMake(thumb_x, CGRectGetMinY(r) + inset, thumb_w, thumb_h);
                                UIColor* const base_thumb =
                                    sw.thumbTintColor != nil ? sw.thumbTintColor : [UIColor whiteColor];
                                UIColor* const thumb_fill =
                                    sw.enabled
                                        ? base_thumb
                                        : (dark_theme ? [base_thumb colorWithAlphaComponent:0.43] : base_thumb);
                                draw_continuous_capsule_fwidth(cg, thumb_rect, thumb_fill, fmt.scale);
                                CGContextRestoreGState(cg);
                            }

                            std::vector<UIDatePicker*> pickers;
                            collect_visible_date_pickers(host, pickers);
                            if (!pickers.empty())
                            {
                                NSDateFormatter* const date_fmt = [[NSDateFormatter alloc] init];
                                date_fmt.locale = [NSLocale currentLocale];
                                date_fmt.dateStyle = NSDateFormatterShortStyle;
                                date_fmt.timeStyle = NSDateFormatterNoStyle;
                                if (date_fmt.dateFormat != nil && ![date_fmt.dateFormat containsString:@"yyyy"] &&
                                    [date_fmt.dateFormat containsString:@"yy"])
                                {
                                    date_fmt.dateFormat =
                                        [date_fmt.dateFormat stringByReplacingOccurrencesOfString:@"yy"
                                                                                       withString:@"yyyy"];
                                }
                                NSDateFormatter* const time_fmt = [[NSDateFormatter alloc] init];
                                time_fmt.locale = [NSLocale currentLocale];
                                time_fmt.dateStyle = NSDateFormatterNoStyle;
                                time_fmt.timeStyle = NSDateFormatterShortStyle;
                                UIFont* const dp_font =
                                    [UIFont monospacedDigitSystemFontOfSize:17.0 weight:UIFontWeightRegular];
                                UIColor* const dp_col =
                                    dark_theme ? [UIColor colorWithRed:1.0 green:1.0 blue:1.0 alpha:0.85]
                                               : [UIColor colorWithRed:0.0 green:0.0 blue:0.0 alpha:0.85];
                                NSDictionary<NSAttributedStringKey, id>* const dp_attrs = @{
                                    NSFontAttributeName : dp_font,
                                    NSForegroundColorAttributeName : dp_col,
                                };
                                for (UIDatePicker* const& dp : pickers)
                                {
                                    const CGRect clip = clip_rect_in_host(dp, host);
                                    if (CGRectIsEmpty(clip))
                                    {
                                        continue;
                                    }
                                    const CGRect r = [dp convertRect:dp.bounds toView:host];
                                    const BOOL is_time = (dp.datePickerMode == UIDatePickerModeTime);
                                    NSString* const txt = is_time ? [time_fmt stringFromDate:dp.date]
                                                                  : [date_fmt stringFromDate:dp.date];
                                    if (txt == nil || txt.length == 0)
                                    {
                                        continue;
                                    }
                                    const CGSize tsz = [txt sizeWithAttributes:dp_attrs];
                                    const CGFloat ty = CGRectGetMinY(r) + (r.size.height - tsz.height) * 0.5 + 0.25;
                                    CGContextSaveGState(cg);
                                    CGContextClipToRect(cg, clip);
                                    if (is_time != NO)
                                    {
                                        CGFloat cur_x = CGRectGetMinX(r) + 0.77;
                                        NSUInteger seg_start = 0;
                                        const NSUInteger len = txt.length;
                                        for (NSUInteger idx = 0; idx < len; ++idx)
                                        {
                                            if ([txt characterAtIndex:idx] == u':')
                                            {
                                                if (idx > seg_start)
                                                {
                                                    NSString* const seg =
                                                        [txt substringWithRange:NSMakeRange(seg_start,
                                                                                            idx - seg_start)];
                                                    [seg drawAtPoint:CGPointMake(cur_x, ty) withAttributes:dp_attrs];
                                                    cur_x += [seg sizeWithAttributes:dp_attrs].width;
                                                }
                                                cur_x += 0.42;
                                                NSString* const sep = [txt substringWithRange:NSMakeRange(idx, 1)];
                                                [sep drawAtPoint:CGPointMake(cur_x, ty) withAttributes:dp_attrs];
                                                cur_x += [sep sizeWithAttributes:dp_attrs].width + 0.28;
                                                seg_start = idx + 1;
                                            }
                                        }
                                        if (seg_start < len)
                                        {
                                            NSString* const tail =
                                                [txt substringWithRange:NSMakeRange(seg_start, len - seg_start)];
                                            [tail drawAtPoint:CGPointMake(cur_x, ty) withAttributes:dp_attrs];
                                        }
                                    }
                                    else
                                    {
                                        CGFloat cur_x = CGRectGetMinX(r) + 0.73;
                                        NSUInteger seg_start = 0;
                                        int sep_count = 0;
                                        const NSUInteger len = txt.length;
                                        for (NSUInteger idx = 0; idx < len; ++idx)
                                        {
                                            const unichar ch = [txt characterAtIndex:idx];
                                            if (ch == u'.' || ch == u'/' || ch == u'-')
                                            {
                                                if (idx > seg_start)
                                                {
                                                    NSString* const seg =
                                                        [txt substringWithRange:NSMakeRange(seg_start,
                                                                                            idx - seg_start)];
                                                    [seg drawAtPoint:CGPointMake(cur_x, ty) withAttributes:dp_attrs];
                                                    cur_x += [seg sizeWithAttributes:dp_attrs].width;
                                                }
                                                cur_x += 0.35;
                                                NSString* const sep = [txt substringWithRange:NSMakeRange(idx, 1)];
                                                [sep drawAtPoint:CGPointMake(cur_x, ty) withAttributes:dp_attrs];
                                                const CGFloat post_sep = (sep_count == 0) ? 0.60 : 2.55;
                                                cur_x += [sep sizeWithAttributes:dp_attrs].width + post_sep;
                                                ++sep_count;
                                                seg_start = idx + 1;
                                            }
                                        }
                                        if (seg_start < len)
                                        {
                                            NSString* const tail =
                                                [txt substringWithRange:NSMakeRange(seg_start, len - seg_start)];
                                            [tail drawAtPoint:CGPointMake(cur_x, ty) withAttributes:dp_attrs];
                                        }
                                    }
                                    CGContextRestoreGState(cg);
                                }
                            }
                        }
                        if (!dark_theme)
                        {
                            std::vector<UIView*> sb_stack;
                            sb_stack.push_back(host);
                            while (!sb_stack.empty())
                            {
                                UIView* const v = sb_stack.back();
                                sb_stack.pop_back();
                                if (v == nil || v.hidden || v.alpha <= 0.01)
                                {
                                    continue;
                                }
                                if ([v isKindOfClass:[UISearchBar class]])
                                {
                                    UISearchBar* const sb = static_cast<UISearchBar*>(v);
                                    if (std::find(mc_search_bars.begin(), mc_search_bars.end(), sb) !=
                                        mc_search_bars.end())
                                    {
                                        continue;
                                    }
                                    const bool has_custom_bg =
                                        (sb.backgroundColor != nil &&
                                         CGColorGetAlpha(sb.backgroundColor.CGColor) >= 0.01) ||
                                        (sb.barTintColor != nil && CGColorGetAlpha(sb.barTintColor.CGColor) >= 0.01);
                                    UIView* const lv =
                                        (!has_custom_bg && sb.searchTextField != nil) ? sb.searchTextField.leftView
                                                                                      : nil;
                                    if (lv != nil && !lv.hidden && !CGRectIsEmpty(lv.bounds))
                                    {
                                        const CGRect clip = clip_rect_in_host(lv, host);
                                        if (!CGRectIsEmpty(clip))
                                        {
                                            const CGRect r = [lv convertRect:lv.bounds toView:host];
                                            if (std::abs(r.size.width - lv.bounds.size.width) <= 0.5 &&
                                                std::abs(r.size.height - lv.bounds.size.height) <= 0.5)
                                            {
                                                CGFloat eff_alpha = 1.0;
                                                for (UIView* anc = lv; anc != nil && anc != host; anc = anc.superview)
                                                {
                                                    eff_alpha *= anc.alpha;
                                                }
                                                const CGRect layer_rect =
                                                    CGRectIntersection(clip, CGRectInset(r, -2.0, -2.0));
                                                if (eff_alpha >= 0.01 && !CGRectIsEmpty(layer_rect))
                                                {
                                                    CGContextSaveGState(cg);
                                                    CGContextClipToRect(cg, clip);
                                                    CGContextSetAlpha(cg, 0.185 * eff_alpha);
                                                    CGContextBeginTransparencyLayerWithRect(cg, layer_rect, nullptr);
                                                    CGContextTranslateCTM(cg, r.origin.x, r.origin.y);
                                                    [lv.layer renderInContext:cg];
                                                    CGContextEndTransparencyLayer(cg);
                                                    CGContextRestoreGState(cg);
                                                }
                                            }
                                        }
                                    }
                                    continue;
                                }
                                for (UIView* sub in v.subviews)
                                {
                                    sb_stack.push_back(sub);
                                }
                            }
                        }
#endif
                        for (const auto& entry : mc_stepper_snapshots)
                        {
                            if (entry.image != nil && !CGRectIsEmpty(entry.clip))
                            {
                                CGContextSaveGState(cg);
                                CGContextClipToRect(cg, entry.clip);
                                if (entry.alpha < 0.999)
                                {
                                    CGContextSetAlpha(cg, entry.alpha);
                                }
                                [entry.image drawInRect:entry.frame];
                                CGContextRestoreGState(cg);
                            }
                        }
                        for (const auto& entry : web_snapshots)
                        {
                            if (entry.image != nil && !CGRectIsEmpty(entry.clip))
                            {
                                CGContextSaveGState(cg);
                                CGContextClipToRect(cg, entry.clip);
                                [entry.image drawInRect:entry.frame];
                                CGContextRestoreGState(cg);
                            }
                        }
                    };
                    const bool use_table_bar_bg =
                        eff_top_inset > 0.0 && !root.is_prop_set(core::prop_id::background) &&
                        !root.is_prop_set(core::prop_id::background_color) && !root.children().empty() &&
                        root.children().front()->kind() == core::control_kind::table_view;
#if TARGET_OS_MACCATALYST
                    if (eff_ui_scale < 0.999)
                    {
                        bool use_live_dvr = false;
                        bool skip_live_dvr = !webviews.empty() || use_table_bar_bg;
                        if (!skip_live_dvr)
                        {
                            std::vector<UIView*> dvr_stack;
                            dvr_stack.push_back(host);
                            while (!dvr_stack.empty())
                            {
                                UIView* const dv = dvr_stack.back();
                                dvr_stack.pop_back();
                                if (dv == nil || dv.hidden || dv.alpha <= 0.01)
                                {
                                    continue;
                                }
                                const bool is_control = [dv isKindOfClass:[UIControl class]];
                                const bool is_image_view = [dv isKindOfClass:[UIImageView class]];
                                const bool is_text_view = [dv isKindOfClass:[UITextView class]];
                                const bool has_bg_alpha =
                                    dv.backgroundColor != nil &&
                                    CGColorGetAlpha(dv.backgroundColor.CGColor) > 0.01;
                                const bool bg_matches_page =
                                    (dv.backgroundColor != nil && bg_resolved != nil &&
                                     CGColorEqualToColor(dv.backgroundColor.CGColor, bg_resolved.CGColor));
                                if (([dv isKindOfClass:[UISearchBar class]] && !has_bg_alpha) ||
                                    [dv isKindOfClass:[UIStepper class]] ||
                                    [dv isKindOfClass:[NatuiStepperView class]] ||
                                    [dv isKindOfClass:[UITableView class]] ||
                                    [dv isKindOfClass:[NatuiTableSectionView class]] ||
                                    [dv isKindOfClass:[UIActivityIndicatorView class]] ||
                                    (is_control && !static_cast<UIControl*>(dv).enabled &&
                                     ![dv isKindOfClass:[UIDatePicker class]] &&
                                     ![dv isKindOfClass:[UIButton class]]) ||
                                    (!dark_theme && dv.layer != nil && dv.layer.shadowOpacity > 0.01F) ||
                                    (dv != host && dv.layer != nil && dv.layer.cornerRadius > 0.01 &&
                                     has_bg_alpha && !bg_matches_page && !is_control && !is_image_view &&
                                     !is_text_view && dv.bounds.size.width >= 8.0 && dv.bounds.size.height >= 8.0) ||
                                    ([dv isKindOfClass:[UISlider class]] &&
                                     (dv.alpha < 0.999 || has_bg_alpha)))
                                {
                                    skip_live_dvr = true;
                                    break;
                                }
                                if ((dv.layer != nil && dv.layer.mask != nil) ||
                                    [dv isKindOfClass:[UIDatePicker class]] ||
                                    [dv isKindOfClass:[UITextField class]] ||
                                    ([dv isKindOfClass:[UIButton class]] && !static_cast<UIControl*>(dv).enabled) ||
                                    (is_image_view && static_cast<UIImageView*>(dv).image != nil) ||
                                    (dv != host && dv.alpha < 0.999 && !is_control && has_bg_alpha))
                                {
                                    use_live_dvr = true;
                                }
                                if (!is_control)
                                {
                                    for (UIView* sub in dv.subviews)
                                    {
                                        dvr_stack.push_back(sub);
                                    }
                                }
                            }
                        }
                        UIWindow* live_win = nil;
                        if (use_live_dvr && !skip_live_dvr && [UIApplication sharedApplication] != nil)
                        {
                            for (UIScene* sc in [UIApplication sharedApplication].connectedScenes)
                            {
                                if ([sc isKindOfClass:[UIWindowScene class]])
                                {
                                    UIWindowScene* const ws = static_cast<UIWindowScene*>(sc);
                                    live_win = ws.keyWindow != nil ? ws.keyWindow : ws.windows.firstObject;
                                    if (live_win != nil)
                                    {
                                        break;
                                    }
                                }
                            }
                        }
                        if (live_win != nil)
                        {
                            const UIUserInterfaceStyle target_style =
                                dark_theme ? UIUserInterfaceStyleDark : UIUserInterfaceStyleLight;
                            const UIUserInterfaceStyle prev_win_style = live_win.overrideUserInterfaceStyle;
                            BOOL has_prev_win_trait_style = NO;
                            UIUserInterfaceStyle prev_win_trait_style = UIUserInterfaceStyleUnspecified;
                            if (@available(macCatalyst 17.0, *))
                            {
                                has_prev_win_trait_style =
                                    [live_win.traitOverrides containsTrait:[UITraitUserInterfaceStyle class]];
                                if (has_prev_win_trait_style != NO)
                                {
                                    prev_win_trait_style = live_win.traitOverrides.userInterfaceStyle;
                                }
                                live_win.traitOverrides.userInterfaceStyle = target_style;
                                live_win.traitOverrides.displayScale = fmt.scale;
                            }
                            live_win.overrideUserInterfaceStyle = target_style;
                            apply_catalyst_ns_appearance(dark_theme);
                            apply_catalyst_view_ns_appearance(live_win, dark_theme);

                            UIView* const wrap = [[UIView alloc]
                                initWithFrame:CGRectMake(0.0, 0.0, static_cast<CGFloat>(logical_w),
                                                         static_cast<CGFloat>(full_logical_h))];
                            wrap.opaque = YES;
                            wrap.clipsToBounds = YES;
                            wrap.backgroundColor = bg_resolved;
                            wrap.overrideUserInterfaceStyle = target_style;
                            if (@available(macCatalyst 17.0, *))
                            {
                                wrap.traitOverrides.userInterfaceStyle = target_style;
                                wrap.traitOverrides.displayScale = fmt.scale;
                            }
                            if (use_table_bar_bg)
                            {
                                UIView* const bar_v = [[UIView alloc]
                                    initWithFrame:CGRectMake(0.0, 0.0, static_cast<CGFloat>(logical_w),
                                                             static_cast<CGFloat>(top_logical))];
                                bar_v.backgroundColor =
                                    [[UIColor systemBackgroundColor] resolvedColorWithTraitCollection:traits];
                                [wrap addSubview:bar_v];
                            }
                            const CGRect orig_host_frame = host.frame;
                            host.frame = CGRectMake(0.0, static_cast<CGFloat>(top_logical),
                                                    static_cast<CGFloat>(logical_w),
                                                    static_cast<CGFloat>(logical_h));
                            [wrap addSubview:host];
                            struct saved_dvr_text_field_state
                            {
                                NatuiTextField* tf{nil};
                                UITextBorderStyle prev_border_style{UITextBorderStyleNone};
                                BOOL prev_border_layer_hidden{NO};
                                UIView* prev_left_view{nil};
                                UITextFieldViewMode prev_left_mode{UITextFieldViewModeNever};
                                UIView* prev_right_view{nil};
                                UITextFieldViewMode prev_right_mode{UITextFieldViewModeNever};
                                CGFloat prev_corner_radius{0.0};
                                UIColor* prev_bg{nil};
                            };
                            struct saved_dvr_button_state
                            {
                                UIButton* btn{nil};
                                UIColor* prev_disabled_color{nil};
                            };
                            struct saved_dvr_search_bar_proxy
                            {
                                UISearchBar* orig_sb{nil};
                                UISearchBar* proxy_sb{nil};
                                CALayer* saved_mask{nil};
                                BOOL prev_hidden{NO};
                            };
                            struct saved_dvr_slider_proxy
                            {
                                UISlider* orig_sl{nil};
                                UISlider* proxy_sl{nil};
                                CALayer* saved_mask{nil};
                                BOOL prev_hidden{NO};
                            };
                            std::vector<saved_dvr_text_field_state> dvr_text_fields;
                            std::vector<saved_dvr_button_state> dvr_buttons;
                            std::vector<saved_dvr_search_bar_proxy> dvr_sb_proxies;
                            std::vector<saved_dvr_slider_proxy> dvr_slider_proxies;
                            {
                                std::vector<UIView*> tf_stack;
                                tf_stack.push_back(host);
                                while (!tf_stack.empty())
                                {
                                    UIView* const tv = tf_stack.back();
                                    tf_stack.pop_back();
                                    if (tv == nil || tv.hidden || tv.alpha <= 0.01)
                                    {
                                        continue;
                                    }
                                    if ([tv isKindOfClass:[UISlider class]])
                                    {
                                        UISlider* const sl = static_cast<UISlider*>(tv);
                                        if (sl.superview != nil && sl.bounds.size.width > 0.0 &&
                                            sl.bounds.size.height > 0.0)
                                        {
                                            UISlider* const px = [[UISlider alloc] initWithFrame:sl.frame];
                                            if (@available(macCatalyst 15.0, *))
                                            {
                                                px.preferredBehavioralStyle = UIBehavioralStylePad;
                                            }
                                            px.minimumValue = sl.minimumValue;
                                            px.maximumValue = sl.maximumValue;
                                            px.value = sl.value;
                                            px.enabled = sl.enabled;
                                            px.semanticContentAttribute = sl.semanticContentAttribute;
                                            px.tintAdjustmentMode = UIViewTintAdjustmentModeNormal;
                                            px.alpha = sl.alpha;
                                            px.clipsToBounds = sl.clipsToBounds;
                                            px.transform = sl.transform;
                                            if (sl.layer != nil && !CATransform3DIsIdentity(sl.layer.transform))
                                            {
                                                px.layer.transform = sl.layer.transform;
                                            }
                                            px.layer.cornerRadius = sl.layer.cornerRadius;
                                            px.layer.borderWidth = sl.layer.borderWidth;
                                            px.layer.borderColor = sl.layer.borderColor;
                                            if (sl.tintColor != nil)
                                            {
                                                px.tintColor = sl.tintColor;
                                            }
                                            if (sl.backgroundColor != nil &&
                                                CGColorGetAlpha(sl.backgroundColor.CGColor) > 0.001)
                                            {
                                                px.backgroundColor = sl.backgroundColor;
                                            }
                                            if ([sl isKindOfClass:[NatuiSlider class]])
                                            {
                                                NatuiSlider* const nsl = static_cast<NatuiSlider*>(sl);
                                                if (nsl.hasCustomMinTrack != NO && sl.minimumTrackTintColor != nil)
                                                {
                                                    px.minimumTrackTintColor = sl.minimumTrackTintColor;
                                                }
                                                if (nsl.hasCustomMaxTrack != NO && sl.maximumTrackTintColor != nil)
                                                {
                                                    px.maximumTrackTintColor = sl.maximumTrackTintColor;
                                                }
                                                if (nsl.natuiThumbColor != nil)
                                                {
                                                    px.thumbTintColor = nsl.natuiThumbColor;
                                                }
                                            }
                                            px.overrideUserInterfaceStyle = target_style;
                                            if (@available(macCatalyst 17.0, *))
                                            {
                                                px.traitOverrides.userInterfaceStyle = target_style;
                                                px.traitOverrides.displayScale = fmt.scale;
                                            }
                                            CALayer* const saved_mask = sl.layer.mask;
                                            if (saved_mask != nil)
                                            {
                                                sl.layer.mask = nil;
                                                px.layer.mask = saved_mask;
                                            }
                                            const BOOL prev_hidden = sl.hidden;
                                            [sl.superview insertSubview:px aboveSubview:sl];
                                            apply_catalyst_view_ns_appearance(px, dark_theme);
                                            sl.hidden = YES;
                                            dvr_slider_proxies.push_back(
                                                saved_dvr_slider_proxy{sl, px, saved_mask, prev_hidden});
                                        }
                                        continue;
                                    }
                                    if ([tv isKindOfClass:[NatuiTextField class]])
                                    {
                                        NatuiTextField* const tf = static_cast<NatuiTextField*>(tv);
                                        if (tf.natuiBorderLayer != nil && tf.enabled &&
                                            tf.borderStyle == UITextBorderStyleNone)
                                        {
                                            bool has_grad_sublayer = false;
                                            for (CALayer* sub in tf.layer.sublayers)
                                            {
                                                if ([sub isKindOfClass:[NatuiGradientLayer class]] ||
                                                    [sub isKindOfClass:[CAGradientLayer class]])
                                                {
                                                    has_grad_sublayer = true;
                                                    break;
                                                }
                                            }
                                            double r = 0.0;
                                            double g = 0.0;
                                            double b = 0.0;
                                            double a = 0.0;
                                            const bool has_solid_bg =
                                                !has_grad_sublayer &&
                                                extract_uicolor_rgba(tf.backgroundColor, traits, r, g, b, a) &&
                                                a > 0.99;
                                            const bool has_default_bg =
                                                has_solid_bg &&
                                                ((r < 0.01 && g < 0.01 && b < 0.01) ||
                                                 (r > 0.99 && g > 0.99 && b > 0.99));
                                            if (has_solid_bg)
                                            {
                                                dvr_text_fields.push_back(saved_dvr_text_field_state{
                                                    tf,
                                                    tf.borderStyle,
                                                    tf.natuiBorderLayer.hidden,
                                                    tf.leftView,
                                                    tf.leftViewMode,
                                                    tf.rightView,
                                                    tf.rightViewMode,
                                                    tf.layer.cornerRadius,
                                                    tf.backgroundColor,
                                                });
                                                tf.natuiBorderLayer.hidden = YES;
                                                tf.borderStyle = UITextBorderStyleRoundedRect;
                                                tf.leftView = nil;
                                                tf.leftViewMode = UITextFieldViewModeNever;
                                                tf.rightView = nil;
                                                tf.rightViewMode = UITextFieldViewModeNever;
                                                if (has_default_bg)
                                                {
                                                    if (!dark_theme)
                                                    {
                                                        tf.backgroundColor = [UIColor clearColor];
                                                        tf.layer.cornerRadius = 0.0;
                                                    }
                                                }
                                                else
                                                {
                                                    tf.layer.cornerRadius = 0.0;
                                                }
                                            }
                                        }
                                        continue;
                                    }
                                    if ([tv isKindOfClass:[UIButton class]])
                                    {
                                        UIButton* const btn = static_cast<UIButton*>(tv);
                                        if (btn.buttonType == UIButtonTypeSystem && !btn.enabled)
                                        {
                                            UIColor* const dis_col = [btn titleColorForState:UIControlStateDisabled];
                                            double r = 0.0;
                                            double g = 0.0;
                                            double b = 0.0;
                                            double a = 0.0;
                                            const bool is_default_mc_dis =
                                                dis_col != nil && extract_uicolor_rgba(dis_col, traits, r, g, b, a) &&
                                                std::abs(r - g) < 0.01 && std::abs(g - b) < 0.01 &&
                                                ((std::abs(r - (142.0 / 255.0)) < 0.01 &&
                                                  std::abs(a - 0.348) < 0.01) ||
                                                 (std::abs(r - (135.0 / 255.0)) < 0.01 &&
                                                  std::abs(a - 0.449) < 0.01));
                                            if (is_default_mc_dis)
                                            {
                                                dvr_buttons.push_back(saved_dvr_button_state{btn, dis_col});
                                                [btn setTitleColor:nil forState:UIControlStateDisabled];
                                            }
                                        }
                                        continue;
                                    }
                                    if ([tv isKindOfClass:[UISearchBar class]])
                                    {
                                        UISearchBar* const sb = static_cast<UISearchBar*>(tv);
                                        if (sb.backgroundColor != nil &&
                                            CGColorGetAlpha(sb.backgroundColor.CGColor) > 0.01 &&
                                            sb.superview != nil)
                                        {
                                            UISearchBar* const px = [[UISearchBar alloc] initWithFrame:sb.frame];
                                            px.barStyle = UIBarStyleDefault;
                                            px.searchBarStyle = UISearchBarStyleDefault;
                                            px.insetsLayoutMarginsFromSafeArea = NO;
                                            px.backgroundImage = nil;
                                            px.barTintColor = sb.backgroundColor;
                                            px.overrideUserInterfaceStyle = target_style;
                                            if (@available(macCatalyst 17.0, *))
                                            {
                                                px.traitOverrides.userInterfaceStyle = target_style;
                                                px.traitOverrides.displayScale = fmt.scale;
                                            }
                                            px.semanticContentAttribute = sb.semanticContentAttribute;
                                            px.alpha = sb.alpha;
                                            if (sb.searchTextField == nil ||
                                                sb.searchTextField.attributedPlaceholder == nil)
                                            {
                                                if (sb.placeholder != nil && sb.placeholder.length > 0U)
                                                {
                                                    px.placeholder = sb.placeholder;
                                                }
                                            }
                                            if (sb.searchTextField != nil && px.searchTextField != nil)
                                            {
                                                px.searchTextField.font = sb.searchTextField.font;
                                                px.searchTextField.textAlignment = sb.searchTextField.textAlignment;
                                                px.searchTextField.enabled = sb.searchTextField.enabled;
                                                if (sb.searchTextField.attributedPlaceholder != nil)
                                                {
                                                    px.searchTextField.attributedPlaceholder =
                                                        sb.searchTextField.attributedPlaceholder;
                                                }
                                                if (sb.searchTextField.textColor != nil)
                                                {
                                                    px.searchTextField.textColor = sb.searchTextField.textColor;
                                                }
                                            }
                                            if (sb.text != nil && sb.text.length > 0U)
                                            {
                                                px.text = sb.text;
                                            }
                                            px.showsCancelButton = sb.showsCancelButton;
                                            if (sb.tintColor != nil)
                                            {
                                                px.tintColor = sb.tintColor;
                                            }
                                            CALayer* const saved_mask = sb.layer.mask;
                                            if (saved_mask != nil)
                                            {
                                                sb.layer.mask = nil;
                                                px.layer.mask = saved_mask;
                                            }
                                            const BOOL prev_hidden = sb.hidden;
                                            [sb.superview insertSubview:px aboveSubview:sb];
                                            sb.hidden = YES;
                                            dvr_sb_proxies.push_back(
                                                saved_dvr_search_bar_proxy{sb, px, saved_mask, prev_hidden});
                                        }
                                        continue;
                                    }
                                    for (UIView* sub in tv.subviews)
                                    {
                                        tf_stack.push_back(sub);
                                    }
                                }
                            }
                            UIView* const snap_container =
                                (live_win.rootViewController != nil) ? live_win.rootViewController.view : live_win;
                            [snap_container addSubview:wrap];
                            apply_catalyst_view_ns_appearance(wrap, dark_theme);
                            for (int settle = 0; settle < 3; ++settle)
                            {
                                (void)CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.02, false);
                            }
                            [live_win layoutIfNeeded];
                            [CATransaction flush];
                            const CGSize full_sz =
                                CGSizeMake(static_cast<CGFloat>(logical_w), static_cast<CGFloat>(full_logical_h));
                            UIGraphicsImageRenderer* const host_renderer =
                                [[UIGraphicsImageRenderer alloc] initWithSize:full_sz format:fmt];
                            const CGRect dst = CGRectMake(0.0, 0.0, static_cast<CGFloat>(viewport.width),
                                                          static_cast<CGFloat>(viewport.height));
                            (void)[host_renderer imageWithActions:^(UIGraphicsImageRendererContext* wctx) {
                                (void)wctx;
                                (void)[wrap drawViewHierarchyInRect:wrap.bounds afterScreenUpdates:YES];
                            }];
                            (void)CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.02, false);
                            [CATransaction flush];
                            for (const auto& sp : dvr_sb_proxies)
                            {
                                if (sp.orig_sb != nil && sp.proxy_sb != nil &&
                                    sp.orig_sb.searchTextField != nil && sp.proxy_sb.searchTextField != nil)
                                {
                                    sp.proxy_sb.searchTextField.frame = sp.orig_sb.searchTextField.frame;
                                }
                            }
                            [CATransaction flush];
                            frozen_activity_indicators frozen_cat_ai = freeze_activity_indicators(wrap);
                            UIImage* const live_full_img =
                                [host_renderer imageWithActions:^(UIGraphicsImageRendererContext* rctx) {
                                    (void)rctx;
                                    (void)[wrap drawViewHierarchyInRect:wrap.bounds afterScreenUpdates:YES];
                                }];
                            restore_activity_indicators(frozen_cat_ai);
                            for (const auto& sp : dvr_slider_proxies)
                            {
                                if (sp.proxy_sl != nil)
                                {
                                    if (sp.saved_mask != nil)
                                    {
                                        sp.proxy_sl.layer.mask = nil;
                                    }
                                    [sp.proxy_sl removeFromSuperview];
                                }
                                if (sp.orig_sl != nil)
                                {
                                    if (sp.saved_mask != nil)
                                    {
                                        sp.orig_sl.layer.mask = sp.saved_mask;
                                    }
                                    sp.orig_sl.hidden = sp.prev_hidden;
                                }
                            }
                            for (const auto& tf_st : dvr_text_fields)
                            {
                                if (tf_st.tf != nil)
                                {
                                    tf_st.tf.borderStyle = tf_st.prev_border_style;
                                    tf_st.tf.leftView = tf_st.prev_left_view;
                                    tf_st.tf.leftViewMode = tf_st.prev_left_mode;
                                    tf_st.tf.rightView = tf_st.prev_right_view;
                                    tf_st.tf.rightViewMode = tf_st.prev_right_mode;
                                    tf_st.tf.layer.cornerRadius = tf_st.prev_corner_radius;
                                    tf_st.tf.backgroundColor = tf_st.prev_bg;
                                    if (tf_st.tf.natuiBorderLayer != nil)
                                    {
                                        tf_st.tf.natuiBorderLayer.hidden = tf_st.prev_border_layer_hidden;
                                    }
                                }
                            }
                            for (const auto& btn_st : dvr_buttons)
                            {
                                if (btn_st.btn != nil)
                                {
                                    [btn_st.btn setTitleColor:btn_st.prev_disabled_color
                                                     forState:UIControlStateDisabled];
                                }
                            }
                            for (const auto& sp : dvr_sb_proxies)
                            {
                                if (sp.proxy_sb != nil)
                                {
                                    if (sp.saved_mask != nil)
                                    {
                                        sp.proxy_sb.layer.mask = nil;
                                    }
                                    [sp.proxy_sb removeFromSuperview];
                                }
                                if (sp.orig_sb != nil)
                                {
                                    if (sp.saved_mask != nil)
                                    {
                                        sp.orig_sb.layer.mask = sp.saved_mask;
                                    }
                                    sp.orig_sb.hidden = sp.prev_hidden;
                                }
                            }
                            UIImage* const live_img =
                                (live_full_img != nil)
                                    ? [renderer imageWithActions:^(UIGraphicsImageRendererContext* rctx) {
                                          CGContextRef const cg = rctx.CGContext;
                                          CGContextSetInterpolationQuality(cg, kCGInterpolationHigh);
                                          [live_full_img drawInRect:dst];
                                      }]
                                    : nil;
                            [host removeFromSuperview];
                            host.frame = orig_host_frame;
                            [wrap removeFromSuperview];
                            live_win.overrideUserInterfaceStyle = prev_win_style;
                            if (@available(macCatalyst 17.0, *))
                            {
                                if (has_prev_win_trait_style != NO)
                                {
                                    live_win.traitOverrides.userInterfaceStyle = prev_win_trait_style;
                                }
                                else
                                {
                                    [live_win.traitOverrides removeTrait:[UITraitUserInterfaceStyle class]];
                                }
                            }
                            [root_view removeFromSuperview];
                            if (live_img != nil)
                            {
                                NSData* const data = UIImagePNGRepresentation(live_img);
                                if (data != nil)
                                {
                                    ok = [data writeToFile:to_ns_string_checked(png_path) atomically:YES];
                                }
                            }
                            return;
                        }
                    }
                    UIImage* mc_host_img = nil;
                    if (eff_ui_scale < 0.999)
                    {
                        const CGSize full_sz =
                            CGSizeMake(static_cast<CGFloat>(logical_w), static_cast<CGFloat>(full_logical_h));
                        UIGraphicsImageRenderer* const host_renderer =
                            [[UIGraphicsImageRenderer alloc] initWithSize:full_sz format:fmt];
                        mc_host_img =
                            [host_renderer imageWithActions:^(UIGraphicsImageRendererContext* hrctx) {
                                CGContextRef const hcg = hrctx.CGContext;
                                CGContextSetFillColorWithColor(hcg, bg_resolved.CGColor);
                                CGContextFillRect(hcg, CGRectMake(0.0, 0.0, full_sz.width, full_sz.height));
                                if (use_table_bar_bg)
                                {
                                    UIColor* const bar_bg =
                                        [[UIColor systemBackgroundColor] resolvedColorWithTraitCollection:traits];
                                    CGContextSetFillColorWithColor(hcg, bar_bg.CGColor);
                                    CGContextFillRect(
                                        hcg, CGRectMake(0.0, 0.0, full_sz.width, static_cast<CGFloat>(top_logical)));
                                }
                                CGContextSaveGState(hcg);
                                CGContextTranslateCTM(hcg, 0.0, static_cast<CGFloat>(top_logical));
                                CGContextClipToRect(hcg, host.bounds);
                                draw_host_contents(hcg);
                                CGContextRestoreGState(hcg);
                            }];
                        if (@available(macCatalyst 26.0, *))
                        {
                            if ((!mc_sliders.empty() || !mc_search_bars.empty()) && mc_slider_win != nil &&
                                mc_host_img != nil)
                            {
                                const CGFloat sl_scale = fmt.scale;
                                const UIUserInterfaceStyle target_style =
                                    dark_theme ? UIUserInterfaceStyleDark : UIUserInterfaceStyleLight;
                                const UIUserInterfaceStyle prev_win_style = mc_slider_win.overrideUserInterfaceStyle;
                                const BOOL has_prev_win_trait_style =
                                    [mc_slider_win.traitOverrides containsTrait:[UITraitUserInterfaceStyle class]];
                                const UIUserInterfaceStyle prev_win_trait_style =
                                    has_prev_win_trait_style ? mc_slider_win.traitOverrides.userInterfaceStyle
                                                             : UIUserInterfaceStyleUnspecified;
                                mc_slider_win.overrideUserInterfaceStyle = target_style;
                                mc_slider_win.traitOverrides.userInterfaceStyle = target_style;
                                apply_catalyst_ns_appearance(dark_theme);
                                apply_catalyst_view_ns_appearance(mc_slider_win, dark_theme);

                                UIView* const snap_container =
                                    (mc_slider_win.rootViewController != nil) ? mc_slider_win.rootViewController.view
                                                                              : mc_slider_win;
                                constexpr CGFloat k_sl_pad_x = 26.0;
                                constexpr CGFloat k_sl_pad_top = 24.0;
                                constexpr CGFloat k_sl_pad_bottom = 28.0;

                                UIView* const wrap =
                                    [[UIView alloc] initWithFrame:CGRectMake(0.0, 0.0, full_sz.width, full_sz.height)];
                                wrap.opaque = YES;
                                wrap.clipsToBounds = YES;
                                wrap.backgroundColor = bg_resolved;
                                wrap.overrideUserInterfaceStyle = target_style;
                                wrap.traitOverrides.userInterfaceStyle = target_style;
                                wrap.traitOverrides.displayScale = sl_scale;

                                UIImageView* const bg_iv = [[UIImageView alloc] initWithFrame:wrap.bounds];
                                bg_iv.contentMode = UIViewContentModeScaleToFill;
                                bg_iv.image = mc_host_img;
                                [wrap addSubview:bg_iv];

                                std::vector<CGRect> overlay_clip_rects;
                                std::vector<std::pair<UISearchBar*, UISearchBar*>> mc_sb_proxy_pairs;
                                for (UISlider* const& sl : mc_sliders)
                                {
                                    const CGRect base_frame = [sl convertRect:sl.bounds toView:host];
                                    const CGRect expanded_host = CGRectMake(
                                        CGRectGetMinX(base_frame) - k_sl_pad_x,
                                        CGRectGetMinY(base_frame) - k_sl_pad_top,
                                        base_frame.size.width + (2.0 * k_sl_pad_x),
                                        base_frame.size.height + k_sl_pad_top + k_sl_pad_bottom);
                                    CGRect clip_host = expanded_host;
                                    if (sl.clipsToBounds)
                                    {
                                        clip_host = CGRectIntersection(clip_host, base_frame);
                                    }
                                    for (UIView* anc = sl.superview; anc != nil && anc != host; anc = anc.superview)
                                    {
                                        if (anc.clipsToBounds)
                                        {
                                            clip_host =
                                                CGRectIntersection(clip_host, [anc convertRect:anc.bounds toView:host]);
                                        }
                                    }
                                    clip_host = CGRectIntersection(clip_host, host.bounds);
                                    if (CGRectIsEmpty(clip_host))
                                    {
                                        continue;
                                    }
                                    CGFloat eff_alpha = 1.0;
                                    for (UIView* anc = sl; anc != nil && anc != host; anc = anc.superview)
                                    {
                                        eff_alpha *= anc.alpha;
                                    }
                                    if (eff_alpha <= 0.01)
                                    {
                                        continue;
                                    }
                                    const CGRect clip_win =
                                        CGRectOffset(clip_host, 0.0, static_cast<CGFloat>(top_logical));
                                    overlay_clip_rects.push_back(clip_win);
                                    const bool has_tight_clip =
                                        !CGRectEqualToRect(clip_host, CGRectIntersection(expanded_host, host.bounds));

                                    UISlider* const px = [[UISlider alloc] initWithFrame:CGRectZero];
                                    if (@available(macCatalyst 15.0, *))
                                    {
                                        px.preferredBehavioralStyle = UIBehavioralStylePad;
                                    }
                                    px.minimumValue = sl.minimumValue;
                                    px.maximumValue = sl.maximumValue;
                                    px.value = sl.value;
                                    px.enabled = sl.enabled;
                                    px.semanticContentAttribute = sl.semanticContentAttribute;
                                    px.tintAdjustmentMode = UIViewTintAdjustmentModeNormal;
                                    if (sl.tintColor != nil)
                                    {
                                        px.tintColor = sl.tintColor;
                                    }
                                    if (sl.backgroundColor != nil &&
                                        CGColorGetAlpha(sl.backgroundColor.CGColor) > 0.001)
                                    {
                                        px.backgroundColor = sl.backgroundColor;
                                    }
                                    if ([sl isKindOfClass:[NatuiSlider class]])
                                    {
                                        NatuiSlider* const nsl = static_cast<NatuiSlider*>(sl);
                                        if (nsl.hasCustomMinTrack != NO && sl.minimumTrackTintColor != nil)
                                        {
                                            px.minimumTrackTintColor = sl.minimumTrackTintColor;
                                        }
                                        if (nsl.hasCustomMaxTrack != NO && sl.maximumTrackTintColor != nil)
                                        {
                                            px.maximumTrackTintColor = sl.maximumTrackTintColor;
                                        }
                                        if (nsl.natuiThumbColor != nil)
                                        {
                                            px.thumbTintColor = nsl.natuiThumbColor;
                                        }
                                    }
                                    px.alpha = eff_alpha;
                                    px.overrideUserInterfaceStyle = target_style;
                                    px.traitOverrides.userInterfaceStyle = target_style;
                                    px.traitOverrides.displayScale = sl_scale;
                                    if (has_tight_clip)
                                    {
                                        UIView* const clip_v = [[UIView alloc] initWithFrame:clip_win];
                                        clip_v.opaque = NO;
                                        clip_v.backgroundColor = [UIColor clearColor];
                                        clip_v.clipsToBounds = YES;
                                        px.frame = CGRectMake(base_frame.origin.x - clip_host.origin.x,
                                                              base_frame.origin.y - clip_host.origin.y,
                                                              base_frame.size.width, base_frame.size.height);
                                        [clip_v addSubview:px];
                                        [wrap addSubview:clip_v];
                                    }
                                    else
                                    {
                                        px.frame = CGRectMake(base_frame.origin.x,
                                                              static_cast<CGFloat>(top_logical) + base_frame.origin.y,
                                                              base_frame.size.width, base_frame.size.height);
                                        [wrap addSubview:px];
                                    }
                                    apply_catalyst_view_ns_appearance(px, dark_theme);
                                }

                                constexpr CGFloat k_mc_sb_pad = 4.0;
                                for (UISearchBar* const& sb : mc_search_bars)
                                {
                                    const CGRect base_frame = [sb convertRect:sb.bounds toView:host];
                                    const CGRect expanded_host = CGRectInset(base_frame, -k_mc_sb_pad, -k_mc_sb_pad);
                                    CGRect clip_host = expanded_host;
                                    if (sb.clipsToBounds)
                                    {
                                        clip_host = CGRectIntersection(clip_host, base_frame);
                                    }
                                    for (UIView* anc = sb.superview; anc != nil && anc != host; anc = anc.superview)
                                    {
                                        if (anc.clipsToBounds)
                                        {
                                            clip_host =
                                                CGRectIntersection(clip_host, [anc convertRect:anc.bounds toView:host]);
                                        }
                                    }
                                    clip_host = CGRectIntersection(clip_host, host.bounds);
                                    if (CGRectIsEmpty(clip_host))
                                    {
                                        continue;
                                    }
                                    CGFloat eff_alpha = 1.0;
                                    for (UIView* anc = sb; anc != nil && anc != host; anc = anc.superview)
                                    {
                                        eff_alpha *= anc.alpha;
                                    }
                                    if (eff_alpha <= 0.01)
                                    {
                                        continue;
                                    }
                                    const CGRect clip_win =
                                        CGRectOffset(clip_host, 0.0, static_cast<CGFloat>(top_logical));
                                    overlay_clip_rects.push_back(clip_win);
                                    const bool has_tight_clip =
                                        !CGRectEqualToRect(clip_host, CGRectIntersection(expanded_host, host.bounds));

                                    UISearchBar* const px = [[UISearchBar alloc]
                                        initWithFrame:CGRectMake(0.0, 0.0, base_frame.size.width,
                                                                 base_frame.size.height)];
                                    px.barStyle = dark_theme ? UIBarStyleDefault : sb.barStyle;
                                    px.searchBarStyle = UISearchBarStyleDefault;
                                    px.semanticContentAttribute = sb.semanticContentAttribute;
                                    if (sb.searchTextField == nil || sb.searchTextField.attributedPlaceholder == nil)
                                    {
                                        px.placeholder = sb.placeholder;
                                    }
                                    if (sb.searchTextField != nil && px.searchTextField != nil)
                                    {
                                        px.searchTextField.font = sb.searchTextField.font;
                                        px.searchTextField.textAlignment = sb.searchTextField.textAlignment;
                                        px.searchTextField.enabled = sb.searchTextField.enabled;
                                        if (sb.searchTextField.attributedPlaceholder != nil)
                                        {
                                            px.searchTextField.attributedPlaceholder =
                                                sb.searchTextField.attributedPlaceholder;
                                        }
                                        if (sb.searchTextField.textColor != nil)
                                        {
                                            px.searchTextField.textColor = sb.searchTextField.textColor;
                                        }
                                    }
                                    px.text = sb.text;
                                    px.showsCancelButton = sb.showsCancelButton;
                                    if (sb.tintColor != nil)
                                    {
                                        px.tintColor = sb.tintColor;
                                    }
                                    px.alpha = eff_alpha;
                                    px.overrideUserInterfaceStyle = target_style;
                                    px.traitOverrides.userInterfaceStyle = target_style;
                                    px.traitOverrides.displayScale = sl_scale;
                                    if (has_tight_clip)
                                    {
                                        UIView* const clip_v = [[UIView alloc] initWithFrame:clip_win];
                                        clip_v.opaque = NO;
                                        clip_v.backgroundColor = [UIColor clearColor];
                                        clip_v.clipsToBounds = YES;
                                        px.frame = CGRectMake(base_frame.origin.x - clip_host.origin.x,
                                                              base_frame.origin.y - clip_host.origin.y,
                                                              base_frame.size.width, base_frame.size.height);
                                        [clip_v addSubview:px];
                                        [wrap addSubview:clip_v];
                                    }
                                    else
                                    {
                                        px.frame = CGRectMake(base_frame.origin.x,
                                                              static_cast<CGFloat>(top_logical) + base_frame.origin.y,
                                                              base_frame.size.width, base_frame.size.height);
                                        [wrap addSubview:px];
                                    }
                                    apply_catalyst_view_ns_appearance(px, dark_theme);
                                    mc_sb_proxy_pairs.emplace_back(sb, px);
                                }

                                if (!overlay_clip_rects.empty())
                                {
                                    [snap_container addSubview:wrap];
                                    for (int settle = 0; settle < 3; ++settle)
                                    {
                                        (void)CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.02, false);
                                    }
                                    [mc_slider_win layoutIfNeeded];
                                    [CATransaction flush];
                                    (void)[host_renderer imageWithActions:^(UIGraphicsImageRendererContext* wctx) {
                                        (void)wctx;
                                        (void)[wrap drawViewHierarchyInRect:wrap.bounds afterScreenUpdates:YES];
                                    }];
                                    (void)CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.02, false);
                                    [CATransaction flush];
                                    for (const auto& pair : mc_sb_proxy_pairs)
                                    {
                                        UISearchBar* const sb = pair.first;
                                        UISearchBar* const px = pair.second;
                                        if (sb.searchTextField != nil && px.searchTextField != nil)
                                        {
                                            px.searchTextField.frame = sb.searchTextField.frame;
                                            UIColor* const clear_col =
                                                dark_theme ? [UIColor colorWithRed:(224.0 / 255.0)
                                                                             green:(224.0 / 255.0)
                                                                              blue:(224.0 / 255.0)
                                                                             alpha:1.0]
                                                           : [UIColor colorWithRed:(37.0 / 255.0)
                                                                             green:(37.0 / 255.0)
                                                                              blue:(37.0 / 255.0)
                                                                             alpha:1.0];
                                            std::vector<UIView*> cb_stack;
                                            cb_stack.push_back(px.searchTextField);
                                            while (!cb_stack.empty())
                                            {
                                                UIView* const cur = cb_stack.back();
                                                cb_stack.pop_back();
                                                for (UIView* sub in cur.subviews)
                                                {
                                                    if ([sub isKindOfClass:[UIButton class]])
                                                    {
                                                        UIButton* const cb = static_cast<UIButton*>(sub);
                                                        UIImage* const cb_img =
                                                            [cb imageForState:UIControlStateNormal];
                                                        if (cb.hidden == NO && cb.alpha > 0.01 && cb_img != nil &&
                                                            cb.superview != nil && px.superview != nil)
                                                        {
                                                            UIView* const geom_v =
                                                                (cb.imageView != nil &&
                                                                 cb.imageView.superview != nil &&
                                                                 !CGRectIsEmpty(cb.imageView.frame))
                                                                    ? static_cast<UIView*>(cb.imageView)
                                                                    : static_cast<UIView*>(cb);
                                                            const CGRect cb_in_parent =
                                                                [geom_v.superview convertRect:geom_v.frame
                                                                                       toView:px.superview];
                                                            if (!CGRectIsEmpty(cb_in_parent))
                                                            {
                                                                cb.hidden = YES;
                                                                UIImageView* const cb_ov = [[UIImageView alloc]
                                                                    initWithImage:
                                                                        [cb_img
                                                                            imageWithRenderingMode:
                                                                                UIImageRenderingModeAlwaysTemplate]];
                                                                cb_ov.tintColor = clear_col;
                                                                cb_ov.alpha = px.alpha;
                                                                cb_ov.contentMode = UIViewContentModeScaleAspectFit;
                                                                cb_ov.frame = cb_in_parent;
                                                                [px.superview insertSubview:cb_ov aboveSubview:px];
                                                            }
                                                        }
                                                    }
                                                    cb_stack.push_back(sub);
                                                }
                                            }
                                        }
                                    }
                                    [CATransaction flush];
                                    UIImage* const wrap_img =
                                        [host_renderer imageWithActions:^(UIGraphicsImageRendererContext* wctx) {
                                            (void)wctx;
                                            (void)[wrap drawViewHierarchyInRect:wrap.bounds afterScreenUpdates:YES];
                                        }];
                                    [wrap removeFromSuperview];
                                    if (wrap_img != nil)
                                    {
                                        UIImage* const base_img = mc_host_img;
                                        mc_host_img =
                                            [host_renderer imageWithActions:^(UIGraphicsImageRendererContext* cctx) {
                                                CGContextRef const ccg = cctx.CGContext;
                                                [base_img drawInRect:wrap.bounds];
                                                for (const CGRect& clip_win : overlay_clip_rects)
                                                {
                                                    CGContextSaveGState(ccg);
                                                    CGContextClipToRect(ccg, clip_win);
                                                    [wrap_img drawInRect:wrap.bounds];
                                                    CGContextRestoreGState(ccg);
                                                }
                                            }];
                                    }
                                }
                                mc_slider_win.overrideUserInterfaceStyle = prev_win_style;
                                if (has_prev_win_trait_style != NO)
                                {
                                    mc_slider_win.traitOverrides.userInterfaceStyle = prev_win_trait_style;
                                }
                                else
                                {
                                    [mc_slider_win.traitOverrides removeTrait:[UITraitUserInterfaceStyle class]];
                                }
                            }
                        }
                    }
#endif
#if !TARGET_OS_MACCATALYST
                    if (ios_overlays.empty() && webviews.empty() && !use_table_bar_bg &&
                        std::abs(eff_ui_scale - 1.0) < 1e-3 && [UIApplication sharedApplication] != nil)
                    {
                        bool has_custom_bg_sb = false;
                        bool has_disabled_btn = false;
                        bool has_text_or_date = false;
                        bool skip_ios_live_dvr = false;
                        std::vector<UIView*> dvr_stack;
                        dvr_stack.push_back(host);
                        while (!dvr_stack.empty())
                        {
                            UIView* const dv = dvr_stack.back();
                            dvr_stack.pop_back();
                            if (dv == nil || dv.hidden || dv.alpha <= 0.01)
                            {
                                continue;
                            }
                            const bool is_control = [dv isKindOfClass:[UIControl class]];
                            const bool is_sb = [dv isKindOfClass:[UISearchBar class]];
                            const bool sb_has_custom_bg =
                                is_sb && dv.backgroundColor != nil &&
                                CGColorGetAlpha(dv.backgroundColor.CGColor) > 0.01;
                            if ((is_sb && !sb_has_custom_bg) ||
                                [dv isKindOfClass:[UIStepper class]] ||
                                [dv isKindOfClass:[NatuiStepperView class]] ||
                                [dv isKindOfClass:[UITableView class]] ||
                                [dv isKindOfClass:[NatuiTableSectionView class]] ||
                                [dv isKindOfClass:[UIActivityIndicatorView class]] ||
                                [dv isKindOfClass:[UISlider class]] ||
                                [dv isKindOfClass:[UISwitch class]] ||
                                (is_control && !static_cast<UIControl*>(dv).enabled &&
                                 ![dv isKindOfClass:[UIButton class]]))
                            {
                                skip_ios_live_dvr = true;
                                break;
                            }
                            if (sb_has_custom_bg)
                            {
                                has_custom_bg_sb = true;
                                continue;
                            }
                            if ([dv isKindOfClass:[UITextField class]] ||
                                [dv isKindOfClass:[UITextView class]] ||
                                [dv isKindOfClass:[UIDatePicker class]])
                            {
                                has_text_or_date = true;
                            }
                            if ([dv isKindOfClass:[UIButton class]] && !static_cast<UIControl*>(dv).enabled)
                            {
                                has_disabled_btn = true;
                            }
                            if (!is_control)
                            {
                                for (UIView* sub in dv.subviews)
                                {
                                    dvr_stack.push_back(sub);
                                }
                            }
                        }
                        const bool use_ios_live_dvr = has_custom_bg_sb || (has_disabled_btn && !has_text_or_date);
                        UIWindow* ios_live_win = nil;
                        if (use_ios_live_dvr && !skip_ios_live_dvr)
                        {
                            for (UIScene* sc in [UIApplication sharedApplication].connectedScenes)
                            {
                                if ([sc isKindOfClass:[UIWindowScene class]])
                                {
                                    UIWindowScene* const ws = static_cast<UIWindowScene*>(sc);
                                    ios_live_win = ws.keyWindow != nil ? ws.keyWindow : ws.windows.firstObject;
                                    if (ios_live_win != nil)
                                    {
                                        break;
                                    }
                                }
                            }
                        }
                        if (ios_live_win != nil)
                        {
                            const UIUserInterfaceStyle target_style =
                                dark_theme ? UIUserInterfaceStyleDark : UIUserInterfaceStyleLight;
                            const UIUserInterfaceStyle prev_win_style = ios_live_win.overrideUserInterfaceStyle;
                            BOOL has_prev_win_trait_style = NO;
                            UIUserInterfaceStyle prev_win_trait_style = UIUserInterfaceStyleUnspecified;
                            if (@available(iOS 17.0, *))
                            {
                                has_prev_win_trait_style =
                                    [ios_live_win.traitOverrides containsTrait:[UITraitUserInterfaceStyle class]];
                                if (has_prev_win_trait_style != NO)
                                {
                                    prev_win_trait_style = ios_live_win.traitOverrides.userInterfaceStyle;
                                }
                                ios_live_win.traitOverrides.userInterfaceStyle = target_style;
                                ios_live_win.traitOverrides.displayScale = fmt.scale;
                            }
                            ios_live_win.overrideUserInterfaceStyle = target_style;

                            UIView* const wrap = [[UIView alloc]
                                initWithFrame:CGRectMake(0.0, 0.0, static_cast<CGFloat>(viewport.width),
                                                         static_cast<CGFloat>(viewport.height))];
                            wrap.opaque = YES;
                            wrap.clipsToBounds = YES;
                            wrap.backgroundColor = bg_resolved;
                            wrap.overrideUserInterfaceStyle = target_style;
                            if (@available(iOS 17.0, *))
                            {
                                wrap.traitOverrides.userInterfaceStyle = target_style;
                                wrap.traitOverrides.displayScale = fmt.scale;
                            }
                            const CGRect orig_host_frame = host.frame;
                            host.frame = CGRectMake(0.0, static_cast<CGFloat>(eff_top_inset),
                                                    static_cast<CGFloat>(viewport.width),
                                                    orig_host_frame.size.height);
                            [wrap addSubview:host];
                            struct saved_ios_dvr_search_bar_proxy
                            {
                                UISearchBar* orig_sb{nil};
                                UISearchBar* proxy_sb{nil};
                                CALayer* saved_mask{nil};
                                BOOL prev_hidden{NO};
                            };
                            struct saved_ios_dvr_text_field_state
                            {
                                NatuiTextField* tf{nil};
                                UITextBorderStyle prev_border_style{UITextBorderStyleNone};
                                BOOL prev_border_layer_hidden{NO};
                                UIView* prev_left_view{nil};
                                UITextFieldViewMode prev_left_mode{UITextFieldViewModeNever};
                                UIView* prev_right_view{nil};
                                UITextFieldViewMode prev_right_mode{UITextFieldViewModeNever};
                                CGFloat prev_corner_radius{0.0};
                                UIColor* prev_bg{nil};
                            };
                            struct saved_ios_dvr_tf_placeholder
                            {
                                NatuiTextField* tf{nil};
                                NSAttributedString* prev_ap{nil};
                            };
                            struct saved_ios_dvr_ed_placeholder
                            {
                                UILabel* lbl{nil};
                                UIColor* prev_color{nil};
                            };
                            std::vector<saved_ios_dvr_search_bar_proxy> ios_dvr_sb_proxies;
                            std::vector<saved_ios_dvr_text_field_state> ios_dvr_text_fields;
                            std::vector<saved_ios_dvr_tf_placeholder> ios_dvr_tf_placeholders;
                            std::vector<saved_ios_dvr_ed_placeholder> ios_dvr_ed_placeholders;
                            const auto is_cpu_light_placeholder = [](UIColor* c) -> bool {
                                if (c == nil)
                                {
                                    return false;
                                }
                                CGFloat r = 0.0;
                                CGFloat g = 0.0;
                                CGFloat b = 0.0;
                                CGFloat a = 0.0;
                                return ([c getRed:&r green:&g blue:&b alpha:&a] != NO &&
                                        std::abs(r - (62.0 / 255.0)) < 0.002 &&
                                        std::abs(g - (62.0 / 255.0)) < 0.002 &&
                                        std::abs(b - (68.0 / 255.0)) < 0.002 && std::abs(a - 0.299) < 0.002);
                            };
                            UIColor* const native_ph_color =
                                (!dark_theme && has_custom_bg_sb) ? [UIColor placeholderTextColor] : nil;
                            if (has_custom_bg_sb)
                            {
                                std::vector<UIView*> sb_stack;
                                sb_stack.push_back(host);
                                while (!sb_stack.empty())
                                {
                                    UIView* const sv = sb_stack.back();
                                    sb_stack.pop_back();
                                    if (sv == nil || sv.hidden || sv.alpha <= 0.01)
                                    {
                                        continue;
                                    }
                                    if ([sv isKindOfClass:[NatuiEditor class]])
                                    {
                                        NatuiEditor* const ed = static_cast<NatuiEditor*>(sv);
                                        if (native_ph_color != nil && ed.placeholderLabel != nil &&
                                            is_cpu_light_placeholder(ed.placeholderLabel.textColor))
                                        {
                                            ios_dvr_ed_placeholders.push_back(saved_ios_dvr_ed_placeholder{
                                                ed.placeholderLabel, ed.placeholderLabel.textColor});
                                            ed.placeholderLabel.textColor = native_ph_color;
                                        }
                                        continue;
                                    }
                                    if ([sv isKindOfClass:[NatuiTextField class]])
                                    {
                                        NatuiTextField* const tf = static_cast<NatuiTextField*>(sv);
                                        if (native_ph_color != nil)
                                        {
                                            NSAttributedString* const ap = tf.attributedPlaceholder;
                                            if (ap != nil && ap.length > 0U)
                                            {
                                                id const fg = [ap attribute:NSForegroundColorAttributeName
                                                                    atIndex:0U
                                                             effectiveRange:nullptr];
                                                if ([fg isKindOfClass:[UIColor class]] &&
                                                    is_cpu_light_placeholder(static_cast<UIColor*>(fg)))
                                                {
                                                    ios_dvr_tf_placeholders.push_back(
                                                        saved_ios_dvr_tf_placeholder{tf, ap});
                                                    NSMutableAttributedString* const mut = [ap mutableCopy];
                                                    [mut addAttribute:NSForegroundColorAttributeName
                                                                value:native_ph_color
                                                                range:NSMakeRange(0U, mut.length)];
                                                    tf.attributedPlaceholder = mut;
                                                }
                                            }
                                        }
                                        if (tf.natuiBorderLayer != nil && tf.enabled &&
                                            tf.borderStyle == UITextBorderStyleNone &&
                                            tf.backgroundColor != nil &&
                                            CGColorGetAlpha(tf.backgroundColor.CGColor) > 0.99)
                                        {
                                            bool has_grad_sublayer = false;
                                            for (CALayer* sub in tf.layer.sublayers)
                                            {
                                                if ([sub isKindOfClass:[NatuiGradientLayer class]] ||
                                                    [sub isKindOfClass:[CAGradientLayer class]])
                                                {
                                                    has_grad_sublayer = true;
                                                    break;
                                                }
                                            }
                                            if (!has_grad_sublayer)
                                            {
                                                ios_dvr_text_fields.push_back(saved_ios_dvr_text_field_state{
                                                    tf,
                                                    tf.borderStyle,
                                                    tf.natuiBorderLayer.hidden,
                                                    tf.leftView,
                                                    tf.leftViewMode,
                                                    tf.rightView,
                                                    tf.rightViewMode,
                                                    tf.layer.cornerRadius,
                                                    tf.backgroundColor,
                                                });
                                                tf.natuiBorderLayer.hidden = YES;
                                                tf.borderStyle = UITextBorderStyleRoundedRect;
                                                tf.leftView = nil;
                                                tf.leftViewMode = UITextFieldViewModeNever;
                                                tf.rightView = nil;
                                                tf.rightViewMode = UITextFieldViewModeNever;
                                                tf.layer.cornerRadius = 0.0;
                                            }
                                        }
                                        continue;
                                    }
                                    if ([sv isKindOfClass:[UISearchBar class]])
                                    {
                                        UISearchBar* const sb = static_cast<UISearchBar*>(sv);
                                        if (sb.backgroundColor != nil &&
                                            CGColorGetAlpha(sb.backgroundColor.CGColor) > 0.01 &&
                                            sb.superview != nil)
                                        {
                                            UISearchBar* const px = [[UISearchBar alloc] initWithFrame:sb.frame];
                                            px.barStyle = UIBarStyleDefault;
                                            px.searchBarStyle = UISearchBarStyleDefault;
                                            px.insetsLayoutMarginsFromSafeArea = NO;
                                            px.backgroundImage = nil;
                                            px.barTintColor = sb.backgroundColor;
                                            px.overrideUserInterfaceStyle = target_style;
                                            if (@available(iOS 17.0, *))
                                            {
                                                px.traitOverrides.userInterfaceStyle = target_style;
                                                px.traitOverrides.displayScale = fmt.scale;
                                            }
                                            px.semanticContentAttribute = sb.semanticContentAttribute;
                                            px.alpha = sb.alpha;
                                            if (sb.searchTextField == nil ||
                                                sb.searchTextField.attributedPlaceholder == nil)
                                            {
                                                if (sb.placeholder != nil && sb.placeholder.length > 0U)
                                                {
                                                    px.placeholder = sb.placeholder;
                                                }
                                            }
                                            if (sb.searchTextField != nil && px.searchTextField != nil)
                                            {
                                                px.searchTextField.font = sb.searchTextField.font;
                                                px.searchTextField.textAlignment = sb.searchTextField.textAlignment;
                                                px.searchTextField.enabled = sb.searchTextField.enabled;
                                                if (sb.searchTextField.attributedPlaceholder != nil)
                                                {
                                                    px.searchTextField.attributedPlaceholder =
                                                        sb.searchTextField.attributedPlaceholder;
                                                }
                                                if (sb.searchTextField.textColor != nil)
                                                {
                                                    px.searchTextField.textColor = sb.searchTextField.textColor;
                                                }
                                            }
                                            if (sb.text != nil && sb.text.length > 0U)
                                            {
                                                px.text = sb.text;
                                            }
                                            px.showsCancelButton = sb.showsCancelButton;
                                            if (sb.tintColor != nil)
                                            {
                                                px.tintColor = sb.tintColor;
                                            }
                                            CALayer* const saved_mask = sb.layer.mask;
                                            if (saved_mask != nil)
                                            {
                                                sb.layer.mask = nil;
                                                px.layer.mask = saved_mask;
                                            }
                                            const BOOL prev_hidden = sb.hidden;
                                            [sb.superview insertSubview:px aboveSubview:sb];
                                            sb.hidden = YES;
                                            ios_dvr_sb_proxies.push_back(
                                                saved_ios_dvr_search_bar_proxy{sb, px, saved_mask, prev_hidden});
                                        }
                                        continue;
                                    }
                                    for (UIView* sub in sv.subviews)
                                    {
                                        sb_stack.push_back(sub);
                                    }
                                }
                            }
                            UIView* const snap_container =
                                (ios_live_win.rootViewController != nil) ? ios_live_win.rootViewController.view
                                                                         : ios_live_win;
                            [CATransaction begin];
                            [CATransaction setDisableActions:YES];
                            [snap_container addSubview:wrap];
                            [ios_live_win layoutIfNeeded];
                            [CATransaction commit];
                            const int settle_iters = has_custom_bg_sb ? 1 : 3;
                            const CFTimeInterval settle_step = has_custom_bg_sb ? 0.01 : 0.02;
                            for (int settle = 0; settle < settle_iters; ++settle)
                            {
                                (void)CFRunLoopRunInMode(kCFRunLoopDefaultMode, settle_step, false);
                            }
                            [CATransaction flush];
                            (void)[renderer imageWithActions:^(UIGraphicsImageRendererContext* wctx) {
                                (void)wctx;
                                (void)[wrap drawViewHierarchyInRect:wrap.bounds afterScreenUpdates:YES];
                            }];
                            (void)CFRunLoopRunInMode(kCFRunLoopDefaultMode, settle_step, false);
                            [CATransaction flush];
                            if (!ios_dvr_sb_proxies.empty())
                            {
                                [CATransaction begin];
                                [CATransaction setDisableActions:YES];
                                for (const auto& sp : ios_dvr_sb_proxies)
                                {
                                    if (sp.orig_sb != nil && sp.proxy_sb != nil &&
                                        sp.orig_sb.searchTextField != nil && sp.proxy_sb.searchTextField != nil)
                                    {
                                        sp.proxy_sb.searchTextField.frame = sp.orig_sb.searchTextField.frame;
                                    }
                                }
                                [CATransaction commit];
                                (void)CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, false);
                                [CATransaction flush];
                            }
                            frozen_activity_indicators frozen_ios_ai = freeze_activity_indicators(wrap);
                            UIImage* const live_img =
                                [renderer imageWithActions:^(UIGraphicsImageRendererContext* rctx) {
                                    (void)rctx;
                                    (void)[wrap drawViewHierarchyInRect:wrap.bounds afterScreenUpdates:YES];
                                }];
                            restore_activity_indicators(frozen_ios_ai);
                            for (const auto& tf_ph : ios_dvr_tf_placeholders)
                            {
                                if (tf_ph.tf != nil)
                                {
                                    tf_ph.tf.attributedPlaceholder = tf_ph.prev_ap;
                                }
                            }
                            for (const auto& ed_ph : ios_dvr_ed_placeholders)
                            {
                                if (ed_ph.lbl != nil)
                                {
                                    ed_ph.lbl.textColor = ed_ph.prev_color;
                                }
                            }
                            for (const auto& tf_st : ios_dvr_text_fields)
                            {
                                if (tf_st.tf != nil)
                                {
                                    tf_st.tf.borderStyle = tf_st.prev_border_style;
                                    tf_st.tf.leftView = tf_st.prev_left_view;
                                    tf_st.tf.leftViewMode = tf_st.prev_left_mode;
                                    tf_st.tf.rightView = tf_st.prev_right_view;
                                    tf_st.tf.rightViewMode = tf_st.prev_right_mode;
                                    tf_st.tf.layer.cornerRadius = tf_st.prev_corner_radius;
                                    tf_st.tf.backgroundColor = tf_st.prev_bg;
                                    if (tf_st.tf.natuiBorderLayer != nil)
                                    {
                                        tf_st.tf.natuiBorderLayer.hidden = tf_st.prev_border_layer_hidden;
                                    }
                                }
                            }
                            for (const auto& sp : ios_dvr_sb_proxies)
                            {
                                if (sp.proxy_sb != nil)
                                {
                                    if (sp.saved_mask != nil)
                                    {
                                        sp.proxy_sb.layer.mask = nil;
                                    }
                                    [sp.proxy_sb removeFromSuperview];
                                }
                                if (sp.orig_sb != nil)
                                {
                                    if (sp.saved_mask != nil)
                                    {
                                        sp.orig_sb.layer.mask = sp.saved_mask;
                                    }
                                    sp.orig_sb.hidden = sp.prev_hidden;
                                }
                            }
                            [host removeFromSuperview];
                            host.frame = orig_host_frame;
                            [wrap removeFromSuperview];
                            ios_live_win.overrideUserInterfaceStyle = prev_win_style;
                            if (@available(iOS 17.0, *))
                            {
                                if (has_prev_win_trait_style != NO)
                                {
                                    ios_live_win.traitOverrides.userInterfaceStyle = prev_win_trait_style;
                                }
                                else
                                {
                                    [ios_live_win.traitOverrides removeTrait:[UITraitUserInterfaceStyle class]];
                                }
                            }
                            [root_view removeFromSuperview];
                            if (live_img != nil)
                            {
                                NSData* const data = UIImagePNGRepresentation(live_img);
                                if (data != nil)
                                {
                                    ok = [data writeToFile:to_ns_string_checked(png_path) atomically:YES];
                                }
                            }
                            return;
                        }
                    }
#endif
                    UIImage* img = [renderer imageWithActions:^(UIGraphicsImageRendererContext* rctx) {
                        CGContextRef const cg = rctx.CGContext;
                        CGContextSetFillColorWithColor(cg, bg_resolved.CGColor);
                        CGContextFillRect(cg, CGRectMake(0.0, 0.0, static_cast<CGFloat>(viewport.width),
                                                         static_cast<CGFloat>(viewport.height)));
#if TARGET_OS_MACCATALYST
                        if (eff_ui_scale < 0.999)
                        {
                            CGContextSaveGState(cg);
                            CGContextSetInterpolationQuality(cg, kCGInterpolationHigh);
                            const CGRect dst = CGRectMake(0.0, 0.0, static_cast<CGFloat>(viewport.width),
                                                          static_cast<CGFloat>(viewport.height));
                            [mc_host_img drawInRect:dst];
                            CGContextRestoreGState(cg);
                            const CGFloat sx = static_cast<CGFloat>(viewport.width / logical_w);
                            const CGFloat sy = static_cast<CGFloat>(viewport.height / full_logical_h);
                            for (const auto& entry : web_snapshots)
                            {
                                if (entry.image != nil && !CGRectIsEmpty(entry.clip))
                                {
                                    const CGRect dst_frame = CGRectMake(
                                        entry.frame.origin.x * sx,
                                        (static_cast<CGFloat>(top_logical) + entry.frame.origin.y) * sy,
                                        entry.frame.size.width * sx, entry.frame.size.height * sy);
                                    const bool clip_left =
                                        (CGRectGetMinX(entry.clip) > CGRectGetMinX(entry.frame) + 0.01);
                                    const bool clip_top =
                                        (CGRectGetMinY(entry.clip) > CGRectGetMinY(entry.frame) + 0.01);
                                    const bool clip_right =
                                        (CGRectGetMaxX(entry.clip) < CGRectGetMaxX(entry.frame) - 0.01);
                                    const bool clip_bottom =
                                        (CGRectGetMaxY(entry.clip) < CGRectGetMaxY(entry.frame) - 0.01);
                                    CGContextSaveGState(cg);
                                    CGContextSetInterpolationQuality(cg, kCGInterpolationHigh);
                                    if (clip_left || clip_top || clip_right || clip_bottom)
                                    {
                                        const CGFloat cl = clip_left ? (CGRectGetMinX(entry.clip) * sx)
                                                                     : (CGRectGetMinX(dst_frame) - 2.0);
                                        const CGFloat ct =
                                            clip_top
                                                ? ((static_cast<CGFloat>(top_logical) + CGRectGetMinY(entry.clip)) *
                                                   sy)
                                                : (CGRectGetMinY(dst_frame) - 2.0);
                                        const CGFloat cr = clip_right ? (CGRectGetMaxX(entry.clip) * sx)
                                                                      : (CGRectGetMaxX(dst_frame) + 2.0);
                                        const CGFloat cb =
                                            clip_bottom
                                                ? ((static_cast<CGFloat>(top_logical) + CGRectGetMaxY(entry.clip)) *
                                                   sy)
                                                : (CGRectGetMaxY(dst_frame) + 2.0);
                                        CGContextClipToRect(cg, CGRectMake(cl, ct, std::max<CGFloat>(0.0, cr - cl),
                                                                           std::max<CGFloat>(0.0, cb - ct)));
                                    }
                                    [entry.image drawInRect:dst_frame];
                                    CGContextRestoreGState(cg);
                                }
                            }
                        }
                        else
#endif
                        {
                            if (use_table_bar_bg)
                            {
                                UIColor* const bar_bg =
                                    [[UIColor systemBackgroundColor] resolvedColorWithTraitCollection:traits];
                                CGContextSetFillColorWithColor(cg, bar_bg.CGColor);
                                CGContextFillRect(cg, CGRectMake(0.0, 0.0, static_cast<CGFloat>(viewport.width),
                                                                 static_cast<CGFloat>(eff_top_inset)));
                            }
                            CGContextSaveGState(cg);
                            CGContextTranslateCTM(cg, 0.0, static_cast<CGFloat>(eff_top_inset));
                            CGContextScaleCTM(cg, static_cast<CGFloat>(eff_ui_scale),
                                              static_cast<CGFloat>(eff_ui_scale));
                            draw_host_contents(cg);
                            CGContextRestoreGState(cg);
                        }
                    }];
#if !TARGET_OS_MACCATALYST
                    if (@available(iOS 26.0, *))
                    {
                        if (!ios_overlays.empty() && ios_sb_win != nil && img != nil && img.CGImage != nil &&
                            std::abs(eff_ui_scale - 1.0) < 1e-3)
                        {
                            const CGFloat sb_scale = fmt.scale;
                            const UIUserInterfaceStyle target_style =
                                dark_theme ? UIUserInterfaceStyleDark : UIUserInterfaceStyleLight;
                            const UIUserInterfaceStyle prev_win_style = ios_sb_win.overrideUserInterfaceStyle;
                            const BOOL has_prev_win_trait_style =
                                [ios_sb_win.traitOverrides containsTrait:[UITraitUserInterfaceStyle class]];
                            const UIUserInterfaceStyle prev_win_trait_style =
                                has_prev_win_trait_style ? ios_sb_win.traitOverrides.userInterfaceStyle
                                                         : UIUserInterfaceStyleUnspecified;
                            ios_sb_win.overrideUserInterfaceStyle = target_style;
                            ios_sb_win.traitOverrides.userInterfaceStyle = target_style;

                            UIView* const snap_container =
                                (ios_sb_win.rootViewController != nil) ? ios_sb_win.rootViewController.view
                                                                       : ios_sb_win;
                            constexpr CGFloat k_sb_pad_x = 32.0;
                            constexpr CGFloat k_sb_pad_top = 18.0;
                            constexpr CGFloat k_sb_pad_bottom = 48.0;
                            constexpr CGFloat k_sl_pad_x = 26.0;
                            constexpr CGFloat k_sl_pad_top = 24.0;
                            constexpr CGFloat k_sl_pad_bottom = 28.0;
                            constexpr CGFloat k_sw_pad = 12.0;
                            constexpr CGFloat k_st_pad = 8.0;

                            const CGRect full_rect = CGRectMake(0.0, 0.0, static_cast<CGFloat>(viewport.width),
                                                                static_cast<CGFloat>(viewport.height));
                            UIView* const wrap = [[UIView alloc] initWithFrame:full_rect];
                            wrap.opaque = YES;
                            wrap.clipsToBounds = YES;
                            wrap.backgroundColor = bg_resolved;
                            wrap.overrideUserInterfaceStyle = target_style;
                            wrap.traitOverrides.userInterfaceStyle = target_style;
                            wrap.traitOverrides.displayScale = sb_scale;

                            UIImageView* const bg_iv = [[UIImageView alloc] initWithFrame:wrap.bounds];
                            bg_iv.contentMode = UIViewContentModeScaleToFill;
                            bg_iv.image = img;
                            [wrap addSubview:bg_iv];

                            std::vector<CGRect> overlay_clip_rects;
                            std::vector<std::pair<UISearchBar*, UISearchBar*>> sb_proxy_pairs;
                            const auto add_overlay_proxy_with_clip = [&](UIView* px, UIView* alpha_start,
                                                                         CGRect base_frame, CGRect clip_host,
                                                                         CGRect expanded_host) {
                                if (CGRectIsEmpty(clip_host))
                                {
                                    return false;
                                }
                                CGFloat eff_alpha = 1.0;
                                for (UIView* anc = alpha_start; anc != nil && anc != host; anc = anc.superview)
                                {
                                    eff_alpha *= anc.alpha;
                                }
                                if (eff_alpha <= 0.01)
                                {
                                    return false;
                                }
                                const CGRect clip_win =
                                    CGRectOffset(clip_host, 0.0, static_cast<CGFloat>(eff_top_inset));
                                overlay_clip_rects.push_back(clip_win);
                                const bool has_tight_clip =
                                    !CGRectEqualToRect(clip_host, CGRectIntersection(expanded_host, host.bounds));
                                px.alpha = eff_alpha;
                                px.overrideUserInterfaceStyle = target_style;
                                px.traitOverrides.userInterfaceStyle = target_style;
                                px.traitOverrides.displayScale = sb_scale;
                                if (has_tight_clip)
                                {
                                    UIView* const clip_v = [[UIView alloc] initWithFrame:clip_win];
                                    clip_v.opaque = NO;
                                    clip_v.backgroundColor = [UIColor clearColor];
                                    clip_v.clipsToBounds = YES;
                                    px.frame = CGRectMake(base_frame.origin.x - clip_host.origin.x,
                                                          base_frame.origin.y - clip_host.origin.y,
                                                          base_frame.size.width, base_frame.size.height);
                                    [clip_v addSubview:px];
                                    [wrap addSubview:clip_v];
                                }
                                else
                                {
                                    px.frame = CGRectMake(base_frame.origin.x,
                                                          static_cast<CGFloat>(eff_top_inset) + base_frame.origin.y,
                                                          base_frame.size.width, base_frame.size.height);
                                    [wrap addSubview:px];
                                }
                                return true;
                            };
                            const auto compute_clip = [&](UIView* src, CGRect base_frame, CGFloat pad_x,
                                                          CGFloat pad_top, CGFloat pad_bottom,
                                                          CGRect& expanded_out) -> CGRect {
                                expanded_out = CGRectMake(CGRectGetMinX(base_frame) - pad_x,
                                                          CGRectGetMinY(base_frame) - pad_top,
                                                          base_frame.size.width + 2.0 * pad_x,
                                                          base_frame.size.height + pad_top + pad_bottom);
                                CGRect clip_host = expanded_out;
                                if (src.clipsToBounds)
                                {
                                    clip_host = CGRectIntersection(clip_host, base_frame);
                                }
                                for (UIView* anc = src.superview; anc != nil && anc != host; anc = anc.superview)
                                {
                                    if (anc.clipsToBounds)
                                    {
                                        clip_host =
                                            CGRectIntersection(clip_host, [anc convertRect:anc.bounds toView:host]);
                                    }
                                }
                                return CGRectIntersection(clip_host, host.bounds);
                            };

                            for (UIView* const& ov : ios_overlays)
                            {
                                if ([ov isKindOfClass:[UISearchBar class]])
                                {
                                    UISearchBar* const sb = static_cast<UISearchBar*>(ov);
                                    CGRect base_frame = [sb convertRect:sb.bounds toView:host];
                                    const CGFloat sb_h_frac = base_frame.size.height - std::floor(base_frame.size.height);
                                    if (sb_h_frac > 0.01 && sb_h_frac < 0.4 && base_frame.size.height >= 40.0)
                                    {
                                        base_frame.size.height = std::floor(base_frame.size.height);
                                    }
                                    CGRect expanded_host = CGRectZero;
                                    CGRect clip_host =
                                        compute_clip(sb, base_frame, k_sb_pad_x, k_sb_pad_top, k_sb_pad_bottom,
                                                     expanded_host);
                                    // Trim vertically only against ineligible sibling UISearchBars already baked into
                                    // Pass 1 img (eligible siblings share this wrap in exact paint order).
                                    for (UISearchBar* const& other : all_ios_sbs)
                                    {
                                        if (other == sb ||
                                            std::find(ios_sbs.begin(), ios_sbs.end(), other) != ios_sbs.end())
                                        {
                                            continue;
                                        }
                                        const CGRect other_frame = [other convertRect:other.bounds toView:host];
                                        const bool horiz_overlap =
                                            CGRectGetMaxX(other_frame) > CGRectGetMinX(clip_host) &&
                                            CGRectGetMinX(other_frame) < CGRectGetMaxX(clip_host);
                                        if (!horiz_overlap)
                                        {
                                            continue;
                                        }
                                        if (CGRectGetMinY(other_frame) >= CGRectGetMaxY(base_frame) - 1.0 &&
                                            CGRectGetMaxY(clip_host) > CGRectGetMinY(other_frame))
                                        {
                                            clip_host.size.height = std::max<CGFloat>(
                                                0.0, CGRectGetMinY(other_frame) - CGRectGetMinY(clip_host));
                                        }
                                        else if (CGRectGetMaxY(other_frame) <= CGRectGetMinY(base_frame) + 1.0 &&
                                                 CGRectGetMinY(clip_host) < CGRectGetMaxY(other_frame))
                                        {
                                            const CGFloat new_min_y = CGRectGetMaxY(other_frame);
                                            const CGFloat old_max_y = CGRectGetMaxY(clip_host);
                                            clip_host.origin.y = new_min_y;
                                            clip_host.size.height = std::max<CGFloat>(0.0, old_max_y - new_min_y);
                                        }
                                    }
                                    UISearchBar* const px = [[UISearchBar alloc]
                                        initWithFrame:CGRectMake(0.0, 0.0, base_frame.size.width,
                                                                 base_frame.size.height)];
                                    px.insetsLayoutMarginsFromSafeArea = NO;
                                    px.barStyle = sb.barStyle;
                                    px.searchBarStyle = sb.searchBarStyle;
                                    px.semanticContentAttribute = sb.semanticContentAttribute;
                                    if (sb.searchTextField == nil || sb.searchTextField.attributedPlaceholder == nil)
                                    {
                                        px.placeholder = sb.placeholder;
                                    }
                                    if (sb.searchTextField != nil && px.searchTextField != nil)
                                    {
                                        px.searchTextField.font = sb.searchTextField.font;
                                        px.searchTextField.textAlignment = sb.searchTextField.textAlignment;
                                        px.searchTextField.enabled = sb.searchTextField.enabled;
                                        if (sb.searchTextField.attributedPlaceholder != nil)
                                        {
                                            px.searchTextField.attributedPlaceholder =
                                                sb.searchTextField.attributedPlaceholder;
                                        }
                                        if (sb.searchTextField.textColor != nil)
                                        {
                                            px.searchTextField.textColor = sb.searchTextField.textColor;
                                        }
                                    }
                                    px.text = sb.text;
                                    px.showsCancelButton = sb.showsCancelButton;
                                    if (sb.tintColor != nil)
                                    {
                                        px.tintColor = sb.tintColor;
                                    }
                                    if (add_overlay_proxy_with_clip(px, sb, base_frame, clip_host, expanded_host))
                                    {
                                        sb_proxy_pairs.emplace_back(sb, px);
                                    }
                                }
                                else if ([ov isKindOfClass:[UISlider class]])
                                {
                                    UISlider* const sl = static_cast<UISlider*>(ov);
                                    const CGRect base_frame = [sl convertRect:sl.bounds toView:host];
                                    CGRect expanded_host = CGRectZero;
                                    const CGRect clip_host =
                                        compute_clip(sl, base_frame, k_sl_pad_x, k_sl_pad_top, k_sl_pad_bottom,
                                                     expanded_host);
                                    UISlider* const px = [[UISlider alloc] initWithFrame:CGRectZero];
                                    px.minimumValue = sl.minimumValue;
                                    px.maximumValue = sl.maximumValue;
                                    px.value = sl.value;
                                    px.enabled = sl.enabled;
                                    px.semanticContentAttribute = sl.semanticContentAttribute;
                                    if (sl.backgroundColor != nil &&
                                        CGColorGetAlpha(sl.backgroundColor.CGColor) > 0.001)
                                    {
                                        px.backgroundColor = sl.backgroundColor;
                                    }
                                    if ([sl isKindOfClass:[NatuiSlider class]])
                                    {
                                        NatuiSlider* const nsl = static_cast<NatuiSlider*>(sl);
                                        if (nsl.hasCustomMinTrack != NO && sl.minimumTrackTintColor != nil)
                                        {
                                            px.minimumTrackTintColor = sl.minimumTrackTintColor;
                                        }
                                        if (nsl.hasCustomMaxTrack != NO && sl.maximumTrackTintColor != nil)
                                        {
                                            px.maximumTrackTintColor = sl.maximumTrackTintColor;
                                        }
                                        if (nsl.natuiThumbColor != nil)
                                        {
                                            px.thumbTintColor = nsl.natuiThumbColor;
                                        }
                                    }
                                    (void)add_overlay_proxy_with_clip(px, sl, base_frame, clip_host, expanded_host);
                                }
                                else if ([ov isKindOfClass:[UISwitch class]])
                                {
                                    UISwitch* const sw = static_cast<UISwitch*>(ov);
                                    const CGRect base_frame = [sw convertRect:sw.bounds toView:host];
                                    CGRect expanded_host = CGRectZero;
                                    const CGRect clip_host =
                                        compute_clip(sw, base_frame, k_sw_pad, k_sw_pad, k_sw_pad, expanded_host);
                                    UISwitch* const px = [[UISwitch alloc] initWithFrame:CGRectZero];
                                    if (@available(iOS 14.0, *))
                                    {
                                        px.preferredStyle = UISwitchStyleSliding;
                                    }
                                    [px setOn:sw.isOn animated:NO];
                                    px.enabled = sw.enabled;
                                    px.semanticContentAttribute = sw.semanticContentAttribute;
                                    px.onTintColor = sw.onTintColor;
                                    px.thumbTintColor = sw.thumbTintColor;
                                    if (sw.backgroundColor != nil &&
                                        CGColorGetAlpha(sw.backgroundColor.CGColor) > 0.001)
                                    {
                                        px.backgroundColor = sw.backgroundColor;
                                    }
                                    (void)add_overlay_proxy_with_clip(px, sw, base_frame, clip_host, expanded_host);
                                }
                                else if ([ov isKindOfClass:[UIStepper class]])
                                {
                                    UIStepper* const st = static_cast<UIStepper*>(ov);
                                    const CGRect base_frame = [st convertRect:st.bounds toView:host];
                                    CGRect expanded_host = CGRectZero;
                                    const CGRect clip_host =
                                        compute_clip(st, base_frame, k_st_pad, k_st_pad, k_st_pad, expanded_host);
                                    UIStepper* const px = [[UIStepper alloc] initWithFrame:CGRectZero];
                                    px.minimumValue = st.minimumValue;
                                    px.maximumValue = st.maximumValue;
                                    px.stepValue = st.stepValue;
                                    px.value = st.value;
                                    px.wraps = st.wraps;
                                    px.autorepeat = st.autorepeat;
                                    px.continuous = st.continuous;
                                    px.enabled = st.enabled;
                                    px.semanticContentAttribute = st.semanticContentAttribute;
                                    if (st.tintColor != nil)
                                    {
                                        px.tintColor = st.tintColor;
                                    }
                                    UIView* const alpha_start =
                                        [st.superview isKindOfClass:[NatuiStepperView class]] ? st.superview : st;
                                    (void)add_overlay_proxy_with_clip(px, alpha_start, base_frame, clip_host,
                                                                      expanded_host);
                                }
                                else if ([ov isKindOfClass:[NatuiTextField class]])
                                {
                                    NatuiTextField* const tf = static_cast<NatuiTextField*>(ov);
                                    const CGRect base_frame = [tf convertRect:tf.bounds toView:host];
                                    CGRect expanded_host = CGRectZero;
                                    const CGRect clip_host = compute_clip(tf, base_frame, 0.0, 0.0, 0.0, expanded_host);
                                    NatuiTextField* const px = [[NatuiTextField alloc] initWithFrame:CGRectZero];
                                    px.text = tf.text;
                                    px.attributedText = tf.attributedText;
                                    px.placeholder = tf.placeholder;
                                    px.attributedPlaceholder = tf.attributedPlaceholder;
                                    px.font = tf.font;
                                    px.textColor = tf.textColor;
                                    px.textAlignment = tf.textAlignment;
                                    px.borderStyle = tf.borderStyle;
                                    px.enabled = tf.enabled;
                                    px.userInteractionEnabled = tf.userInteractionEnabled;
                                    px.semanticContentAttribute = tf.semanticContentAttribute;
                                    px.backgroundColor = [UIColor clearColor];
                                    px.clipsToBounds = tf.clipsToBounds;
                                    px.layer.cornerRadius = tf.layer.cornerRadius;
                                    px.layer.cornerCurve = tf.layer.cornerCurve;
                                    px.layer.masksToBounds = tf.layer.masksToBounds;
                                    px.natuiBorderColor = tf.natuiBorderColor;
                                    if (tf.leftView != nil)
                                    {
                                        px.leftView = [[UIView alloc] initWithFrame:tf.leftView.bounds];
                                        px.leftViewMode = tf.leftViewMode;
                                    }
                                    if (tf.rightView != nil)
                                    {
                                        px.rightView = [[UIView alloc] initWithFrame:tf.rightView.bounds];
                                        px.rightViewMode = tf.rightViewMode;
                                    }
                                    for (CALayer* sub in tf.layer.sublayers)
                                    {
                                        if ([sub isKindOfClass:[NatuiGradientLayer class]])
                                        {
                                            NatuiGradientLayer* const gl = static_cast<NatuiGradientLayer*>(sub);
                                            if (gl.isRadial == NO && gl.stopColors.count >= 2U)
                                            {
                                                CAGradientLayer* const cgl = [CAGradientLayer layer];
                                                cgl.frame =
                                                    CGRectMake(0.0, 0.0, base_frame.size.width, base_frame.size.height);
                                                cgl.zPosition = -1000.0;
                                                cgl.contentsScale = sb_scale;
                                                cgl.startPoint = gl.startPoint;
                                                cgl.endPoint = gl.endPoint;
                                                NSMutableArray* const cg_colors =
                                                    [NSMutableArray arrayWithCapacity:gl.stopColors.count];
                                                for (UIColor* col in gl.stopColors)
                                                {
                                                    [cg_colors addObject:(__bridge id)col.CGColor];
                                                }
                                                cgl.colors = cg_colors;
                                                cgl.locations = gl.stopOffsets;
                                                cgl.cornerRadius = gl.cornerRadius;
                                                cgl.cornerCurve = gl.cornerCurve;
                                                cgl.masksToBounds = gl.masksToBounds;
                                                [px.layer insertSublayer:cgl atIndex:0];
                                                break;
                                            }
                                        }
                                    }
                                    (void)add_overlay_proxy_with_clip(px, tf, base_frame, clip_host, expanded_host);
                                }
                                else if (([ov isKindOfClass:[UIImageView class]] ||
                                          [ov isKindOfClass:[NatuiLabel class]]) &&
                                         [ov.layer.mask isKindOfClass:[CAShapeLayer class]])
                                {
                                    const CGRect base_frame = [ov convertRect:ov.bounds toView:host];
                                    CGRect expanded_host = CGRectZero;
                                    const CGRect clip_host = compute_clip(ov, base_frame, 0.0, 0.0, 0.0, expanded_host);
                                    UIView* px = nil;
                                    if ([ov isKindOfClass:[UIImageView class]])
                                    {
                                        UIImageView* const iv = static_cast<UIImageView*>(ov);
                                        UIImageView* const piv = [[UIImageView alloc] initWithFrame:CGRectZero];
                                        piv.image = iv.image;
                                        piv.contentMode = iv.contentMode;
                                        piv.clipsToBounds = iv.clipsToBounds;
                                        piv.backgroundColor = iv.backgroundColor;
                                        piv.tintColor = iv.tintColor;
                                        piv.opaque = iv.opaque;
                                        piv.semanticContentAttribute = iv.semanticContentAttribute;
                                        px = piv;
                                    }
                                    else
                                    {
                                        NatuiLabel* const lbl = static_cast<NatuiLabel*>(ov);
                                        NatuiLabel* const plbl = [[NatuiLabel alloc] initWithFrame:CGRectZero];
                                        plbl.text = lbl.text;
                                        plbl.attributedText = lbl.attributedText;
                                        plbl.font = lbl.font;
                                        plbl.textColor = lbl.textColor;
                                        plbl.textAlignment = lbl.textAlignment;
                                        plbl.numberOfLines = lbl.numberOfLines;
                                        plbl.lineBreakMode = lbl.lineBreakMode;
                                        plbl.verticalAlignment = lbl.verticalAlignment;
                                        plbl.textInsets = lbl.textInsets;
                                        plbl.backgroundColor = lbl.backgroundColor;
                                        plbl.opaque = lbl.opaque;
                                        plbl.clipsToBounds = lbl.clipsToBounds;
                                        plbl.enabled = lbl.enabled;
                                        plbl.shadowColor = lbl.shadowColor;
                                        plbl.shadowOffset = lbl.shadowOffset;
                                        plbl.semanticContentAttribute = lbl.semanticContentAttribute;
                                        px = plbl;
                                    }
                                    px.layer.cornerRadius = ov.layer.cornerRadius;
                                    px.layer.cornerCurve = ov.layer.cornerCurve;
                                    px.layer.masksToBounds = ov.layer.masksToBounds;
                                    CAShapeLayer* const src_m = static_cast<CAShapeLayer*>(ov.layer.mask);
                                    CAShapeLayer* const dst_m = [CAShapeLayer layer];
                                    dst_m.frame = src_m.frame;
                                    dst_m.contentsScale = sb_scale;
                                    dst_m.fillColor =
                                        src_m.fillColor != nullptr ? src_m.fillColor : [UIColor blackColor].CGColor;
                                    dst_m.strokeColor = src_m.strokeColor;
                                    dst_m.fillRule = src_m.fillRule;
                                    dst_m.path = src_m.path;
                                    px.layer.mask = dst_m;
                                    (void)add_overlay_proxy_with_clip(px, ov, base_frame, clip_host, expanded_host);
                                }
                                else if ([ov isKindOfClass:[NatuiShapeView class]])
                                {
                                    NatuiShapeView* const sv = static_cast<NatuiShapeView*>(ov);
                                    const CGRect base_frame = [sv convertRect:sv.bounds toView:host];
                                    CGRect expanded_host = CGRectZero;
                                    const CGRect clip_host = compute_clip(sv, base_frame, 0.0, 0.0, 0.0, expanded_host);
                                    NatuiShapeView* const px = [[NatuiShapeView alloc] initWithFrame:CGRectZero];
                                    px.shapeKind = sv.shapeKind;
                                    px.strokeThickness = sv.strokeThickness;
                                    px.strokeDashArray = sv.strokeDashArray;
                                    px.strokeDashOffset = sv.strokeDashOffset;
                                    px.strokeLineJoin = sv.strokeLineJoin;
                                    px.strokeLineCap = sv.strokeLineCap;
                                    px.fillRule = sv.fillRule;
                                    px.shapeAspect = sv.shapeAspect;
                                    px.pathRenderRotation = sv.pathRenderRotation;
                                    px.radiusX = sv.radiusX;
                                    px.radiusY = sv.radiusY;
                                    px.lineStart = sv.lineStart;
                                    px.lineEnd = sv.lineEnd;
                                    [px setFillPaint:[sv fillPaint]];
                                    [px setStrokePaint:[sv strokePaint]];
                                    [px setPointList:[sv pointList]];
                                    [px setSvgPathData:[sv svgPathData]];
                                    px.contentScaleFactor = sb_scale;
                                    px.layer.contentsScale = sb_scale;
                                    (void)add_overlay_proxy_with_clip(px, sv, base_frame, clip_host, expanded_host);
                                }
                                else if ([ov isKindOfClass:[NatuiBorderView class]])
                                {
                                    NatuiBorderLayer* src_bl = nil;
                                    for (CALayer* sl in ov.layer.sublayers)
                                    {
                                        if ([sl isKindOfClass:[NatuiBorderLayer class]] &&
                                            [static_cast<NatuiBorderLayer*>(sl) clipPath] != nullptr)
                                        {
                                            src_bl = static_cast<NatuiBorderLayer*>(sl);
                                            break;
                                        }
                                    }
                                    if (src_bl != nil)
                                    {
                                        const CGRect base_frame = [ov convertRect:ov.bounds toView:host];
                                        CGRect expanded_host = CGRectZero;
                                        const CGRect clip_host =
                                            compute_clip(ov, base_frame, 0.0, 0.0, 0.0, expanded_host);
                                        UIView* const px = [[UIView alloc]
                                            initWithFrame:CGRectMake(0.0, 0.0, base_frame.size.width,
                                                                     base_frame.size.height)];
                                        px.opaque = NO;
                                        px.backgroundColor = [UIColor clearColor];
                                        NatuiBorderLayer* const dst_bl = [NatuiBorderLayer layer];
                                        dst_bl.frame = px.bounds;
                                        dst_bl.contentsScale = sb_scale;
                                        [dst_bl setClipPath:[src_bl clipPath]];
                                        dst_bl.borderFillColor = src_bl.borderFillColor;
                                        dst_bl.borderFillHasGradient = src_bl.borderFillHasGradient;
                                        dst_bl.borderFillIsRadial = src_bl.borderFillIsRadial;
                                        dst_bl.borderFillStartPoint = src_bl.borderFillStartPoint;
                                        dst_bl.borderFillEndPoint = src_bl.borderFillEndPoint;
                                        dst_bl.borderFillRadiusRatio = src_bl.borderFillRadiusRatio;
                                        dst_bl.borderFillStopColors = src_bl.borderFillStopColors;
                                        dst_bl.borderFillStopOffsets = src_bl.borderFillStopOffsets;
                                        dst_bl.borderStrokeColor = src_bl.borderStrokeColor;
                                        dst_bl.borderStrokeThickness = src_bl.borderStrokeThickness;
                                        dst_bl.borderStrokeDash = src_bl.borderStrokeDash;
                                        dst_bl.borderStrokeDashPhase = src_bl.borderStrokeDashPhase;
                                        dst_bl.borderLineCap = src_bl.borderLineCap;
                                        dst_bl.borderLineJoin = src_bl.borderLineJoin;
                                        dst_bl.borderMiterLimit = src_bl.borderMiterLimit;
                                        dst_bl.borderUseEvenOdd = src_bl.borderUseEvenOdd;
                                        [dst_bl setNeedsDisplay];
                                        [px.layer addSublayer:dst_bl];
                                        (void)add_overlay_proxy_with_clip(px, ov, base_frame, clip_host,
                                                                          expanded_host);
                                    }
                                }
                                else if (std::find(ios_shadow_frames.begin(), ios_shadow_frames.end(), ov) !=
                                         ios_shadow_frames.end())
                                {
                                    const CGRect base_frame = [ov convertRect:ov.bounds toView:host];
                                    const CGFloat real_radius = ov.layer.shadowRadius;
                                    const CGFloat pad_x = std::ceil(3.5 * real_radius) +
                                                          std::ceil(std::abs(ov.layer.shadowOffset.width)) + 4.0;
                                    const CGFloat pad_y = std::ceil(3.5 * real_radius) +
                                                          std::ceil(std::abs(ov.layer.shadowOffset.height)) + 4.0;
                                    CGRect expanded_host = CGRectZero;
                                    const CGRect clip_host =
                                        compute_clip(ov, base_frame, pad_x, pad_y, pad_y, expanded_host);
                                    UIView* const px = [[UIView alloc]
                                        initWithFrame:CGRectMake(0.0, 0.0, base_frame.size.width,
                                                                 base_frame.size.height)];
                                    px.opaque = NO;
                                    px.backgroundColor = [UIColor clearColor];
                                    px.clipsToBounds = NO;
                                    px.layer.masksToBounds = NO;
                                    px.layer.shadowColor = ov.layer.shadowColor;
                                    px.layer.shadowOffset = ov.layer.shadowOffset;
                                    px.layer.shadowRadius = real_radius;
                                    px.layer.shadowOpacity = ov.layer.shadowOpacity;
                                    px.layer.rasterizationScale = sb_scale;
                                    px.layer.shouldRasterize = YES;

                                    UIView* const inner = [[UIView alloc]
                                        initWithFrame:CGRectMake(0.0, 0.0, base_frame.size.width,
                                                                 base_frame.size.height)];
                                    inner.backgroundColor = ov.backgroundColor;
                                    inner.clipsToBounds = YES;
                                    inner.layer.cornerRadius = ov.layer.cornerRadius;
                                    inner.layer.cornerCurve = ov.layer.cornerCurve;
                                    inner.layer.borderWidth = ov.layer.borderWidth;
                                    inner.layer.borderColor = ov.layer.borderColor;
                                    inner.layer.masksToBounds = YES;
                                    inner.layer.rasterizationScale = sb_scale;
                                    inner.layer.shouldRasterize = YES;
                                    for (const auto& kv : ios_frame_child_imgs)
                                    {
                                        if (kv.first == ov && kv.second != nil)
                                        {
                                            UIImageView* const civ = [[UIImageView alloc] initWithFrame:inner.bounds];
                                            civ.opaque = NO;
                                            civ.backgroundColor = [UIColor clearColor];
                                            civ.contentMode = UIViewContentModeScaleToFill;
                                            civ.image = kv.second;
                                            [inner addSubview:civ];
                                            break;
                                        }
                                    }
                                    [px addSubview:inner];
                                    (void)add_overlay_proxy_with_clip(px, ov, base_frame, clip_host, expanded_host);
                                }
                            }

                            if (!overlay_clip_rects.empty())
                            {
                                [snap_container addSubview:wrap];
                                const int settle_n = (!ios_sbs.empty() || !ios_steppers.empty()) ? 3 : 2;
                                const double settle_dt = (!ios_sbs.empty() || !ios_steppers.empty()) ? 0.02 : 0.015;
                                for (int settle = 0; settle < settle_n; ++settle)
                                {
                                    (void)CFRunLoopRunInMode(kCFRunLoopDefaultMode, settle_dt, false);
                                }
                                [ios_sb_win layoutIfNeeded];
                                [CATransaction flush];
                                (void)[renderer imageWithActions:^(UIGraphicsImageRendererContext* wctx) {
                                    (void)wctx;
                                    (void)[wrap drawViewHierarchyInRect:wrap.bounds afterScreenUpdates:YES];
                                }];
                                (void)CFRunLoopRunInMode(kCFRunLoopDefaultMode, settle_dt, false);
                                [CATransaction flush];
                                bool added_cancel_overlay = false;
                                bool touched_sb_proxy = false;
                                for (const auto& pair : sb_proxy_pairs)
                                {
                                    UISearchBar* const sb = pair.first;
                                    UISearchBar* const px = pair.second;
                                    if (sb.searchTextField != nil && px.searchTextField != nil)
                                    {
                                        px.searchTextField.frame = sb.searchTextField.frame;
                                        touched_sb_proxy = true;
                                    }
                                    if (px.searchTextField != nil)
                                    {
                                        UIColor* const clear_col =
                                            dark_theme ? [UIColor whiteColor] : [UIColor blackColor];
                                        struct pending_cb_ov
                                        {
                                            UIButton* cb{nil};
                                            UIImage* img{nil};
                                            UIView* geom_v{nil};
                                        };
                                        std::vector<pending_cb_ov> pending_cbs;
                                        std::vector<UIView*> cb_stack;
                                        cb_stack.push_back(px.searchTextField);
                                        while (!cb_stack.empty())
                                        {
                                            UIView* const cur = cb_stack.back();
                                            cb_stack.pop_back();
                                            for (UIView* sub in cur.subviews)
                                            {
                                                if ([sub isKindOfClass:[UIButton class]])
                                                {
                                                    UIButton* const cb = static_cast<UIButton*>(sub);
                                                    UIImage* const cb_img = [cb imageForState:UIControlStateNormal];
                                                    if (cb.hidden == NO && cb.alpha > 0.01 && cb_img != nil &&
                                                        cb.superview != nil)
                                                    {
                                                        UIView* const geom_v =
                                                            (cb.imageView != nil && cb.imageView.superview != nil &&
                                                             !CGRectIsEmpty(cb.imageView.frame))
                                                                ? static_cast<UIView*>(cb.imageView)
                                                                : static_cast<UIView*>(cb);
                                                        pending_cbs.push_back(pending_cb_ov{cb, cb_img, geom_v});
                                                    }
                                                }
                                                cb_stack.push_back(sub);
                                            }
                                        }
                                        for (const auto& item : pending_cbs)
                                        {
                                            UIView* const cb_parent = item.cb.superview;
                                            const CGRect cb_in_parent =
                                                [item.geom_v.superview convertRect:item.geom_v.frame toView:cb_parent];
                                            if (!CGRectIsEmpty(cb_in_parent))
                                            {
                                                item.cb.hidden = YES;
                                                UIImageView* const cb_ov = [[UIImageView alloc]
                                                    initWithImage:
                                                        [item.img imageWithRenderingMode:
                                                                      UIImageRenderingModeAlwaysTemplate]];
                                                cb_ov.tintColor = clear_col;
                                                cb_ov.alpha = item.cb.alpha;
                                                cb_ov.contentMode = UIViewContentModeScaleAspectFit;
                                                cb_ov.frame = cb_in_parent;
                                                [cb_parent insertSubview:cb_ov aboveSubview:item.cb];
                                                touched_sb_proxy = true;
                                            }
                                        }
                                    }
                                    if (sb.showsCancelButton != NO)
                                    {
                                        const auto find_cancel_btn = [](UISearchBar* bar) -> UIButton* {
                                            std::vector<UIView*> cstack;
                                            cstack.push_back(bar);
                                            while (!cstack.empty())
                                            {
                                                UIView* const cur = cstack.back();
                                                cstack.pop_back();
                                                for (UIView* sub in cur.subviews)
                                                {
                                                    if (sub == bar.searchTextField)
                                                    {
                                                        continue;
                                                    }
                                                    if ([sub isKindOfClass:[UIButton class]])
                                                    {
                                                        return static_cast<UIButton*>(sub);
                                                    }
                                                    cstack.push_back(sub);
                                                }
                                            }
                                            return nil;
                                        };
                                        UIButton* const src_cbtn = find_cancel_btn(sb);
                                        UIButton* const dst_cbtn = find_cancel_btn(px);
                                        if (src_cbtn != nil && src_cbtn.superview != nil && dst_cbtn != nil &&
                                            dst_cbtn.superview != nil)
                                        {
                                            const CGRect src_in_sb =
                                                [src_cbtn.superview convertRect:src_cbtn.frame toView:sb];
                                            const CGRect dst_in_px =
                                                [dst_cbtn.superview convertRect:dst_cbtn.frame toView:px];
                                            const CGFloat dy = src_in_sb.origin.y - dst_in_px.origin.y;
                                            if (std::abs(dy) > 0.05)
                                            {
                                                CGRect cf = dst_cbtn.frame;
                                                cf.origin.y += dy;
                                                dst_cbtn.frame = cf;
                                                touched_sb_proxy = true;
                                            }
                                        }
                                        constexpr NSInteger kCancelOverlayTag = 0x53424343;
                                        UIView* const src_ov_v = [sb viewWithTag:kCancelOverlayTag];
                                        if ([src_ov_v isKindOfClass:[UIImageView class]] && dst_cbtn != nil &&
                                            dst_cbtn.superview != nil && px.superview != nil)
                                        {
                                            UIImageView* const src_ov = static_cast<UIImageView*>(src_ov_v);
                                            if (src_ov.image != nil)
                                            {
                                                const CGRect cbtn_in_parent =
                                                    [dst_cbtn.superview convertRect:dst_cbtn.frame
                                                                             toView:px.superview];
                                                UIImageView* const dst_ov =
                                                    [[UIImageView alloc] initWithImage:src_ov.image];
                                                dst_ov.contentMode = UIViewContentModeScaleAspectFit;
                                                dst_ov.frame = CGRectMake(
                                                    CGRectGetMidX(cbtn_in_parent) - src_ov.bounds.size.width * 0.5,
                                                    CGRectGetMidY(cbtn_in_parent) - src_ov.bounds.size.height * 0.5,
                                                    src_ov.bounds.size.width, src_ov.bounds.size.height);
                                                [px.superview insertSubview:dst_ov aboveSubview:px];
                                                added_cancel_overlay = true;
                                            }
                                        }
                                    }
                                }
                                if (added_cancel_overlay || touched_sb_proxy)
                                {
                                    [CATransaction flush];
                                }
                                UIImage* const full_img =
                                    [renderer imageWithActions:^(UIGraphicsImageRendererContext* pctx) {
                                        (void)pctx;
                                        (void)[wrap drawViewHierarchyInRect:wrap.bounds afterScreenUpdates:YES];
                                    }];
                                [wrap removeFromSuperview];
                                if (full_img != nil)
                                {
                                    UIImage* const prev_img = img;
                                    img = [renderer imageWithActions:^(UIGraphicsImageRendererContext* cctx) {
                                        [prev_img drawAtPoint:CGPointZero];
                                        CGContextRef const ccg = cctx.CGContext;
                                        for (const CGRect& r : overlay_clip_rects)
                                        {
                                            CGContextSaveGState(ccg);
                                            CGContextClipToRect(ccg, r);
                                            [full_img drawAtPoint:CGPointZero];
                                            CGContextRestoreGState(ccg);
                                        }
                                    }];
                                }
                            }
                            ios_sb_win.overrideUserInterfaceStyle = prev_win_style;
                            if (has_prev_win_trait_style != NO)
                            {
                                ios_sb_win.traitOverrides.userInterfaceStyle = prev_win_trait_style;
                            }
                            else
                            {
                                [ios_sb_win.traitOverrides removeTrait:[UITraitUserInterfaceStyle class]];
                            }
                        }
                    }
#endif
                    [root_view removeFromSuperview];
                    if (img != nil)
                    {
                        NSData* const data = UIImagePNGRepresentation(img);
                        if (data != nil)
                        {
                            ok = [data writeToFile:to_ns_string_checked(png_path) atomically:YES];
                        }
                    }
                }];
                return ok != NO;
            }
        };
        return rt;
    }
} // namespace natui::hosting
