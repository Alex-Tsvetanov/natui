#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace natui::gfx
{
    struct color
    {
        float r = 0.0F;
        float g = 0.0F;
        float b = 0.0F;
        float a = 1.0F;

        constexpr color() noexcept = default;
        constexpr color(float red, float green, float blue, float alpha = 1.0F) noexcept
            : r(red), g(green), b(blue), a(alpha)
        {
        }

        [[nodiscard]] static constexpr color from_rgba_u8(std::uint8_t red, std::uint8_t green, std::uint8_t blue,
                                                          std::uint8_t alpha = 255) noexcept
        {
            return {static_cast<float>(red) / 255.0F, static_cast<float>(green) / 255.0F,
                    static_cast<float>(blue) / 255.0F, static_cast<float>(alpha) / 255.0F};
        }

        [[nodiscard]] static constexpr color from_argb(std::uint32_t argb) noexcept
        {
            return from_rgba_u8(static_cast<std::uint8_t>((argb >> 16U) & 0xFFU),
                                static_cast<std::uint8_t>((argb >> 8U) & 0xFFU),
                                static_cast<std::uint8_t>(argb & 0xFFU),
                                static_cast<std::uint8_t>((argb >> 24U) & 0xFFU));
        }

        [[nodiscard]] std::uint32_t to_argb() const noexcept;
        [[nodiscard]] std::string to_hex(bool include_alpha = false) const;

        [[nodiscard]] static std::optional<color> try_parse(std::string_view text);
        [[nodiscard]] static color parse(std::string_view text);

        [[nodiscard]] static std::optional<color> from_hsva(float h, float s, float v, float alpha = 1.0F) noexcept;
        [[nodiscard]] static std::optional<color> from_hsla(float h, float s, float l, float alpha = 1.0F) noexcept;

        friend constexpr bool operator==(color, color) noexcept = default;
    };

    namespace colors
    {
        inline constexpr color transparent{0.0F, 0.0F, 0.0F, 0.0F};
        inline constexpr color black{0.0F, 0.0F, 0.0F, 1.0F};
        inline constexpr color white{1.0F, 1.0F, 1.0F, 1.0F};
        inline constexpr color red{1.0F, 0.0F, 0.0F, 1.0F};
        inline constexpr color green{0.0F, 0.5019608F, 0.0F, 1.0F};
        inline constexpr color blue{0.0F, 0.0F, 1.0F, 1.0F};
        inline constexpr color yellow{1.0F, 1.0F, 0.0F, 1.0F};
        inline constexpr color cyan{0.0F, 1.0F, 1.0F, 1.0F};
        inline constexpr color magenta{1.0F, 0.0F, 1.0F, 1.0F};
        inline constexpr color gray{0.5019608F, 0.5019608F, 0.5019608F, 1.0F};
        inline constexpr color light_gray{0.827451F, 0.827451F, 0.827451F, 1.0F};
        inline constexpr color dark_gray{0.6627451F, 0.6627451F, 0.6627451F, 1.0F};
        inline constexpr color orange{1.0F, 0.6470588F, 0.0F, 1.0F};
        inline constexpr color purple{0.5019608F, 0.0F, 0.5019608F, 1.0F};
        inline constexpr color cornflower_blue = color::from_argb(0xFF6495ED);
        inline constexpr color midnight_blue = color::from_argb(0xFF191970);
    } // namespace colors
} // namespace natui::gfx
