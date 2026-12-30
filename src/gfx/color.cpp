#include "natui/gfx/color.hpp"
#include "natui/core/charconv_sv.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <format>
#include <stdexcept>
#include <string>
#include <vector>

namespace natui::gfx
{
    namespace
    {
        std::string_view trim(std::string_view s) noexcept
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

        bool equals_ci(std::string_view a, std::string_view b) noexcept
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

        std::uint8_t clamp_byte(float component) noexcept
        {
            if (!std::isfinite(component))
            {
                return 0;
            }
            const float clamped = std::clamp(component, 0.0F, 1.0F);
            return static_cast<std::uint8_t>(std::lround(clamped * 255.0F));
        }

        std::optional<std::uint8_t> hex_nibble(char c) noexcept
        {
            if (c >= '0' && c <= '9')
            {
                return static_cast<std::uint8_t>(c - '0');
            }
            if (c >= 'a' && c <= 'f')
            {
                return static_cast<std::uint8_t>(c - 'a' + 10);
            }
            if (c >= 'A' && c <= 'F')
            {
                return static_cast<std::uint8_t>(c - 'A' + 10);
            }
            return std::nullopt;
        }

        std::optional<std::uint8_t> hex_byte(char hi, char lo) noexcept
        {
            const auto h = hex_nibble(hi);
            const auto l = hex_nibble(lo);
            if (!h || !l)
            {
                return std::nullopt;
            }
            return static_cast<std::uint8_t>((*h << 4U) | *l);
        }

        std::optional<float> parse_finite_float(std::string_view s) noexcept
        {
            s = trim(s);
            double val = 0.0;
            if (!natui::core::parse_exact_sv(s, val) || !std::isfinite(val))
            {
                return std::nullopt;
            }
            return static_cast<float>(val);
        }

        std::optional<float> parse_channel_or_pct(std::string_view s, bool scale_255) noexcept
        {
            s = trim(s);
            if (s.empty())
            {
                return std::nullopt;
            }
            if (s.back() == '%')
            {
                s.remove_suffix(1);
                const auto v = parse_finite_float(s);
                if (!v)
                {
                    return std::nullopt;
                }
                return std::clamp(*v / 100.0F, 0.0F, 1.0F);
            }
            const auto v = parse_finite_float(s);
            if (!v)
            {
                return std::nullopt;
            }
            return std::clamp(scale_255 ? (*v / 255.0F) : *v, 0.0F, 1.0F);
        }

        bool split_fn_args(std::string_view inner, std::vector<std::string_view>& out, std::size_t expected)
        {
            out.clear();
            std::size_t pos = 0;
            while (pos <= inner.size())
            {
                const std::size_t comma = inner.find(',', pos);
                if (comma == std::string_view::npos)
                {
                    out.push_back(trim(inner.substr(pos)));
                    break;
                }
                out.push_back(trim(inner.substr(pos, comma - pos)));
                pos = comma + 1;
            }
            return out.size() == expected;
        }

        struct named_entry
        {
            std::string_view name;
            std::uint32_t argb;
        };

        constexpr std::array<named_entry, 149> k_named_colors = {{
            {"transparent", 0x00000000U},
            {"aliceblue", 0xFFF0F8FFU},
            {"antiquewhite", 0xFFFAEBD7U},
            {"aqua", 0xFF00FFFFU},
            {"aquamarine", 0xFF7FFFD4U},
            {"azure", 0xFFF0FFFFU},
            {"beige", 0xFFF5F5DCU},
            {"bisque", 0xFFFFE4C4U},
            {"black", 0xFF000000U},
            {"blanchedalmond", 0xFFFFEBCDU},
            {"blue", 0xFF0000FFU},
            {"blueviolet", 0xFF8A2BE2U},
            {"brown", 0xFFA52A2AU},
            {"burlywood", 0xFFDEB887U},
            {"cadetblue", 0xFF5F9EA0U},
            {"chartreuse", 0xFF7FFF00U},
            {"chocolate", 0xFFD2691EU},
            {"coral", 0xFFFF7F50U},
            {"cornflowerblue", 0xFF6495EDU},
            {"cornsilk", 0xFFFFF8DCU},
            {"crimson", 0xFFDC143CU},
            {"cyan", 0xFF00FFFFU},
            {"darkblue", 0xFF00008BU},
            {"darkcyan", 0xFF008B8BU},
            {"darkgoldenrod", 0xFFB8860BU},
            {"darkgray", 0xFFA9A9A9U},
            {"darkgreen", 0xFF006400U},
            {"darkgrey", 0xFFA9A9A9U},
            {"darkkhaki", 0xFFBDB76BU},
            {"darkmagenta", 0xFF8B008BU},
            {"darkolivegreen", 0xFF556B2FU},
            {"darkorange", 0xFFFF8C00U},
            {"darkorchid", 0xFF9932CCU},
            {"darkred", 0xFF8B0000U},
            {"darksalmon", 0xFFE9967AU},
            {"darkseagreen", 0xFF8FBC8FU},
            {"darkslateblue", 0xFF483D8BU},
            {"darkslategray", 0xFF2F4F4FU},
            {"darkslategrey", 0xFF2F4F4FU},
            {"darkturquoise", 0xFF00CED1U},
            {"darkviolet", 0xFF9400D3U},
            {"deeppink", 0xFFFF1493U},
            {"deepskyblue", 0xFF00BFFFU},
            {"dimgray", 0xFF696969U},
            {"dimgrey", 0xFF696969U},
            {"dodgerblue", 0xFF1E90FFU},
            {"firebrick", 0xFFB22222U},
            {"floralwhite", 0xFFFFFAF0U},
            {"forestgreen", 0xFF228B22U},
            {"fuchsia", 0xFFFF00FFU},
            {"gainsboro", 0xFFDCDCDCU},
            {"ghostwhite", 0xFFF8F8FFU},
            {"gold", 0xFFFFD700U},
            {"goldenrod", 0xFFDAA520U},
            {"gray", 0xFF808080U},
            {"green", 0xFF008000U},
            {"greenyellow", 0xFFADFF2FU},
            {"grey", 0xFF808080U},
            {"honeydew", 0xFFF0FFF0U},
            {"hotpink", 0xFFFF69B4U},
            {"indianred", 0xFFCD5C5CU},
            {"indigo", 0xFF4B0082U},
            {"ivory", 0xFFFFFFF0U},
            {"khaki", 0xFFF0E68CU},
            {"lavender", 0xFFE6E6FAU},
            {"lavenderblush", 0xFFFFF0F5U},
            {"lawngreen", 0xFF7CFC00U},
            {"lemonchiffon", 0xFFFFFACDU},
            {"lightblue", 0xFFADD8E6U},
            {"lightcoral", 0xFFF08080U},
            {"lightcyan", 0xFFE0FFFFU},
            {"lightgoldenrodyellow", 0xFFFAFAD2U},
            {"lightgray", 0xFFD3D3D3U},
            {"lightgreen", 0xFF90EE90U},
            {"lightgrey", 0xFFD3D3D3U},
            {"lightpink", 0xFFFFB6C1U},
            {"lightsalmon", 0xFFFFA07AU},
            {"lightseagreen", 0xFF20B2AAU},
            {"lightskyblue", 0xFF87CEFAU},
            {"lightslategray", 0xFF778899U},
            {"lightslategrey", 0xFF778899U},
            {"lightsteelblue", 0xFFB0C4DEU},
            {"lightyellow", 0xFFFFFFE0U},
            {"lime", 0xFF00FF00U},
            {"limegreen", 0xFF32CD32U},
            {"linen", 0xFFFAF0E6U},
            {"magenta", 0xFFFF00FFU},
            {"maroon", 0xFF800000U},
            {"mediumaquamarine", 0xFF66CDAAU},
            {"mediumblue", 0xFF0000CDU},
            {"mediumorchid", 0xFFBA55D3U},
            {"mediumpurple", 0xFF9370DBU},
            {"mediumseagreen", 0xFF3CB371U},
            {"mediumslateblue", 0xFF7B68EEU},
            {"mediumspringgreen", 0xFF00FA9AU},
            {"mediumturquoise", 0xFF48D1CCU},
            {"mediumvioletred", 0xFFC71585U},
            {"midnightblue", 0xFF191970U},
            {"mintcream", 0xFFF5FFFAU},
            {"mistyrose", 0xFFFFE4E1U},
            {"moccasin", 0xFFFFE4B5U},
            {"navajowhite", 0xFFFFDEADU},
            {"navy", 0xFF000080U},
            {"oldlace", 0xFFFDF5E6U},
            {"olive", 0xFF808000U},
            {"olivedrab", 0xFF6B8E23U},
            {"orange", 0xFFFFA500U},
            {"orangered", 0xFFFF4500U},
            {"orchid", 0xFFDA70D6U},
            {"palegoldenrod", 0xFFEEE8AAU},
            {"palegreen", 0xFF98FB98U},
            {"paleturquoise", 0xFFAFEEEEU},
            {"palevioletred", 0xFFDB7093U},
            {"papayawhip", 0xFFFFEFD5U},
            {"peachpuff", 0xFFFFDAB9U},
            {"peru", 0xFFCD853FU},
            {"pink", 0xFFFFC0CBU},
            {"plum", 0xFFDDA0DDU},
            {"powderblue", 0xFFB0E0E6U},
            {"purple", 0xFF800080U},
            {"rebeccapurple", 0xFF663399U},
            {"red", 0xFFFF0000U},
            {"rosybrown", 0xFFBC8F8FU},
            {"royalblue", 0xFF4169E1U},
            {"saddlebrown", 0xFF8B4513U},
            {"salmon", 0xFFFA8072U},
            {"sandybrown", 0xFFF4A460U},
            {"seagreen", 0xFF2E8B57U},
            {"seashell", 0xFFFFF5EEU},
            {"sienna", 0xFFA0522DU},
            {"silver", 0xFFC0C0C0U},
            {"skyblue", 0xFF87CEEBU},
            {"slateblue", 0xFF6A5ACDU},
            {"slategray", 0xFF708090U},
            {"slategrey", 0xFF708090U},
            {"snow", 0xFFFFFAFAU},
            {"springgreen", 0xFF00FF7FU},
            {"steelblue", 0xFF4682B4U},
            {"tan", 0xFFD2B48CU},
            {"teal", 0xFF008080U},
            {"thistle", 0xFFD8BFD8U},
            {"tomato", 0xFFFF6347U},
            {"turquoise", 0xFF40E0D0U},
            {"violet", 0xFFEE82EEU},
            {"wheat", 0xFFF5DEB3U},
            {"white", 0xFFFFFFFFU},
            {"whitesmoke", 0xFFF5F5F5U},
            {"yellow", 0xFFFFFF00U},
            {"yellowgreen", 0xFF9ACD32U},
        }};
    } // namespace

    std::uint32_t color::to_argb() const noexcept
    {
        return (static_cast<std::uint32_t>(clamp_byte(a)) << 24U) |
               (static_cast<std::uint32_t>(clamp_byte(r)) << 16U) |
               (static_cast<std::uint32_t>(clamp_byte(g)) << 8U) |
               static_cast<std::uint32_t>(clamp_byte(b));
    }

    std::string color::to_hex(bool include_alpha) const
    {
        if (include_alpha)
        {
            return std::format("#{:02X}{:02X}{:02X}{:02X}", clamp_byte(a), clamp_byte(r), clamp_byte(g), clamp_byte(b));
        }
        return std::format("#{:02X}{:02X}{:02X}", clamp_byte(r), clamp_byte(g), clamp_byte(b));
    }

    std::optional<color> color::from_hsva(float h, float s, float v, float alpha) noexcept
    {
        if (!std::isfinite(h) || !std::isfinite(s) || !std::isfinite(v) || !std::isfinite(alpha))
        {
            return std::nullopt;
        }
        h = std::fmod(h, 1.0F);
        if (h < 0.0F)
        {
            h += 1.0F;
        }
        s = std::clamp(s, 0.0F, 1.0F);
        v = std::clamp(v, 0.0F, 1.0F);
        alpha = std::clamp(alpha, 0.0F, 1.0F);

        const float h6 = h * 6.0F;
        const int range = static_cast<int>(std::floor(h6)) % 6;
        const float f = h6 - std::floor(h6);
        const float p = v * (1.0F - s);
        const float q = v * (1.0F - f * s);
        const float t = v * (1.0F - (1.0F - f) * s);
        switch (range)
        {
            case 0: return color{v, t, p, alpha};
            case 1: return color{q, v, p, alpha};
            case 2: return color{p, v, t, alpha};
            case 3: return color{p, q, v, alpha};
            case 4: return color{t, p, v, alpha};
            default: return color{v, p, q, alpha};
        }
    }

    std::optional<color> color::from_hsla(float h, float s, float l, float alpha) noexcept
    {
        if (!std::isfinite(h) || !std::isfinite(s) || !std::isfinite(l) || !std::isfinite(alpha))
        {
            return std::nullopt;
        }
        h = std::fmod(h, 1.0F);
        if (h < 0.0F)
        {
            h += 1.0F;
        }
        s = std::clamp(s, 0.0F, 1.0F);
        l = std::clamp(l, 0.0F, 1.0F);
        alpha = std::clamp(alpha, 0.0F, 1.0F);

        if (s == 0.0F)
        {
            return color{l, l, l, alpha};
        }
        const auto hue_to_rgb = [](float p, float q, float t) {
            if (t < 0.0F)
            {
                t += 1.0F;
            }
            if (t > 1.0F)
            {
                t -= 1.0F;
            }
            if (t < 1.0F / 6.0F)
            {
                return p + (q - p) * 6.0F * t;
            }
            if (t < 0.5F)
            {
                return q;
            }
            if (t < 2.0F / 3.0F)
            {
                return p + (q - p) * (2.0F / 3.0F - t) * 6.0F;
            }
            return p;
        };
        const float q = l < 0.5F ? l * (1.0F + s) : l + s - l * s;
        const float p = 2.0F * l - q;
        return color{hue_to_rgb(p, q, h + 1.0F / 3.0F), hue_to_rgb(p, q, h), hue_to_rgb(p, q, h - 1.0F / 3.0F),
                     alpha};
    }

    std::optional<color> color::try_parse(std::string_view text)
    {
        text = trim(text);
        if (text.empty())
        {
            return std::nullopt;
        }

        if (text.front() == '#')
        {
            const std::string_view hex = text.substr(1);
            if (hex.size() == 3)
            {
                const auto r0 = hex_nibble(hex[0]);
                const auto g0 = hex_nibble(hex[1]);
                const auto b0 = hex_nibble(hex[2]);
                if (!r0 || !g0 || !b0)
                {
                    return std::nullopt;
                }
                return from_rgba_u8(static_cast<std::uint8_t>(*r0 * 17U), static_cast<std::uint8_t>(*g0 * 17U),
                                    static_cast<std::uint8_t>(*b0 * 17U));
            }
            if (hex.size() == 4)
            {
                const auto a0 = hex_nibble(hex[0]);
                const auto r0 = hex_nibble(hex[1]);
                const auto g0 = hex_nibble(hex[2]);
                const auto b0 = hex_nibble(hex[3]);
                if (!a0 || !r0 || !g0 || !b0)
                {
                    return std::nullopt;
                }
                return from_rgba_u8(static_cast<std::uint8_t>(*r0 * 17U), static_cast<std::uint8_t>(*g0 * 17U),
                                    static_cast<std::uint8_t>(*b0 * 17U), static_cast<std::uint8_t>(*a0 * 17U));
            }
            if (hex.size() == 6)
            {
                const auto rb = hex_byte(hex[0], hex[1]);
                const auto gb = hex_byte(hex[2], hex[3]);
                const auto bb = hex_byte(hex[4], hex[5]);
                if (!rb || !gb || !bb)
                {
                    return std::nullopt;
                }
                return from_rgba_u8(*rb, *gb, *bb);
            }
            if (hex.size() == 8)
            {
                const auto ab = hex_byte(hex[0], hex[1]);
                const auto rb = hex_byte(hex[2], hex[3]);
                const auto gb = hex_byte(hex[4], hex[5]);
                const auto bb = hex_byte(hex[6], hex[7]);
                if (!ab || !rb || !gb || !bb)
                {
                    return std::nullopt;
                }
                return from_rgba_u8(*rb, *gb, *bb, *ab);
            }
            return std::nullopt;
        }

        // Strict functional notation: exact function name right before '(' and nothing after ')'.
        if (const auto open = text.find('('); open != std::string_view::npos)
        {
            if (text.back() != ')')
            {
                return std::nullopt;
            }
            const std::string_view fn = trim(text.substr(0, open));
            const std::string_view inner = text.substr(open + 1, text.size() - open - 2);
            std::vector<std::string_view> args;

            if (equals_ci(fn, "rgb") && split_fn_args(inner, args, 3))
            {
                const auto rv = parse_channel_or_pct(args[0], true);
                const auto gv = parse_channel_or_pct(args[1], true);
                const auto bv = parse_channel_or_pct(args[2], true);
                if (!rv || !gv || !bv)
                {
                    return std::nullopt;
                }
                return color{*rv, *gv, *bv, 1.0F};
            }
            if (equals_ci(fn, "rgba") && split_fn_args(inner, args, 4))
            {
                const auto rv = parse_channel_or_pct(args[0], true);
                const auto gv = parse_channel_or_pct(args[1], true);
                const auto bv = parse_channel_or_pct(args[2], true);
                const auto av = parse_channel_or_pct(args[3], false);
                if (!rv || !gv || !bv || !av)
                {
                    return std::nullopt;
                }
                return color{*rv, *gv, *bv, *av};
            }
            if (equals_ci(fn, "hsl") && split_fn_args(inner, args, 3))
            {
                const auto hv = parse_finite_float(args[0]);
                const auto sv = parse_channel_or_pct(args[1], false);
                const auto lv = parse_channel_or_pct(args[2], false);
                if (!hv || !sv || !lv)
                {
                    return std::nullopt;
                }
                return from_hsla(*hv / 360.0F, *sv, *lv, 1.0F);
            }
            if (equals_ci(fn, "hsla") && split_fn_args(inner, args, 4))
            {
                const auto hv = parse_finite_float(args[0]);
                const auto sv = parse_channel_or_pct(args[1], false);
                const auto lv = parse_channel_or_pct(args[2], false);
                const auto av = parse_channel_or_pct(args[3], false);
                if (!hv || !sv || !lv || !av)
                {
                    return std::nullopt;
                }
                return from_hsla(*hv / 360.0F, *sv, *lv, *av);
            }
            if (equals_ci(fn, "hsv") && split_fn_args(inner, args, 3))
            {
                const auto hv = parse_finite_float(args[0]);
                const auto sv = parse_channel_or_pct(args[1], false);
                const auto vv = parse_channel_or_pct(args[2], false);
                if (!hv || !sv || !vv)
                {
                    return std::nullopt;
                }
                return from_hsva(*hv / 360.0F, *sv, *vv, 1.0F);
            }
            return std::nullopt;
        }

        for (const auto& entry : k_named_colors)
        {
            if (equals_ci(text, entry.name))
            {
                return from_argb(entry.argb);
            }
        }
        return std::nullopt;
    }

    color color::parse(std::string_view text)
    {
        if (const auto c = try_parse(text))
        {
            return *c;
        }
        throw std::invalid_argument("Invalid color string");
    }
} // namespace natui::gfx
