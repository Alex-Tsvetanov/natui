#include <algorithm>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

#include "natui/core/charconv_sv.hpp"
#include "natui/hosting/app.hpp"
#include "parity_codebehind.hpp"
#include "parity_registry.hpp"

namespace
{
    [[nodiscard]] std::unordered_set<std::string> split_csv(std::string_view s)
    {
        std::unordered_set<std::string> out;
        std::size_t pos = 0;
        while (pos <= s.size())
        {
            const std::size_t comma = s.find(',', pos);
            const std::string_view item =
                (comma == std::string_view::npos) ? s.substr(pos) : s.substr(pos, comma - pos);
            if (!item.empty())
            {
                out.emplace(item);
            }
            if (comma == std::string_view::npos)
            {
                break;
            }
            pos = comma + 1;
        }
        return out;
    }
} // namespace

#ifdef NATUI_PARITY_EXTERNAL_MAIN
int natui_parity_runner_main(int argc, char** argv)
#else
int main(int argc, char** argv)
#endif
{
    std::string out_dir = "build/parity/captures";
    std::string asset_root = ".reference/maui-reference/app/Resources";
    std::string pages_filter;
    std::string theme_opt = "both";
    double width = 1024.0;
    double height = 768.0;
    double top_inset = 31.5;
    double bottom_inset = 0.0;
    double scale = 2.0;
    double ui_scale = 0.77;

    for (int i = 1; i < argc; ++i)
    {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
        const std::string_view arg = argv[i];
        auto next_val = [&](std::string_view& dst) -> bool {
            if (i + 1 >= argc)
            {
                return false;
            }
            // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
            dst = argv[++i];
            return true;
        };
        std::string_view val;
        if (arg == "--out-dir" && next_val(val))
        {
            out_dir = std::string(val);
        }
        else if (arg == "--asset-root" && next_val(val))
        {
            asset_root = std::string(val);
        }
        else if (arg == "--pages" && next_val(val))
        {
            pages_filter = std::string(val);
        }
        else if (arg == "--theme" && next_val(val))
        {
            theme_opt = std::string(val);
        }
        else if (arg == "--width" && next_val(val))
        {
            (void)natui::core::parse_exact_sv(val, width);
        }
        else if (arg == "--height" && next_val(val))
        {
            (void)natui::core::parse_exact_sv(val, height);
        }
        else if (arg == "--top-inset" && next_val(val))
        {
            (void)natui::core::parse_exact_sv(val, top_inset);
        }
        else if (arg == "--bottom-inset" && next_val(val))
        {
            (void)natui::core::parse_exact_sv(val, bottom_inset);
        }
        else if (arg == "--scale" && next_val(val))
        {
            (void)natui::core::parse_exact_sv(val, scale);
        }
        else if (arg == "--ui-scale" && next_val(val))
        {
            (void)natui::core::parse_exact_sv(val, ui_scale);
        }
        else
        {
            std::cerr << "Unknown or incomplete argument: " << arg << '\n';
            return 2;
        }
    }

    std::error_code ec;
    std::filesystem::create_directories(out_dir, ec);

    const auto filter_set = split_csv(pages_filter);
    std::vector<std::string_view> themes;
    if (theme_opt == "light" || theme_opt == "both")
    {
        themes.emplace_back("light");
    }
    if (theme_opt == "dark" || theme_opt == "both")
    {
        themes.emplace_back("dark");
    }

    int captured = 0;
    int failed = 0;
    for (const auto& entry : natui::parity::all_pages())
    {
        if (!filter_set.empty() && !filter_set.contains(std::string(entry.key)))
        {
            continue;
        }
        for (const std::string_view th : themes)
        {
            natui::hosting::app application;
            application.context().dark_theme = (th == "dark");
            application.context().asset_root = asset_root;
            natui::parity::load_app_colors(*application.context().app_resources);

            auto root = entry.create(application.context());
            if (!root)
            {
                std::cerr << "[parity] FAIL create null for " << entry.key << '\n';
                ++failed;
                continue;
            }
            natui::parity::apply_reference_codebehind(entry.key, *root);
            application.mount_root(std::move(root), {width, height});

            const std::filesystem::path png_path =
                std::filesystem::path(out_dir) / (std::string(entry.key) + "_" + std::string(th) + ".png");
            if (!application.capture_png({width, height}, top_inset, scale, png_path.string(), ui_scale, bottom_inset))
            {
                std::cerr << "[parity] FAIL capture " << png_path << '\n';
                ++failed;
            }
            else
            {
                ++captured;
            }
        }
    }

    std::cout << "[parity] captured=" << captured << " failed=" << failed << " out=" << out_dir << '\n';
    return failed == 0 ? 0 : 1;
}
