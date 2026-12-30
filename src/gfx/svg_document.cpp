#include "natui/gfx/svg_document.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <string>

#include "natui/core/charconv_sv.hpp"

namespace natui::gfx
{
    namespace
    {
        [[nodiscard]] std::string_view extract_svg_attr(std::string_view tag, std::string_view name)
        {
            std::size_t pos = 0;
            while (pos < tag.size())
            {
                const std::size_t found = tag.find(name, pos);
                if (found == std::string_view::npos)
                {
                    return {};
                }
                const bool prev_ok =
                    (found == 0) ||
                    (std::isalnum(static_cast<unsigned char>(tag[found - 1])) == 0 &&
                     tag[found - 1] != '-' && tag[found - 1] != '_');
                std::size_t cur = found + name.size();
                while (cur < tag.size() && (tag[cur] == ' ' || tag[cur] == '\t' || tag[cur] == '\r' || tag[cur] == '\n'))
                {
                    ++cur;
                }
                if (prev_ok && cur < tag.size() && tag[cur] == '=')
                {
                    ++cur;
                    while (cur < tag.size() &&
                           (tag[cur] == ' ' || tag[cur] == '\t' || tag[cur] == '\r' || tag[cur] == '\n'))
                    {
                        ++cur;
                    }
                    if (cur < tag.size() && (tag[cur] == '"' || tag[cur] == '\''))
                    {
                        const char q = tag[cur++];
                        const std::size_t end_q = tag.find(q, cur);
                        if (end_q != std::string_view::npos)
                        {
                            return tag.substr(cur, end_q - cur);
                        }
                    }
                }
                pos = found + name.size();
            }
            return {};
        }

        [[nodiscard]] double parse_svg_len(std::string_view val, double fallback)
        {
            while (!val.empty() && (val.back() == 'x' || val.back() == 'p' || val.back() == 't'))
            {
                val.remove_suffix(1);
            }
            double out = fallback;
            if (!val.empty() && core::parse_exact_sv(val, out) && std::isfinite(out) && out > 0.0)
            {
                return std::clamp(out, 1.0, 2048.0);
            }
            return fallback;
        }
    } // namespace

    std::optional<svg_document> svg_document::try_parse(std::string_view svg_xml)
    {
        const std::size_t svg_pos = svg_xml.find("<svg");
        if (svg_pos == std::string_view::npos)
        {
            return std::nullopt;
        }
        const std::size_t svg_end = svg_xml.find('>', svg_pos);
        if (svg_end == std::string_view::npos)
        {
            return std::nullopt;
        }
        const std::string_view svg_tag = svg_xml.substr(svg_pos, svg_end - svg_pos + 1);

        svg_document doc;
        doc.width = parse_svg_len(extract_svg_attr(svg_tag, "width"), 128.0);
        doc.height = parse_svg_len(extract_svg_attr(svg_tag, "height"), 128.0);
        doc.viewbox_x = 0.0;
        doc.viewbox_y = 0.0;
        doc.viewbox_width = doc.width;
        doc.viewbox_height = doc.height;

        const std::string_view vb_str = extract_svg_attr(svg_tag, "viewBox");
        if (!vb_str.empty())
        {
            std::vector<double> nums;
            std::size_t i = 0;
            while (i < vb_str.size() && nums.size() < 4)
            {
                while (i < vb_str.size() &&
                       (vb_str[i] == ' ' || vb_str[i] == ',' || vb_str[i] == '\t' || vb_str[i] == '\n' ||
                        vb_str[i] == '\r'))
                {
                    ++i;
                }
                const std::size_t start = i;
                while (i < vb_str.size() && vb_str[i] != ' ' && vb_str[i] != ',' && vb_str[i] != '\t' &&
                       vb_str[i] != '\n' && vb_str[i] != '\r')
                {
                    ++i;
                }
                if (i > start)
                {
                    double v = 0.0;
                    if (core::parse_exact_sv(vb_str.substr(start, i - start), v) && std::isfinite(v))
                    {
                        nums.push_back(v);
                    }
                }
            }
            if (nums.size() == 4 && nums[2] > 0.0 && nums[3] > 0.0)
            {
                doc.viewbox_x = nums[0];
                doc.viewbox_y = nums[1];
                doc.viewbox_width = nums[2];
                doc.viewbox_height = nums[3];
            }
        }

        std::size_t cur = svg_end + 1;
        while (doc.items.size() < 512)
        {
            const std::size_t p_pos = svg_xml.find("<path", cur);
            if (p_pos == std::string_view::npos)
            {
                break;
            }
            const std::size_t p_end = svg_xml.find('>', p_pos);
            if (p_end == std::string_view::npos)
            {
                break;
            }
            const std::string_view p_tag = svg_xml.substr(p_pos, p_end - p_pos + 1);
            cur = p_end + 1;

            const std::string_view d_attr = extract_svg_attr(p_tag, "d");
            if (d_attr.empty())
            {
                continue;
            }
            const auto parsed = path::try_parse_svg(d_attr);
            if (!parsed.has_value())
            {
                continue;
            }
            svg_path_item item;
            item.geom = *parsed;

            const std::string_view fill_attr = extract_svg_attr(p_tag, "fill");
            if (fill_attr == "none")
            {
                item.has_fill = false;
            }
            else if (!fill_attr.empty())
            {
                if (const auto c = color::try_parse(fill_attr))
                {
                    item.fill_color = *c;
                }
            }
            item.even_odd = (extract_svg_attr(p_tag, "fill-rule") == "evenodd");

            const std::string_view stroke_attr = extract_svg_attr(p_tag, "stroke");
            if (!stroke_attr.empty() && stroke_attr != "none")
            {
                if (const auto sc = color::try_parse(stroke_attr))
                {
                    item.stroke_color = *sc;
                    item.has_stroke = true;
                    const std::string_view sw_attr = extract_svg_attr(p_tag, "stroke-width");
                    double sw = 1.0;
                    if (!sw_attr.empty() && core::parse_exact_sv(sw_attr, sw) && std::isfinite(sw) && sw >= 0.0)
                    {
                        item.stroke_width = sw;
                    }
                }
            }
            doc.items.push_back(std::move(item));
        }

        if (doc.items.empty())
        {
            return std::nullopt;
        }
        return doc;
    }

    std::optional<svg_document> svg_document::try_load_file(const std::filesystem::path& svg_path)
    {
        std::error_code ec;
        const auto sz = std::filesystem::file_size(svg_path, ec);
        if (ec || sz == 0 || sz > (std::uintmax_t{2} * 1024U * 1024U))
        {
            return std::nullopt;
        }
        std::ifstream ifs(svg_path, std::ios::binary);
        if (!ifs.is_open())
        {
            return std::nullopt;
        }
        std::string svg;
        svg.resize(static_cast<std::size_t>(sz));
        if (!ifs.read(svg.data(), static_cast<std::streamsize>(sz)))
        {
            return std::nullopt;
        }
        return try_parse(svg);
    }
} // namespace natui::gfx
