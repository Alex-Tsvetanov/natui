#include <algorithm>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>

#include "GalleryPages.hpp"
#include "natui/hosting/app.hpp"

#ifdef NATUI_GALLERY_HAS_XAML
#    include "DashboardPage.xaml.hpp"
#endif

#ifdef NATUI_DEVFLOW_ENABLED
#    include "natui/devflow/agent.hpp"
#endif

namespace
{
    constexpr natui::gfx::size k_viewport{420.0, 760.0};

    void wire_current_page(natui::hosting::app& application, std::string_view name, int& tap_count, bool& dark_theme,
                           std::function<void(std::string_view)>& navigate_fn)
    {
        if (name == "controls")
        {
            if (auto* const btn = application.root()->find_by_automation_id("gallery_tap_btn"))
            {
                btn->on_clicked().connect([&application, &tap_count]() {
                    ++tap_count;
                    if (auto* const b = application.root()->find_by_automation_id("gallery_tap_btn"))
                    {
                        b->set_prop(natui::core::prop_id::text, "Tap Counter: " + std::to_string(tap_count));
                        application.layout_and_flush(k_viewport);
                    }
                });
            }
        }
        else if (name == "collections")
        {
            natui::examples::gallery::populate_collections_page(*application.root());
            application.layout_and_flush(k_viewport);
        }
        else if (name == "theming")
        {
            if (auto* const card_lbl = application.root()->find_by_automation_id("themed_card_lbl"))
            {
                card_lbl->set_dynamic_resource(natui::core::prop_id::text_color, "PrimaryText");
            }
            application.root()->refresh_resources_and_styles();
            application.layout_and_flush(k_viewport);
            if (auto* const toggle = application.root()->find_by_automation_id("theme_toggle_btn"))
            {
                toggle->on_clicked().connect([&dark_theme, &navigate_fn]() {
                    dark_theme = !dark_theme;
                    navigate_fn("theming");
                });
            }
        }
    }

    bool mount_named_page(natui::hosting::app& application, std::string_view name, int& tap_count, bool& dark_theme,
                          std::function<void(std::string_view)>& navigate_fn, int* out_dash_clicks = nullptr)
    {
        natui::examples::gallery::apply_theming_resources(application.context(), dark_theme);

        if (name == "controls")
        {
            application.mount_screen(natui::examples::gallery::build_controls_page(tap_count), k_viewport);
        }
        else if (name == "layouts")
        {
            application.mount_screen(natui::examples::gallery::build_layouts_page(), k_viewport);
        }
        else if (name == "shapes")
        {
            application.mount_screen(natui::examples::gallery::build_shapes_page(), k_viewport);
        }
        else if (name == "collections")
        {
            application.mount_screen(natui::examples::gallery::build_collections_page(), k_viewport);
        }
        else if (name == "theming")
        {
            application.mount_screen(natui::examples::gallery::build_theming_page(dark_theme), k_viewport);
        }
        else if (name == "xaml")
        {
#ifdef NATUI_GALLERY_HAS_XAML
            auto page = std::make_shared<natui::examples::DashboardPage>();
            page->on_dash_clicked = [&application, page, out_dash_clicks]() {
                if (out_dash_clicks != nullptr)
                {
                    ++(*out_dash_clicks);
                }
                if (page->dash_status != nullptr)
                {
                    page->dash_status->set_prop(natui::core::prop_id::text, std::string("Executed"));
                    application.layout_and_flush(k_viewport);
                }
            };
            page->initialize_component(&application.context());
            application.mount_root(std::move(page->root), k_viewport);
            return true;
#else
            (void)out_dash_clicks;
            application.mount_screen(
                natui::ui::content_page("XAML Fallback").children({natui::ui::label("AOT XAML compiled on host targets")}),
                k_viewport);
            return true;
#endif
        }
        else
        {
            return false;
        }

        wire_current_page(application, name, tap_count, dark_theme, navigate_fn);
        return true;
    }
} // namespace

int main(int argc, char** argv)
{
    bool list_pages = false;
    bool smoke = false;
    std::string page_arg = "controls";
    std::string capture_dir;

    for (int i = 1; i < argc; ++i)
    {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
        const std::string_view arg{argv[i]};
        if (arg == "--list-pages")
        {
            list_pages = true;
        }
        else if (arg == "--smoke")
        {
            smoke = true;
        }
        else if (arg == "--page" && i + 1 < argc)
        {
            // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
            page_arg = argv[++i];
        }
        else if (arg == "--capture-dir" && i + 1 < argc)
        {
            // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
            capture_dir = argv[++i];
        }
    }

    if (list_pages)
    {
        for (const auto p : natui::examples::gallery::page_names())
        {
            std::cout << p << '\n';
        }
        return 0;
    }

    natui::hosting::app application;
    int tap_count = 0;
    bool dark_theme = false;
    int dash_clicks = 0;

    std::function<void(std::string_view)> navigate_fn;
    navigate_fn = [&](std::string_view name) {
        (void)mount_named_page(application, name, tap_count, dark_theme, navigate_fn, &dash_clicks);
    };

    if (!capture_dir.empty())
    {
        std::error_code ec;
        std::filesystem::create_directories(capture_dir, ec);
        int captured = 0;
        for (const auto p : natui::examples::gallery::page_names())
        {
            if (!mount_named_page(application, p, tap_count, dark_theme, navigate_fn, &dash_clicks))
            {
                return 1;
            }
            const std::filesystem::path out_file =
                std::filesystem::path(capture_dir) / (std::string(p) + ".png");
            if (application.capture_png(k_viewport, 0.0, 2.0, out_file.string()))
            {
                ++captured;
            }
        }
        std::cout << "natui_gallery captured=" << captured << "/"
                  << natui::examples::gallery::page_names().size() << "\n";
        return captured == static_cast<int>(natui::examples::gallery::page_names().size()) ? 0 : 1;
    }

    if (smoke)
    {
        for (const auto p : natui::examples::gallery::page_names())
        {
            if (!mount_named_page(application, p, tap_count, dark_theme, navigate_fn, &dash_clicks) ||
                application.root() == nullptr || application.root()->frame().width <= 0.0)
            {
                return 1;
            }
            if (p == "controls")
            {
                if (auto* const btn = application.root()->find_by_automation_id("gallery_tap_btn"))
                {
                    btn->send_clicked();
                }
                if (tap_count != 1)
                {
                    return 2;
                }
            }
            else if (p == "theming")
            {
                if (auto* const btn = application.root()->find_by_automation_id("theme_toggle_btn"))
                {
                    btn->send_clicked();
                }
                if (!dark_theme)
                {
                    return 3;
                }
            }
            else if (p == "xaml")
            {
#ifdef NATUI_GALLERY_HAS_XAML
                if (auto* const btn = application.root()->find_by_name("dash_btn"))
                {
                    btn->send_clicked();
                }
                if (dash_clicks != 1)
                {
                    return 4;
                }
#endif
            }
        }
        std::cout << "natui_gallery smoke OK (backend=" << application.backend_name() << ", pages="
                  << natui::examples::gallery::page_names().size() << ")\n";
        return 0;
    }

    if (!mount_named_page(application, page_arg, tap_count, dark_theme, navigate_fn, &dash_clicks))
    {
        std::cerr << "Unknown gallery page: " << page_arg << '\n';
        return 2;
    }

#ifdef NATUI_DEVFLOW_ENABLED
    natui::devflow::agent dev_agent(natui::devflow::agent_hooks{
        .context = &application.context(),
        .dispatcher = &application.dispatcher(),
        .get_root = [&application]() { return application.root(); },
        .set_page =
            [&](std::string_view p) {
                return mount_named_page(application, p, tap_count, dark_theme, navigate_fn, &dash_clicks);
            },
        .on_shutdown = [&application]() { application.quit(); },
    });
    (void)dev_agent.start();
#endif

    return application.run();
}
