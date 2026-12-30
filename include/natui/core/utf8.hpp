#pragma once

#include <cstdint>
#include <string_view>

namespace natui::core
{
    /// Strict RFC 3629 UTF-8 validation (rejects overlongs, surrogates U+D800..U+DFFF, > U+10FFFF, truncated sequences).
    [[nodiscard]] constexpr bool is_valid_utf8(std::string_view s) noexcept
    {
        std::size_t i = 0;
        while (i < s.size())
        {
            const auto b0 = static_cast<std::uint8_t>(s[i]);
            if (b0 <= 0x7FU)
            {
                ++i;
                continue;
            }
            if (b0 >= 0xC2U && b0 <= 0xDFU)
            {
                if (i + 1 >= s.size())
                {
                    return false;
                }
                const auto b1 = static_cast<std::uint8_t>(s[i + 1]);
                if ((b1 & 0xC0U) != 0x80U)
                {
                    return false;
                }
                i += 2;
                continue;
            }
            if (b0 >= 0xE0U && b0 <= 0xEFU)
            {
                if (i + 2 >= s.size())
                {
                    return false;
                }
                const auto b1 = static_cast<std::uint8_t>(s[i + 1]);
                const auto b2 = static_cast<std::uint8_t>(s[i + 2]);
                if ((b1 & 0xC0U) != 0x80U || (b2 & 0xC0U) != 0x80U)
                {
                    return false;
                }
                if (b0 == 0xE0U && b1 < 0xA0U)
                {
                    return false; // overlong
                }
                if (b0 == 0xEDU && b1 > 0x9FU)
                {
                    return false; // UTF-16 surrogate
                }
                i += 3;
                continue;
            }
            if (b0 >= 0xF0U && b0 <= 0xF4U)
            {
                if (i + 3 >= s.size())
                {
                    return false;
                }
                const auto b1 = static_cast<std::uint8_t>(s[i + 1]);
                const auto b2 = static_cast<std::uint8_t>(s[i + 2]);
                const auto b3 = static_cast<std::uint8_t>(s[i + 3]);
                if ((b1 & 0xC0U) != 0x80U || (b2 & 0xC0U) != 0x80U || (b3 & 0xC0U) != 0x80U)
                {
                    return false;
                }
                if (b0 == 0xF0U && b1 < 0x90U)
                {
                    return false; // overlong
                }
                if (b0 == 0xF4U && b1 > 0x8FU)
                {
                    return false; // > U+10FFFF
                }
                i += 4;
                continue;
            }
            return false;
        }
        return true;
    }

    [[nodiscard]] constexpr bool contains_nul(std::string_view s) noexcept
    {
        return s.contains('\0');
    }
} // namespace natui::core
