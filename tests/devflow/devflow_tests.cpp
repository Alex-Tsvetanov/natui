#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <string>
#include <thread>

#include "natui/core/dispatcher.hpp"
#include "natui/devflow/agent.hpp"
#include "natui/layout/layout_engine.hpp"
#include "natui/ui/blueprint.hpp"
#include "natui/ui/node.hpp"
#include "test_http_client.hpp"

namespace natui::tests
{
    TEST(DevFlowTests, FunctionalFlowAndGracefulUiThreadShutdown)
    {
        core::manual_dispatcher disp;
        ui::ui_context ctx;
        ctx.disp = &disp;

        auto bp = ui::content_page("Counter")
                      .children({
                          ui::vstack(8.0).children({
                              ui::label("0").automation_id("count_lbl"),
                              ui::button("Increment").automation_id("inc_auto"),
                              ui::entry("Type here").automation_id("name_entry"),
                          }),
                      });
        auto root = bp.materialize(&ctx);
        layout::layout_subtree(*root, {0.0, 0.0, 400.0, 600.0});

        int clicks = 0;
        std::string last_entry_text;
        std::string active_page = "Home";

        auto* btn = root->find_by_automation_id("inc_auto");
        auto* lbl = root->find_by_automation_id("count_lbl");
        auto* ent = root->find_by_automation_id("name_entry");
        ASSERT_NE(btn, nullptr);
        ASSERT_NE(lbl, nullptr);
        ASSERT_NE(ent, nullptr);
        btn->set_name("inc_btn");

        btn->on_clicked().connect([&clicks, lbl]() {
            ++clicks;
            lbl->set_prop(core::prop_id::text, std::to_string(clicks));
        });
        ent->on_text_changed().connect([&last_entry_text](std::string_view, std::string_view n) {
            last_entry_text = std::string(n);
        });

        std::atomic<bool> quit_requested{false};
        std::atomic<bool> shutdown_on_ui_thread{false};
        const std::thread::id ui_thread_id = std::this_thread::get_id();

        devflow::agent agent(
            devflow::agent_hooks{
                .context = &ctx,
                .dispatcher = &disp,
                .get_root = [&root]() { return root.get(); },
                .set_page = [&active_page](std::string_view page) {
                    active_page = std::string(page);
                    return active_page == "Settings";
                },
                .on_shutdown = [&]() {
                    shutdown_on_ui_thread.store(std::this_thread::get_id() == ui_thread_id, std::memory_order_release);
                    quit_requested.store(true, std::memory_order_release);
                },
            },
            devflow::agent_options{.port = 0, .io_timeout_ms = 2000});

        ASSERT_TRUE(agent.start());
        ASSERT_NE(agent.port(), 0);
        ASSERT_EQ(agent.token().size(), 64U);

        // Drive client requests from another thread while this thread pumps the UI dispatcher.
        std::thread client([port = agent.port(), tok = agent.token()]() {
            const auto r_ready = authed_get(port, "/ready", tok);
            EXPECT_EQ(r_ready.status_code, 200);
            EXPECT_NE(r_ready.body.find("\"ready\":true"), std::string::npos);

            const auto r_tree = authed_get(port, "/tree", tok);
            EXPECT_EQ(r_tree.status_code, 200);
            EXPECT_NE(r_tree.body.find("\"inc_btn\""), std::string::npos);

            // Tap by AutomationId
            const auto r_tap = authed_post(port, "/tap", tok, R"({"id":"inc_auto"})");
            EXPECT_EQ(r_tap.status_code, 200);

            // Set entry text
            const auto r_text = authed_post(port, "/set-text", tok, R"({"id":"name_entry","text":"Ada Lovelace"})");
            EXPECT_EQ(r_text.status_code, 200);

            // Navigate page
            const auto r_page_bad = authed_post(port, "/set-page", tok, R"({"page":"Unknown"})");
            EXPECT_EQ(r_page_bad.status_code, 404);
            const auto r_page_ok = authed_post(port, "/set-page", tok, R"({"page":"Settings"})");
            EXPECT_EQ(r_page_ok.status_code, 200);

            // Clean UI-thread shutdown (never exits process!)
            const auto r_shut = authed_post(port, "/shutdown", tok, R"({})");
            EXPECT_EQ(r_shut.status_code, 200);
        });

        while (!quit_requested.load(std::memory_order_acquire))
        {
            disp.drain();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        disp.drain();
        client.join();
        agent.stop();

        EXPECT_TRUE(shutdown_on_ui_thread.load(std::memory_order_acquire));
        EXPECT_EQ(clicks, 1);
        EXPECT_EQ(lbl->text(), "1");
        EXPECT_EQ(last_entry_text, "Ada Lovelace");
        EXPECT_EQ(active_page, "Settings");
    }
} // namespace natui::tests
