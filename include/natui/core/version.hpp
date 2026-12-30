#pragma once
#include <cstdint>
#include <string_view>

namespace natui::core
{
    inline constexpr std::uint32_t k_version_major = 0;
    inline constexpr std::uint32_t k_version_minor = 1;
    inline constexpr std::uint32_t k_version_patch = 0;

    [[nodiscard]] std::string_view version_string() noexcept;
} // namespace natui::core
