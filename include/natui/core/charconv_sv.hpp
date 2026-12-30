#pragma once

#include <array>
#include <cerrno>
#include <charconv>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <system_error>
#include <type_traits>

namespace natui::core
{
    template <class T>
    [[nodiscard]] inline std::from_chars_result from_chars_sv(std::string_view sv, T& out) noexcept
    {
        // NOLINTNEXTLINE(bugprone-suspicious-stringview-data-usage)
        const char* const sv_begin = sv.data();
        // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
        const char* const sv_end = sv_begin + sv.size();

        if constexpr (requires { std::from_chars(sv_begin, sv_end, out); })
        {
            return std::from_chars(sv_begin, sv_end, out);
        }
        else
        {
            static_assert(std::is_floating_point_v<T>);
            if (sv.empty() || sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n' ||
                sv.front() == '+')
            {
                return std::from_chars_result{sv_begin, std::errc::invalid_argument};
            }
            const std::size_t n = sv.size() < 255U ? sv.size() : 255U;
            std::array<char, 256> buf{};
            std::memcpy(buf.data(), sv_begin, n);
            buf[n] = '\0';
            if ((n >= 2U && buf[0] == '0' && (buf[1] == 'x' || buf[1] == 'X')) ||
                (n >= 3U && buf[0] == '-' && buf[1] == '0' && (buf[2] == 'x' || buf[2] == 'X')))
            {
                out = static_cast<T>(0);
                // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
                return std::from_chars_result{sv_begin + 1, std::errc{}};
            }
            errno = 0;
            char* endptr = nullptr;
            double parsed = 0.0;
            if constexpr (std::is_same_v<T, float>)
            {
                parsed = static_cast<double>(std::strtof(buf.data(), &endptr));
            }
            else
            {
                parsed = std::strtod(buf.data(), &endptr);
            }
            if (endptr == nullptr || endptr == buf.data())
            {
                return std::from_chars_result{sv_begin, std::errc::invalid_argument};
            }
            // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
            const char* const ptr = sv_begin + static_cast<std::size_t>(endptr - buf.data());
            if (errno == ERANGE)
            {
                return std::from_chars_result{ptr, std::errc::result_out_of_range};
            }
            out = static_cast<T>(parsed);
            return std::from_chars_result{ptr, std::errc{}};
        }
    }

    template <class T>
    [[nodiscard]] inline bool parse_exact_sv(std::string_view sv, T& out) noexcept
    {
        if (sv.empty())
        {
            return false;
        }
        // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic,bugprone-suspicious-stringview-data-usage)
        const char* const end = sv.data() + sv.size();
        const auto [ptr, ec] = from_chars_sv(sv, out);
        return ec == std::errc{} && ptr == end;
    }
} // namespace natui::core
