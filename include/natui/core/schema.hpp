#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include "natui/core/prop_value.hpp"
#include "natui/ui/schema_defs.hpp"

namespace natui::core
{
    enum class control_kind : std::uint8_t
    {
#define NATUI_ENUM_CTL(cpp_id, xaml_name, is_container, content_prop) cpp_id,
        NATUI_SCHEMA_CONTROLS(NATUI_ENUM_CTL)
#undef NATUI_ENUM_CTL
        count_
    };

    enum class prop_id : std::uint8_t
    {
#define NATUI_ENUM_PROP(cpp_id, xaml_name, val_kind, cpp_type, default_expr, flags) cpp_id,
        NATUI_SCHEMA_PROPERTIES(NATUI_ENUM_PROP)
#undef NATUI_ENUM_PROP
        count_
    };

    enum class event_id : std::uint8_t
    {
#define NATUI_ENUM_EVT(cpp_id, xaml_name) cpp_id,
        NATUI_SCHEMA_EVENTS(NATUI_ENUM_EVT)
#undef NATUI_ENUM_EVT
        count_
    };

    struct prop_dirty_mask
    {
        std::array<std::uint64_t, 4> words{};

        [[nodiscard]] constexpr bool any() const noexcept
        {
            return (words[0] | words[1] | words[2] | words[3]) != 0ULL;
        }
        [[nodiscard]] constexpr bool none() const noexcept
        {
            return !any();
        }
        [[nodiscard]] constexpr bool test(prop_id id) const noexcept
        {
            const auto idx = static_cast<std::size_t>(id);
            return idx < 256U && ((words[idx >> 6U] & (1ULL << (idx & 63U))) != 0ULL);
        }
        constexpr void set(prop_id id) noexcept
        {
            const auto idx = static_cast<std::size_t>(id);
            if (idx < 256U)
            {
                words[idx >> 6U] |= (1ULL << (idx & 63U));
            }
        }
        constexpr void reset(prop_id id) noexcept
        {
            const auto idx = static_cast<std::size_t>(id);
            if (idx < 256U)
            {
                words[idx >> 6U] &= ~(1ULL << (idx & 63U));
            }
        }
        constexpr prop_dirty_mask& operator|=(const prop_dirty_mask& other) noexcept
        {
            for (std::size_t i = 0; i < 4; ++i)
            {
                words[i] |= other.words[i];
            }
            return *this;
        }
        constexpr prop_dirty_mask& operator&=(const prop_dirty_mask& other) noexcept
        {
            for (std::size_t i = 0; i < 4; ++i)
            {
                words[i] &= other.words[i];
            }
            return *this;
        }
        [[nodiscard]] constexpr prop_dirty_mask operator|(const prop_dirty_mask& other) const noexcept
        {
            auto copy = *this;
            copy |= other;
            return copy;
        }
        [[nodiscard]] constexpr prop_dirty_mask operator&(const prop_dirty_mask& other) const noexcept
        {
            auto copy = *this;
            copy &= other;
            return copy;
        }
        [[nodiscard]] constexpr prop_dirty_mask operator~() const noexcept
        {
            return {{{~words[0], ~words[1], ~words[2], ~words[3]}}};
        }
        [[nodiscard]] friend constexpr bool operator==(const prop_dirty_mask&, const prop_dirty_mask&) noexcept =
            default;
    };

    static_assert(static_cast<std::size_t>(prop_id::count_) <= 256,
                  "prop_id fits directly inside 256-bit prop_dirty_mask");

    inline constexpr std::uint32_t k_flag_none = 0;
    inline constexpr std::uint32_t k_flag_read_only = 1U << 0U;
    inline constexpr std::uint32_t k_flag_affects_measure = 1U << 1U;
    inline constexpr std::uint32_t k_flag_affects_arrange = 1U << 2U;
    inline constexpr std::uint32_t k_flag_affects_paint = 1U << 3U;

    struct control_descriptor
    {
        control_kind kind;
        std::string_view cpp_name;
        std::string_view xaml_name;
        bool is_container;
        std::string_view content_property;
    };

    struct property_descriptor
    {
        prop_id id;
        std::string_view cpp_name;
        std::string_view xaml_name;
        prop_val_kind kind;
        std::uint32_t flags;
    };

    struct event_descriptor
    {
        event_id id;
        std::string_view cpp_name;
        std::string_view xaml_name;
    };

    [[nodiscard]] constexpr prop_dirty_mask prop_bit(prop_id id) noexcept
    {
        prop_dirty_mask mask;
        mask.set(id);
        return mask;
    }

    [[nodiscard]] const control_descriptor& describe(control_kind kind) noexcept;
    [[nodiscard]] const property_descriptor& describe(prop_id id) noexcept;
    [[nodiscard]] const event_descriptor& describe(event_id id) noexcept;

    [[nodiscard]] std::optional<control_kind> find_control_by_xaml(std::string_view xaml_name) noexcept;
    [[nodiscard]] std::optional<prop_id> find_prop_by_xaml(std::string_view xaml_name) noexcept;
    [[nodiscard]] std::optional<prop_id> find_prop_by_cpp(std::string_view cpp_name) noexcept;
    [[nodiscard]] std::optional<event_id> find_event_by_xaml(std::string_view xaml_name) noexcept;

    [[nodiscard]] const prop_value& default_prop_value(prop_id id) noexcept;
    [[nodiscard]] std::span<const control_descriptor> all_controls() noexcept;
    [[nodiscard]] std::span<const property_descriptor> all_properties() noexcept;
} // namespace natui::core
