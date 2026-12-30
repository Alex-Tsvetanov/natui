#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>

namespace natui::core
{
    using format_arg = std::variant<std::monostate, bool, std::int64_t, double, std::string>;

    /// .NET-compatible StringFormat formatter ({0}, {0:F2}, {0:N0}, {0:C}, {0:P}, {0:X}, {0:000}, {0,10}, {{, }}).
    /// Overflow-safe index parsing, O(N) zero-padding, finite-float safe.
    [[nodiscard]] std::optional<std::string> try_format_dotnet(std::string_view fmt, std::span<const format_arg> args);
} // namespace natui::core
