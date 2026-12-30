#pragma once

#include <functional>
#include <memory>
#include <string_view>

#include "natui/core/dispatcher.hpp"
#include "natui/core/frame_clock.hpp"
#include "natui/gfx/geometry.hpp"
#include "natui/hosting/backend.hpp"
#include "natui/ui/blueprint.hpp"
#include "natui/ui/node.hpp"

namespace natui::hosting
{
    /// Top-level native application host managing UI context, platform peers, layout pass, and event loop.
    /// Zero static/global shared_ptrs; deterministic two-phase native unmount before teardown.
    class app
    {
    public:
        app();
        ~app();

        app(const app&) = delete;
        app& operator=(const app&) = delete;
        app(app&&) = delete;
        app& operator=(app&&) = delete;

        [[nodiscard]] std::string_view backend_name() const noexcept;
        [[nodiscard]] ui::ui_context& context() noexcept
        {
            return context_;
        }
        [[nodiscard]] const ui::ui_context& context() const noexcept
        {
            return context_;
        }
        [[nodiscard]] core::dispatcher& dispatcher() noexcept;
        [[nodiscard]] core::frame_clock& frame_clock() noexcept;
        [[nodiscard]] ui::node* root() noexcept
        {
            return root_.get();
        }
        [[nodiscard]] const ui::node* root() const noexcept
        {
            return root_.get();
        }

        void mount_root(std::unique_ptr<ui::node> root_node, gfx::size viewport = {800.0, 600.0});
        void mount_screen(const ui::blueprint& screen, gfx::size viewport = {800.0, 600.0});
        void layout_and_flush(gfx::size viewport);
        [[nodiscard]] bool capture_png(gfx::size viewport, double top_inset, double scale, std::string_view png_path,
                                       double ui_scale = 1.0, double bottom_inset = 0.0);

        int run(const std::function<void(app&)>& on_started = {});
        void quit();

    private:
        std::unique_ptr<platform_runtime> runtime_;
        ui::ui_context context_;
        std::unique_ptr<ui::node> root_;
        gfx::size last_viewport_{800.0, 600.0};
    };
} // namespace natui::hosting
