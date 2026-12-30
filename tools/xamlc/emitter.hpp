#pragma once

#include <string>
#include <string_view>

#include "parser.hpp"

namespace natui::xamlc
{
    struct emitted_cpp
    {
        std::string hpp;
        std::string cpp;
        std::string error;

        [[nodiscard]] bool ok() const noexcept
        {
            return error.empty();
        }
    };

    [[nodiscard]] std::string escape_cpp_string(std::string_view s);
    [[nodiscard]] std::string to_snake_case_identifier(std::string_view pascal);
    [[nodiscard]] emitted_cpp emit_cpp(const xaml_document& doc, std::string_view header_include_name);
} // namespace natui::xamlc
