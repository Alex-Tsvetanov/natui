#pragma once

#include <cctype>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace natui::devflow::detail
{
    inline void append_json_escaped(std::string& out, std::string_view s)
    {
        out.push_back('"');
        for (const char ch : s)
        {
            const auto u = static_cast<unsigned char>(ch);
            switch (ch)
            {
                case '"':
                    out.append("\\\"");
                    break;
                case '\\':
                    out.append("\\\\");
                    break;
                case '\b':
                    out.append("\\b");
                    break;
                case '\f':
                    out.append("\\f");
                    break;
                case '\n':
                    out.append("\\n");
                    break;
                case '\r':
                    out.append("\\r");
                    break;
                case '\t':
                    out.append("\\t");
                    break;
                default:
                    if (u < 0x20U)
                    {
                        out.append(std::format("\\u{:04x}", static_cast<unsigned int>(u)));
                    }
                    else
                    {
                        out.push_back(ch);
                    }
                    break;
            }
        }
        out.push_back('"');
    }

    inline void skip_ws(std::string_view s, std::size_t& pos) noexcept
    {
        while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\r' || s[pos] == '\n'))
        {
            ++pos;
        }
    }

    inline bool parse_json_string(std::string_view s, std::size_t& pos, std::string& out)
    {
        if (pos >= s.size() || s[pos] != '"')
        {
            return false;
        }
        ++pos;
        out.clear();
        while (pos < s.size())
        {
            const char c = s[pos++];
            if (c == '"')
            {
                return true;
            }
            if (static_cast<unsigned char>(c) < 0x20U)
            {
                return false;
            }
            if (c != '\\')
            {
                out.push_back(c);
                continue;
            }
            if (pos >= s.size())
            {
                return false;
            }
            const char esc = s[pos++];
            switch (esc)
            {
                case '"':
                    out.push_back('"');
                    break;
                case '\\':
                    out.push_back('\\');
                    break;
                case '/':
                    out.push_back('/');
                    break;
                case 'b':
                    out.push_back('\b');
                    break;
                case 'f':
                    out.push_back('\f');
                    break;
                case 'n':
                    out.push_back('\n');
                    break;
                case 'r':
                    out.push_back('\r');
                    break;
                case 't':
                    out.push_back('\t');
                    break;
                case 'u':
                {
                    if (pos + 4 > s.size())
                    {
                        return false;
                    }
                    std::uint32_t cp = 0;
                    for (int i = 0; i < 4; ++i)
                    {
                        const char h = s[pos++];
                        cp <<= 4U;
                        if (h >= '0' && h <= '9')
                        {
                            cp |= static_cast<std::uint32_t>(h - '0');
                        }
                        else if (h >= 'a' && h <= 'f')
                        {
                            cp |= static_cast<std::uint32_t>(h - 'a' + 10);
                        }
                        else if (h >= 'A' && h <= 'F')
                        {
                            cp |= static_cast<std::uint32_t>(h - 'A' + 10);
                        }
                        else
                        {
                            return false;
                        }
                    }
                    if (cp <= 0x7FU)
                    {
                        out.push_back(static_cast<char>(cp));
                    }
                    else if (cp <= 0x7FFU)
                    {
                        out.push_back(static_cast<char>(0xC0U | (cp >> 6U)));
                        out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
                    }
                    else
                    {
                        if (cp >= 0xD800U && cp <= 0xDFFFU)
                        {
                            return false;
                        }
                        out.push_back(static_cast<char>(0xE0U | (cp >> 12U)));
                        out.push_back(static_cast<char>(0x80U | ((cp >> 6U) & 0x3FU)));
                        out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
                    }
                    break;
                }
                default:
                    return false;
            }
        }
        return false;
    }

    /// Parses a flat JSON object `{ "k": "v" | integer | bool, ... }`.
    /// Rejects non-objects, malformed syntax, or trailing tokens.
    inline bool parse_json_flat_object(std::string_view json, std::vector<std::pair<std::string, std::string>>& fields)
    {
        fields.clear();
        std::size_t pos = 0;
        skip_ws(json, pos);
        if (pos >= json.size() || json[pos] != '{')
        {
            return false;
        }
        ++pos;
        skip_ws(json, pos);
        if (pos < json.size() && json[pos] == '}')
        {
            ++pos;
            skip_ws(json, pos);
            return pos == json.size();
        }
        while (pos < json.size())
        {
            skip_ws(json, pos);
            std::string key;
            if (!parse_json_string(json, pos, key))
            {
                return false;
            }
            skip_ws(json, pos);
            if (pos >= json.size() || json[pos] != ':')
            {
                return false;
            }
            ++pos;
            skip_ws(json, pos);
            if (pos >= json.size())
            {
                return false;
            }
            std::string val;
            if (json[pos] == '"')
            {
                if (!parse_json_string(json, pos, val))
                {
                    return false;
                }
            }
            else
            {
                const std::size_t start = pos;
                while (pos < json.size() && json[pos] != ',' && json[pos] != '}' && json[pos] != ' ' &&
                       json[pos] != '\t' && json[pos] != '\r' && json[pos] != '\n')
                {
                    ++pos;
                }
                val.assign(json.substr(start, pos - start));
                if (val.empty())
                {
                    return false;
                }
            }
            fields.emplace_back(std::move(key), std::move(val));
            skip_ws(json, pos);
            if (pos >= json.size())
            {
                return false;
            }
            if (json[pos] == ',')
            {
                ++pos;
                continue;
            }
            if (json[pos] == '}')
            {
                ++pos;
                skip_ws(json, pos);
                return pos == json.size();
            }
            return false;
        }
        return false;
    }

    [[nodiscard]] inline std::optional<std::string_view> find_json_field(
        const std::vector<std::pair<std::string, std::string>>& fields, std::string_view key) noexcept
    {
        for (const auto& [k, v] : fields)
        {
            if (k == key)
            {
                return std::string_view{v};
            }
        }
        return std::nullopt;
    }
} // namespace natui::devflow::detail
