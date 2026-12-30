#include "markup.hpp"

#include <cctype>

namespace natui::xamlc
{
    namespace
    {
        [[nodiscard]] std::string_view trim_ws(std::string_view s) noexcept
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

        [[nodiscard]] std::optional<std::string_view> find_closing_brace(std::string_view s)
        {
            if (s.empty() || s.front() != '{')
            {
                return std::nullopt;
            }
            int depth = 0;
            bool in_single = false;
            bool in_double = false;
            bool escaped = false;
            for (std::size_t i = 0; i < s.size(); ++i)
            {
                const char c = s[i];
                if (escaped)
                {
                    escaped = false;
                    continue;
                }
                if (c == '\\' && (in_single || in_double))
                {
                    escaped = true;
                    continue;
                }
                if (c == '\'' && !in_double)
                {
                    in_single = !in_single;
                    continue;
                }
                if (c == '"' && !in_single)
                {
                    in_double = !in_double;
                    continue;
                }
                if (!in_single && !in_double)
                {
                    if (c == '{')
                    {
                        ++depth;
                    }
                    else if (c == '}')
                    {
                        --depth;
                        if (depth == 0)
                        {
                            return s.substr(0, i + 1);
                        }
                    }
                }
            }
            return std::nullopt;
        }

        [[nodiscard]] std::string unquote_value(std::string_view v)
        {
            v = trim_ws(v);
            if (v.size() >= 2 && ((v.front() == '\'' && v.back() == '\'') || (v.front() == '"' && v.back() == '"')))
            {
                return std::string(v.substr(1, v.size() - 2));
            }
            return std::string(v);
        }

        [[nodiscard]] bool split_top_level_commas(std::string_view body, std::vector<std::string_view>& parts)
        {
            parts.clear();
            int brace_depth = 0;
            bool in_single = false;
            bool in_double = false;
            bool escaped = false;
            std::size_t start = 0;
            for (std::size_t i = 0; i < body.size(); ++i)
            {
                const char c = body[i];
                if (escaped)
                {
                    escaped = false;
                    continue;
                }
                if (c == '\\' && (in_single || in_double))
                {
                    escaped = true;
                    continue;
                }
                if (c == '\'' && !in_double)
                {
                    in_single = !in_single;
                    continue;
                }
                if (c == '"' && !in_single)
                {
                    in_double = !in_double;
                    continue;
                }
                if (!in_single && !in_double)
                {
                    if (c == '{')
                    {
                        ++brace_depth;
                    }
                    else if (c == '}')
                    {
                        --brace_depth;
                        if (brace_depth < 0)
                        {
                            return false;
                        }
                    }
                    else if (c == ',' && brace_depth == 0)
                    {
                        parts.push_back(trim_ws(body.substr(start, i - start)));
                        start = i + 1;
                    }
                }
            }
            if (brace_depth != 0 || in_single || in_double)
            {
                return false;
            }
            const std::string_view tail = trim_ws(body.substr(start));
            if (!tail.empty() || !parts.empty())
            {
                parts.push_back(tail);
            }
            return true;
        }

        [[nodiscard]] std::optional<std::size_t> find_top_level_equals(std::string_view seg) noexcept
        {
            int brace_depth = 0;
            bool in_single = false;
            bool in_double = false;
            for (std::size_t i = 0; i < seg.size(); ++i)
            {
                const char c = seg[i];
                if (c == '\'' && !in_double)
                {
                    in_single = !in_single;
                    continue;
                }
                if (c == '"' && !in_single)
                {
                    in_double = !in_double;
                    continue;
                }
                if (!in_single && !in_double)
                {
                    if (c == '{')
                    {
                        ++brace_depth;
                    }
                    else if (c == '}')
                    {
                        --brace_depth;
                    }
                    else if (c == '=' && brace_depth == 0)
                    {
                        return i;
                    }
                }
            }
            return std::nullopt;
        }
    } // namespace

    std::shared_ptr<const markup_expr> markup_expr::find_arg(std::string_view key) const noexcept
    {
        for (const auto& [k, v] : named_args)
        {
            if (k == key)
            {
                return v;
            }
        }
        return nullptr;
    }

    markup_parse_result parse_markup_value(std::string_view raw, std::size_t depth)
    {
        if (depth > k_max_markup_depth)
        {
            return {.expr = nullptr, .error = "Markup extension exceeds maximum nesting depth (32)"};
        }

        const std::string_view trimmed = trim_ws(raw);
        if (trimmed.starts_with("{}"))
        {
            auto lit = std::make_shared<markup_expr>();
            lit->kind = markup_kind::literal;
            lit->literal_text = std::string(trimmed.substr(2));
            return {.expr = lit, .error = {}};
        }

        if (!trimmed.starts_with('{'))
        {
            auto lit = std::make_shared<markup_expr>();
            lit->kind = markup_kind::literal;
            lit->literal_text = std::string(raw);
            return {.expr = lit, .error = {}};
        }

        const auto full = find_closing_brace(trimmed);
        if (!full.has_value() || full->size() != trimmed.size())
        {
            return {.expr = nullptr, .error = "Malformed markup extension braces"};
        }

        const std::string_view inner = trim_ws(full->substr(1, full->size() - 2));
        if (inner.empty())
        {
            return {.expr = nullptr, .error = "Empty markup extension"};
        }

        std::size_t name_end = 0;
        while (name_end < inner.size() && std::isspace(static_cast<unsigned char>(inner[name_end])) == 0 &&
               inner[name_end] != ',')
        {
            ++name_end;
        }
        const std::string_view ext_name = inner.substr(0, name_end);
        const std::string_view rest = trim_ws(inner.substr(name_end));

        auto expr = std::make_shared<markup_expr>();
        if (ext_name == "Binding")
        {
            expr->kind = markup_kind::binding;
        }
        else if (ext_name == "StaticResource")
        {
            expr->kind = markup_kind::static_resource;
        }
        else if (ext_name == "DynamicResource")
        {
            expr->kind = markup_kind::dynamic_resource;
        }
        else if (ext_name == "AppThemeBinding")
        {
            expr->kind = markup_kind::app_theme_binding;
        }
        else if (ext_name == "RelativeSource")
        {
            expr->kind = markup_kind::relative_source;
        }
        else if (ext_name == "OnPlatform")
        {
            expr->kind = markup_kind::on_platform;
        }
        else if (ext_name == "OnIdiom")
        {
            expr->kind = markup_kind::on_idiom;
        }
        else if (ext_name == "x:Static")
        {
            expr->kind = markup_kind::x_static;
        }
        else if (ext_name == "x:Null")
        {
            expr->kind = markup_kind::x_null;
        }
        else
        {
            return {.expr = nullptr, .error = "Unsupported markup extension: " + std::string(ext_name)};
        }

        if (!rest.empty())
        {
            std::vector<std::string_view> segments;
            if (!split_top_level_commas(rest, segments))
            {
                return {.expr = nullptr, .error = "Malformed arguments in markup extension: " + std::string(ext_name)};
            }
            bool first = true;
            for (const std::string_view seg : segments)
            {
                if (seg.empty())
                {
                    return {.expr = nullptr, .error = "Empty argument segment in markup extension"};
                }
                const auto eq = find_top_level_equals(seg);
                if (!eq.has_value())
                {
                    if (!first)
                    {
                        return {.expr = nullptr, .error = "Unexpected positional argument after named argument"};
                    }
                    expr->positional_arg = unquote_value(seg);
                }
                else
                {
                    const std::string_view k = trim_ws(seg.substr(0, *eq));
                    const std::string_view v = trim_ws(seg.substr(*eq + 1));
                    if (k.empty() || v.empty())
                    {
                        return {.expr = nullptr, .error = "Malformed key=value argument in markup extension"};
                    }
                    const std::string_view unquoted_raw =
                        (v.size() >= 2 && ((v.front() == '\'' && v.back() == '\'') ||
                                            (v.front() == '"' && v.back() == '"')))
                            ? v.substr(1, v.size() - 2)
                            : v;
                    if (v.starts_with('{'))
                    {
                        auto sub = parse_markup_value(v, depth + 1);
                        if (!sub.ok())
                        {
                            return sub;
                        }
                        expr->named_args.emplace_back(std::string(k), std::move(sub.expr));
                    }
                    else
                    {
                        auto lit = std::make_shared<markup_expr>();
                        lit->kind = markup_kind::literal;
                        lit->literal_text = std::string(unquoted_raw);
                        expr->named_args.emplace_back(std::string(k), std::move(lit));
                    }
                }
                first = false;
            }
        }

        return {.expr = expr, .error = {}};
    }
} // namespace natui::xamlc
