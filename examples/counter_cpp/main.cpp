#include <iostream>
#include <string>
#include <string_view>

#include "natui/hosting/app.hpp"
#include "natui/ui/blueprint.hpp"

#ifdef NATUI_DEVFLOW_ENABLED
#    include "natui/devflow/agent.hpp"
#endif

namespace
{
    [[nodiscard]] natui::ui::screen build_counter_screen(int count, std::string_view greeting)
    {
        return natui::ui::content_page("natui C++ Counter")
            .children({
                natui::ui::vstack(12.0)
                    .padding(natui::gfx::thickness{16.0})
                    .children({
                        natui::ui::label("Count: " + std::to_string(count))
                            .font_size(24.0)
                            .automation_id("count_label"),
                        natui::ui::button("Increment")
                            .automation_id("inc_button"),
                        natui::ui::entry("Enter greeting")
                            .text(std::string(greeting))
                            .automation_id("greeting_entry"),
                    }),
            });
    }
} // namespace

int main(int argc, char** argv)
{
    bool smoke = false;
    for (int i = 1; i < argc; ++i)
    {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
        if (std::string_view{argv[i]} == "--smoke")
        {
            smoke = true;
        }
    }

    natui::hosting::app application;
    int count = 0;
    std::string greeting = "Hello natui";

    application.mount_screen(build_counter_screen(count, greeting), {420.0, 640.0});
    if (auto* const btn = application.root()->find_by_automation_id("inc_button"))
    {
        btn->on_clicked().connect([&]() {
            ++count;
            application.mount_screen(build_counter_screen(count, greeting), {420.0, 640.0});
        });
    }

#ifdef NATUI_DEVFLOW_ENABLED
    natui::devflow::agent dev_agent(natui::devflow::agent_hooks{
        .context = &application.context(),
        .dispatcher = &application.dispatcher(),
        .get_root = [&application]() { return application.root(); },
        .set_page = [](std::string_view) { return false; },
        .on_shutdown = [&application]() { application.quit(); },
    });
    if (!smoke)
    {
        (void)dev_agent.start();
    }
#endif

    if (smoke)
    {
        if (auto* const btn = application.root()->find_by_automation_id("inc_button"))
        {
            btn->send_clicked();
        }
        std::cout << "natui_counter_cpp smoke OK (backend=" << application.backend_name()
                  << ", count=" << count << ")\n";
        return count == 1 ? 0 : 1;
    }

    return application.run();
}
