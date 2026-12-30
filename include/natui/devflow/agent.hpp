#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <thread>

#include "natui/core/dispatcher.hpp"
#include "natui/ui/node.hpp"

namespace natui::devflow
{
    struct agent_options
    {
        std::uint16_t port = 0; // 0 = OS-assigned ephemeral loopback port
        int io_timeout_ms = 2000;
        std::size_t max_header_bytes = 8192;
        std::size_t max_body_bytes = 65536;
    };

    struct agent_hooks
    {
        ui::ui_context* context{nullptr};
        core::dispatcher* dispatcher{nullptr};
        std::function<ui::node*()> get_root;
        std::function<bool(std::string_view page_name)> set_page;
        std::function<void()> on_shutdown;
    };

    /// Debug-only, loopback-bound, CSPRNG-bearer-token-authenticated HTTP/1.1 DevFlow control agent.
    /// Rejects non-loopback Hosts, browser Origin headers, invalid Content-Length, and unsupported Content-Types.
    /// All UI tree mutations are marshalled onto `hooks.dispatcher` via opaque `node_handle` / lookup.
    class agent
    {
    public:
        explicit agent(agent_hooks hooks, agent_options opts = {});
        ~agent();

        agent(const agent&) = delete;
        agent& operator=(const agent&) = delete;
        agent(agent&&) = delete;
        agent& operator=(agent&&) = delete;

        bool start();
        void stop();

        [[nodiscard]] std::uint16_t port() const noexcept
        {
            return bound_port_.load(std::memory_order_acquire);
        }
        [[nodiscard]] const std::string& token() const noexcept
        {
            return token_;
        }
        [[nodiscard]] bool is_running() const noexcept
        {
            return running_.load(std::memory_order_acquire);
        }

    private:
        struct impl;

        void run_accept_loop();

        agent_hooks hooks_;
        agent_options opts_;
        std::string token_;
        std::atomic<std::uint16_t> bound_port_{0};
        std::atomic<bool> running_{false};
        std::atomic<bool> stop_requested_{false};
        std::unique_ptr<impl> impl_;
        std::thread accept_thread_;
    };
} // namespace natui::devflow
