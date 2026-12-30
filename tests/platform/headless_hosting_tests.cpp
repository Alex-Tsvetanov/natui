#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <string>
#include <thread>

#include "GalleryPages.hpp"
#include "natui/hosting/app.hpp"
#include "natui/ui/blueprint.hpp"

#ifdef NATUI_DEVFLOW_ENABLED
#    include "../devflow/test_http_client.hpp"
#    include "natui/devflow/agent.hpp"
#endif

namespace natui::tests
{
    TEST(HeadlessHostingTests, MountsReconcilesLayoutsAndHandlesQuitCleanly)
    {
        hosting::app application;
        EXPECT_EQ(application.backend_name(), "headless");

        int count = 0;
        auto make_screen = [&count]() {
            return ui::content_page("HeadlessApp")
                .children({
                    ui::vstack(8.0)
                        .padding(gfx::thickness{12.0})
                        .children({
                            ui::label("Count: " + std::to_string(count)).automation_id("lbl"),
                            ui::button("Plus").automation_id("btn"),
                            ui::entry("Hint").automation_id("ent"),
                        }),
                });
        };

        application.mount_screen(make_screen(), {400.0, 600.0});
        auto* const btn = application.root()->find_by_automation_id("btn");
        auto* const lbl = application.root()->find_by_automation_id("lbl");
        ASSERT_NE(btn, nullptr);
        ASSERT_NE(lbl, nullptr);
        ASSERT_NE(btn->peer(), nullptr);

        btn->on_clicked().connect([&]() {
            ++count;
            application.mount_screen(make_screen(), {400.0, 600.0});
        });

#ifdef NATUI_DEVFLOW_ENABLED
        devflow::agent agent(devflow::agent_hooks{
            .context = &application.context(),
            .dispatcher = &application.dispatcher(),
            .get_root = [&application]() { return application.root(); },
            .set_page = [](std::string_view) { return false; },
            .on_shutdown = [&application]() { application.quit(); },
        });
        ASSERT_TRUE(agent.start());

        std::thread driver([port = agent.port(), tok = agent.token()]() {
            EXPECT_EQ(authed_get(port, "/ready", tok).status_code, 200);
            EXPECT_EQ(authed_post(port, "/tap", tok, R"({"id":"btn"})").status_code, 200);
            EXPECT_EQ(authed_post(port, "/shutdown", tok, R"({})").status_code, 200);
        });

        EXPECT_EQ(application.run(), 0);
        driver.join();
        agent.stop();
        EXPECT_EQ(count, 1);
        EXPECT_EQ(lbl->text(), "Count: 1");
#else
        btn->send_clicked();
        EXPECT_EQ(count, 1);
        EXPECT_EQ(lbl->text(), "Count: 1");
#endif
    }

    TEST(HeadlessHostingTests, GalleryAllPagesMountInteractNavigateAndSwitchTheme)
    {
        hosting::app application;
        examples::gallery::apply_theming_resources(application.context(), false);

        const gfx::size vp{420.0, 760.0};
        application.mount_screen(examples::gallery::build_controls_page(0), vp);
        auto* tap_btn = application.root()->find_by_automation_id("gallery_tap_btn");
        ASSERT_NE(tap_btn, nullptr);
        EXPECT_GT(tap_btn->frame().width, 0.0);

        application.mount_screen(examples::gallery::build_layouts_page(), vp);
        EXPECT_GT(application.root()->frame().height, 0.0);

        application.mount_screen(examples::gallery::build_shapes_page(), vp);
        EXPECT_GT(application.root()->frame().height, 0.0);

        application.mount_screen(examples::gallery::build_collections_page(), vp);
        examples::gallery::populate_collections_page(*application.root());
        application.layout_and_flush(vp);
        auto* cv = application.root()->find_by_automation_id("gallery_cv");
        ASSERT_NE(cv, nullptr);
        EXPECT_EQ(cv->child_count(), 6U);

        application.mount_screen(examples::gallery::build_theming_page(false), vp);
        auto* card_lbl = application.root()->find_by_automation_id("themed_card_lbl");
        ASSERT_NE(card_lbl, nullptr);
        card_lbl->set_dynamic_resource(core::prop_id::text_color, "PrimaryText");
        application.root()->refresh_resources_and_styles();
        const auto light_color = card_lbl->get<gfx::color>(core::prop_id::text_color);

        examples::gallery::apply_theming_resources(application.context(), true);
        application.root()->refresh_resources_and_styles();
        const auto dark_color = card_lbl->get<gfx::color>(core::prop_id::text_color);
        EXPECT_NE(light_color, dark_color);

        auto* disabled_btn = application.root()->find_by_automation_id("cascaded_disabled_btn");
        ASSERT_NE(disabled_btn, nullptr);
        EXPECT_FALSE(disabled_btn->is_effectively_enabled());
    }
} // namespace natui::tests
