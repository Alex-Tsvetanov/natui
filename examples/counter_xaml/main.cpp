#include <iostream>
#include <memory>
#include <string_view>

#include "CounterPage.xaml.hpp"
#include "natui/hosting/app.hpp"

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
    natui::examples::CounterPage page;
    int taps = 0;
    page.on_tap_clicked = [&]() {
        ++taps;
        if (page.title_label != nullptr)
        {
            page.title_label->set_prop(natui::core::prop_id::text, "Taps: " + std::to_string(taps));
            application.layout_and_flush({420.0, 640.0});
        }
    };
    page.initialize_component(&application.context());
    application.mount_root(std::move(page.root), {420.0, 640.0});

    if (smoke)
    {
        if (page.tap_button != nullptr)
        {
            page.tap_button->send_clicked();
        }
        std::cout << "natui_counter_xaml smoke OK (taps=" << taps << ")\n";
        return taps == 1 ? 0 : 1;
    }

    return application.run();
}
