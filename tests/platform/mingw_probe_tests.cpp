#include <cassert>
#include <iostream>
#include <string>

#include "natui/devflow/agent.hpp"
#include "natui/hosting/app.hpp"
#include "natui/os/boundaries.hpp"
#include "natui/ui/blueprint.hpp"

int main()
{
    natui::hosting::app application;
    int clicks = 0;
    const auto screen = natui::ui::content_page("MinGW Probe")
                            .children({
                                natui::ui::vstack(6.0).children({
                                    natui::ui::label("Probe").automation_id("lbl"),
                                    natui::ui::button("Go").automation_id("btn"),
                                }),
                            });
    application.mount_screen(screen, {320.0, 240.0});
    auto* const btn = application.root()->find_by_automation_id("btn");
    assert(btn != nullptr);
    btn->on_clicked().connect([&]() { ++clicks; });
    btn->send_clicked();
    assert(clicks == 1);

    // Verify OS boundary + DevFlow Winsock2/BCrypt linkage
    assert(!natui::os::browser::validate_http_url("javascript:alert(1)"));
    assert(natui::os::browser::validate_http_url("https://example.org/"));

    natui::devflow::agent agent(natui::devflow::agent_hooks{
        .context = &application.context(),
        .dispatcher = &application.dispatcher(),
        .get_root = [&application]() { return application.root(); },
        .set_page = [](std::string_view) { return false; },
        .on_shutdown = []() {},
    });
    (void)agent.is_running();

    std::cout << "natui_mingw_probe OK\n";
    return 0;
}
