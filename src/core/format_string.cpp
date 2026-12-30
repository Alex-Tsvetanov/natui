#include "natui/core/format_string.hpp"
#include "natui/core/charconv_sv.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>
#include <sstream>

namespace natui::core
{
    namespace
    {
        std::string arg_to_plain_string(const format_arg& arg)
        {
            return std::visit(
                [](const auto& v) -> std::string {
                    using T = std::decay_t<decltype(v)>;
                    if constexpr (std::is_same_v<T, std::monostate>)
                    {
                        return {};
                    }
                    else if constexpr (std::is_same_v<T, bool>)
                    {
                        return v ? "True" : "False";
                    }
                    else if constexpr (std::is_same_v<T, std::int64_t>)
                    {
                        return std::to_string(v);
                    }
                    else if constexpr (std::is_same_v<T, double>)
                    {
                        if (!std::isfinite(v))
                        {
                            return std::isnan(v) ? "NaN" : (v > 0 ? "Infinity" : "-Infinity");
                        }
                        std::ostringstream oss;
                        oss << v;
                        return oss.str();
                    }
                    else
                    {
                        return v;
                    }
                },
                arg);
        }

        std::optional<double> arg_as_double(const format_arg& arg)
        {
            if (const auto* d = std::get_if<double>(&arg))
            {
                return *d;
            }
            if (const auto* i = std::get_if<std::int64_t>(&arg))
            {
                return static_cast<double>(*i);
            }
            return std::nullopt;
        }

        std::string format_with_grouping(std::string_view integer_part)
        {
            if (integer_part.size() <= 3)
            {
                return std::string(integer_part);
            }
            std::string out;
            out.reserve(integer_part.size() + integer_part.size() / 3);
            std::size_t rem = integer_part.size() % 3;
            if (rem == 0)
            {
                rem = 3;
            }
            out.append(integer_part.substr(0, rem));
            for (std::size_t i = rem; i < integer_part.size(); i += 3)
            {
                out.push_back(',');
                out.append(integer_part.substr(i, 3));
            }
            return out;
        }

        std::string format_fixed(double val, int precision, bool group_thousands)
        {
            if (!std::isfinite(val))
            {
                return arg_to_plain_string(val);
            }
            precision = std::clamp(precision, 0, 15);
            std::string raw = std::format("{:.{}f}", val, precision);
            if (!group_thousands)
            {
                return raw;
            }
            std::string prefix;
            std::string_view view = raw;
            if (!view.empty() && view.front() == '-')
            {
                prefix = "-";
                view.remove_prefix(1);
            }
            const auto dot = view.find('.');
            if (dot == std::string_view::npos)
            {
                return prefix + format_with_grouping(view);
            }
            return prefix + format_with_grouping(view.substr(0, dot)) + std::string(view.substr(dot));
        }

        std::string format_arg_spec(const format_arg& arg, std::string_view spec)
        {
            if (spec.empty())
            {
                return arg_to_plain_string(arg);
            }

            const char code = spec.front();
            if ((code == 'F' || code == 'f' || code == 'N' || code == 'n' || code == 'C' || code == 'c' ||
                 code == 'P' || code == 'p') &&
                (spec.size() == 1 || std::isdigit(static_cast<unsigned char>(spec[1])) != 0))
            {
                int prec = 2;
                if (spec.size() > 1)
                {
                    if (!parse_exact_sv(spec.substr(1), prec))
                    {
                        return arg_to_plain_string(arg);
                    }
                }
                const auto num = arg_as_double(arg);
                if (!num.has_value())
                {
                    return arg_to_plain_string(arg);
                }
                if (code == 'F' || code == 'f')
                {
                    return format_fixed(*num, prec, false);
                }
                if (code == 'N' || code == 'n')
                {
                    return format_fixed(*num, prec, true);
                }
                if (code == 'C' || code == 'c')
                {
                    return "$" + format_fixed(*num, prec, true);
                }
                return format_fixed(*num * 100.0, prec, true) + " %";
            }

            if ((code == 'X' || code == 'x' || code == 'D' || code == 'd') &&
                (spec.size() == 1 || std::isdigit(static_cast<unsigned char>(spec[1])) != 0))
            {
                if (const auto* iv = std::get_if<std::int64_t>(&arg))
                {
                    int width = 0;
                    if (spec.size() > 1)
                    {
                        (void)parse_exact_sv(spec.substr(1), width);
                        width = std::clamp(width, 0, 64);
                    }
                    if (code == 'X' || code == 'x')
                    {
                        const auto uval = static_cast<std::uint64_t>(*iv);
                        std::string hex = (code == 'X') ? std::format("{:X}", uval) : std::format("{:x}", uval);
                        if (hex.size() < static_cast<std::size_t>(width))
                        {
                            hex.insert(0, static_cast<std::size_t>(width) - hex.size(), '0');
                        }
                        return hex;
                    }
                    const bool neg = *iv < 0;
                    const std::uint64_t mag = neg ? static_cast<std::uint64_t>(-(*iv + 1)) + 1ULL
                                                  : static_cast<std::uint64_t>(*iv);
                    std::string dec = std::to_string(mag);
                    if (dec.size() < static_cast<std::size_t>(width))
                    {
                        dec.insert(0, static_cast<std::size_t>(width) - dec.size(), '0');
                    }
                    return neg ? ("-" + dec) : dec;
                }
            }

            // All-zero custom numeric specifier e.g. "000" -> O(N) pad
            const bool all_zeros = std::ranges::all_of(spec, [](char c) { return c == '0'; });
            if (all_zeros)
            {
                std::string s = arg_to_plain_string(arg);
                std::string sign;
                if (!s.empty() && s.front() == '-')
                {
                    sign = "-";
                    s.erase(s.begin());
                }
                const bool digits_only = !s.empty() && std::ranges::all_of(s, [](unsigned char ch) {
                    return std::isdigit(ch) != 0;
                });
                if (digits_only && s.size() < spec.size())
                {
                    return sign + std::string(spec.size() - s.size(), '0') + s;
                }
                return sign + s;
            }

            // Custom decimal pattern like "0.00" or "#.##"
            if (const auto dot = spec.find('.'); dot != std::string_view::npos)
            {
                const int prec = static_cast<int>(spec.size() - dot - 1);
                if (const auto num = arg_as_double(arg))
                {
                    return format_fixed(*num, prec, spec.contains(','));
                }
            }

            return arg_to_plain_string(arg);
        }
    } // namespace

    std::optional<std::string> try_format_dotnet(std::string_view fmt, std::span<const format_arg> args)
    {
        std::string out;
        out.reserve(fmt.size() + 16);

        std::size_t i = 0;
        while (i < fmt.size())
        {
            const char c = fmt[i];
            if (c == '{')
            {
                if (i + 1 < fmt.size() && fmt[i + 1] == '{')
                {
                    out.push_back('{');
                    i += 2;
                    continue;
                }
                const std::size_t close = fmt.find('}', i + 1);
                if (close == std::string_view::npos)
                {
                    return std::nullopt;
                }
                const std::string_view inner = fmt.substr(i + 1, close - i - 1);
                if (inner.empty())
                {
                    return std::nullopt;
                }

                // Parse index (terminated by end, ',', or ':') safely using parse_exact_sv
                const std::size_t sep = inner.find_first_of(",:");
                const std::string_view idx_sv = inner.substr(0, sep);
                std::size_t arg_index = 0;
                if (!parse_exact_sv(idx_sv, arg_index) || arg_index >= args.size())
                {
                    return std::nullopt;
                }

                int alignment = 0;
                std::string_view spec;
                if (sep != std::string_view::npos && inner[sep] == ',')
                {
                    const std::size_t colon = inner.find(':', sep + 1);
                    const std::string_view align_sv =
                        (colon == std::string_view::npos) ? inner.substr(sep + 1) : inner.substr(sep + 1, colon - sep - 1);
                    if (!parse_exact_sv(align_sv, alignment))
                    {
                        return std::nullopt;
                    }
                    alignment = std::clamp(alignment, -256, 256);
                    if (colon != std::string_view::npos)
                    {
                        spec = inner.substr(colon + 1);
                    }
                }
                else if (sep != std::string_view::npos && inner[sep] == ':')
                {
                    spec = inner.substr(sep + 1);
                }

                const std::string formatted = format_arg_spec(args[arg_index], spec);
                const auto abs_align = static_cast<std::size_t>(alignment < 0 ? -alignment : alignment);
                if (abs_align > formatted.size())
                {
                    const std::size_t pad = abs_align - formatted.size();
                    if (alignment > 0)
                    {
                        out.append(pad, ' ');
                        out.append(formatted);
                    }
                    else
                    {
                        out.append(formatted);
                        out.append(pad, ' ');
                    }
                }
                else
                {
                    out.append(formatted);
                }

                i = close + 1;
            }
            else if (c == '}')
            {
                if (i + 1 < fmt.size() && fmt[i + 1] == '}')
                {
                    out.push_back('}');
                    i += 2;
                    continue;
                }
                return std::nullopt;
            }
            else
            {
                out.push_back(c);
                ++i;
            }
        }
        return out;
    }
} // namespace natui::core
