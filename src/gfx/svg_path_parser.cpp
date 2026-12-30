#include "natui/gfx/path.hpp"

#include <cctype>
#include <charconv>
#include <cmath>
#include <system_error>

#include "natui/core/charconv_sv.hpp"

namespace natui::gfx
{
    namespace
    {
        class svg_scanner
        {
        public:
            explicit svg_scanner(std::string_view src) noexcept : s_(src) {}

            void skip_sep() noexcept
            {
                while (pos_ < s_.size() &&
                       (std::isspace(static_cast<unsigned char>(s_[pos_])) != 0 || s_[pos_] == ','))
                {
                    ++pos_;
                }
            }

            [[nodiscard]] bool at_end() noexcept
            {
                skip_sep();
                return pos_ >= s_.size();
            }

            [[nodiscard]] bool peek_is_command() noexcept
            {
                skip_sep();
                if (pos_ >= s_.size())
                {
                    return false;
                }
                const char c = s_[pos_];
                return std::isalpha(static_cast<unsigned char>(c)) != 0;
            }

            [[nodiscard]] char next_command() noexcept
            {
                skip_sep();
                return pos_ < s_.size() ? s_[pos_++] : '\0';
            }

            [[nodiscard]] std::optional<double> next_number()
            {
                skip_sep();
                if (pos_ >= s_.size())
                {
                    return std::nullopt;
                }
                const std::string_view rem = s_.substr(pos_);
                if (rem.empty())
                {
                    return std::nullopt;
                }
                const char lead = rem.front();
                if (lead != '+' && lead != '-' && lead != '.' &&
                    std::isdigit(static_cast<unsigned char>(lead)) == 0)
                {
                    return std::nullopt;
                }
                double val = 0.0;
                auto [ptr, ec] = core::from_chars_sv(rem, val);
                if (ec != std::errc{} || ptr == rem.data() || !std::isfinite(val))
                {
                    return std::nullopt;
                }
                pos_ += static_cast<std::size_t>(ptr - rem.data());
                return val;
            }

            [[nodiscard]] std::optional<bool> next_flag() noexcept
            {
                skip_sep();
                if (pos_ >= s_.size())
                {
                    return std::nullopt;
                }
                const char c = s_[pos_];
                if (c == '0')
                {
                    ++pos_;
                    return false;
                }
                if (c == '1')
                {
                    ++pos_;
                    return true;
                }
                return std::nullopt;
            }

        private:
            std::string_view s_;
            std::size_t pos_{0};
        };
    } // namespace

    std::optional<path> path::try_parse_svg(std::string_view svg_data)
    {
        path out;
        svg_scanner scan(svg_data);
        point cur{0.0, 0.0};
        point sub_start{0.0, 0.0};
        point last_ctrl{0.0, 0.0};
        char prev_cmd = '\0';

        while (!scan.at_end())
        {
            if (!scan.peek_is_command())
            {
                // Trailing tokens without an active repeating command (e.g. "0" or "M 0 0 Z 1") -> reject!
                return std::nullopt;
            }
            const char cmd = scan.next_command();
            const bool rel = std::islower(static_cast<unsigned char>(cmd)) != 0;
            char upper = static_cast<char>(std::toupper(static_cast<unsigned char>(cmd)));

            if (upper == 'Z')
            {
                out.close();
                cur = sub_start;
                last_ctrl = cur;
                prev_cmd = upper;
                continue;
            }

            auto read_pair = [&]() -> std::optional<point> {
                const auto x = scan.next_number();
                const auto y = scan.next_number();
                if (!x || !y)
                {
                    return std::nullopt;
                }
                return rel ? point{cur.x + *x, cur.y + *y} : point{*x, *y};
            };

            bool first_iteration = true;
            while (first_iteration || (!scan.at_end() && !scan.peek_is_command()))
            {
                first_iteration = false;
                switch (upper)
                {
                    case 'M':
                    {
                        const auto p = read_pair();
                        if (!p)
                        {
                            return std::nullopt;
                        }
                        if (!out.move_to(p->x, p->y))
                        {
                            return std::nullopt;
                        }
                        cur = *p;
                        sub_start = cur;
                        last_ctrl = cur;
                        // Subsequent coordinate pairs after M/m are implicit L/l per SVG spec.
                        upper = 'L';
                        break;
                    }
                    case 'L':
                    {
                        const auto p = read_pair();
                        if (!p)
                        {
                            return std::nullopt;
                        }
                        if (!out.line_to(p->x, p->y))
                        {
                            return std::nullopt;
                        }
                        cur = *p;
                        last_ctrl = cur;
                        break;
                    }
                    case 'H':
                    {
                        const auto x = scan.next_number();
                        if (!x)
                        {
                            return std::nullopt;
                        }
                        const double nx = rel ? (cur.x + *x) : *x;
                        if (!out.line_to(nx, cur.y))
                        {
                            return std::nullopt;
                        }
                        cur.x = nx;
                        last_ctrl = cur;
                        break;
                    }
                    case 'V':
                    {
                        const auto y = scan.next_number();
                        if (!y)
                        {
                            return std::nullopt;
                        }
                        const double ny = rel ? (cur.y + *y) : *y;
                        if (!out.line_to(cur.x, ny))
                        {
                            return std::nullopt;
                        }
                        cur.y = ny;
                        last_ctrl = cur;
                        break;
                    }
                    case 'Q':
                    {
                        const auto c = read_pair();
                        const auto p = read_pair();
                        if (!c || !p)
                        {
                            return std::nullopt;
                        }
                        if (!out.quad_to(c->x, c->y, p->x, p->y))
                        {
                            return std::nullopt;
                        }
                        last_ctrl = *c;
                        cur = *p;
                        break;
                    }
                    case 'T':
                    {
                        const auto p = read_pair();
                        if (!p)
                        {
                            return std::nullopt;
                        }
                        const point c = (prev_cmd == 'Q' || prev_cmd == 'T')
                                            ? point{2.0 * cur.x - last_ctrl.x, 2.0 * cur.y - last_ctrl.y}
                                            : cur;
                        if (!out.quad_to(c.x, c.y, p->x, p->y))
                        {
                            return std::nullopt;
                        }
                        last_ctrl = c;
                        cur = *p;
                        break;
                    }
                    case 'C':
                    {
                        const auto c1 = read_pair();
                        const auto c2 = read_pair();
                        const auto p = read_pair();
                        if (!c1 || !c2 || !p)
                        {
                            return std::nullopt;
                        }
                        if (!out.cubic_to(c1->x, c1->y, c2->x, c2->y, p->x, p->y))
                        {
                            return std::nullopt;
                        }
                        last_ctrl = *c2;
                        cur = *p;
                        break;
                    }
                    case 'S':
                    {
                        const auto c2 = read_pair();
                        const auto p = read_pair();
                        if (!c2 || !p)
                        {
                            return std::nullopt;
                        }
                        const point c1 = (prev_cmd == 'C' || prev_cmd == 'S')
                                             ? point{2.0 * cur.x - last_ctrl.x, 2.0 * cur.y - last_ctrl.y}
                                             : cur;
                        if (!out.cubic_to(c1.x, c1.y, c2->x, c2->y, p->x, p->y))
                        {
                            return std::nullopt;
                        }
                        last_ctrl = *c2;
                        cur = *p;
                        break;
                    }
                    case 'A':
                    {
                        const auto rx = scan.next_number();
                        const auto ry = scan.next_number();
                        const auto rot = scan.next_number();
                        const auto large = scan.next_flag();
                        const auto sweep = scan.next_flag();
                        const auto end = read_pair();
                        if (!rx || !ry || !rot || !large || !sweep || !end)
                        {
                            return std::nullopt;
                        }
                        if (!out.add_arc(cur.x, cur.y, std::abs(*rx) * 2.0, std::abs(*ry) * 2.0,
                                         static_cast<float>(*rot), static_cast<float>(*rot + 180.0), *sweep))
                        {
                            if (!out.line_to(end->x, end->y))
                            {
                                return std::nullopt;
                            }
                        }
                        cur = *end;
                        last_ctrl = cur;
                        break;
                    }
                    default:
                        return std::nullopt;
                }
                prev_cmd = upper;
            }
        }
        return out;
    }
} // namespace natui::gfx
