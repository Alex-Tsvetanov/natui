#pragma once

#include <cstdint>

namespace natui::core
{
    /// Value precedence order matching .NET MAUI SetterSpecificity:
    /// default_value < from_handler < style_implicit < style_explicit < dynamic_resource < binding < manual < trigger < vsm
    struct setter_specificity
    {
        std::uint64_t raw = 0;

        static constexpr std::uint64_t k_handler_bit = 1ULL;
        static constexpr std::uint64_t k_style_base = 1ULL << 16U;
        static constexpr std::uint64_t k_style_mask = 0xFFFULL;
        static constexpr std::uint64_t k_dynamic_resource_bit = 1ULL << 32U;
        static constexpr std::uint64_t k_binding_bit = 1ULL << 40U;
        static constexpr std::uint64_t k_manual_bit = 1ULL << 48U;
        static constexpr std::uint64_t k_trigger_base = 1ULL << 52U;
        static constexpr std::uint64_t k_trigger_mask = 0xFFFULL;
        static constexpr std::uint64_t k_vsm_base = 1ULL << 56U;

        [[nodiscard]] static constexpr setter_specificity default_value() noexcept
        {
            return {0};
        }
        [[nodiscard]] static constexpr setter_specificity from_handler() noexcept
        {
            return {k_handler_bit};
        }
        [[nodiscard]] static constexpr setter_specificity style(std::uint16_t depth) noexcept
        {
            return {k_style_base + static_cast<std::uint64_t>(depth & k_style_mask)};
        }
        [[nodiscard]] static constexpr setter_specificity dynamic_resource() noexcept
        {
            return {k_dynamic_resource_bit};
        }
        [[nodiscard]] static constexpr setter_specificity binding() noexcept
        {
            return {k_binding_bit};
        }
        [[nodiscard]] static constexpr setter_specificity manual() noexcept
        {
            return {k_manual_bit};
        }
        [[nodiscard]] static constexpr setter_specificity trigger(std::uint16_t order = 1) noexcept
        {
            return {k_trigger_base + static_cast<std::uint64_t>(order & k_trigger_mask)};
        }
        [[nodiscard]] static constexpr setter_specificity visual_state(std::uint8_t state = 1) noexcept
        {
            return {k_vsm_base + static_cast<std::uint64_t>(state)};
        }

        [[nodiscard]] constexpr bool is_from_handler() const noexcept
        {
            return raw == k_handler_bit;
        }
        [[nodiscard]] constexpr bool is_default() const noexcept
        {
            return raw == 0;
        }

        friend constexpr auto operator<=>(setter_specificity, setter_specificity) noexcept = default;
        friend constexpr bool operator==(setter_specificity, setter_specificity) noexcept = default;
    };
} // namespace natui::core
