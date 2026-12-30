#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace natui::xamlc
{
    inline constexpr std::size_t k_max_markup_depth = 32;

    enum class markup_kind : std::uint8_t
    {
        literal,
        binding,
        static_resource,
        dynamic_resource,
        app_theme_binding,
        relative_source,
        on_platform,
        on_idiom,
        x_static,
        x_null
    };

    struct markup_expr
    {
        markup_kind kind{markup_kind::literal};
        std::string literal_text;
        std::string positional_arg;
        std::vector<std::pair<std::string, std::shared_ptr<const markup_expr>>> named_args;

        [[nodiscard]] std::shared_ptr<const markup_expr> find_arg(std::string_view key) const noexcept;
    };

    struct markup_parse_result
    {
        std::shared_ptr<const markup_expr> expr;
        std::string error;

        [[nodiscard]] bool ok() const noexcept
        {
            return error.empty() && expr != nullptr;
        }
    };

    /// Parses a XAML attribute string (either a plain literal, escaped `{}` literal, or `{Extension ...}`).
    /// Enforces a hard recursion limit of `k_max_markup_depth` (32).
    [[nodiscard]] markup_parse_result parse_markup_value(std::string_view raw, std::size_t depth = 0);
} // namespace natui::xamlc
