#pragma once

#include <chrono>
#include <coroutine>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

#include "natui/core/move_only_function.hpp"
#include "natui/core/signal.hpp"

namespace natui::core
{
    class dispatcher;

    /// Awaitable that resumes the current coroutine on the UI dispatcher thread.
    struct resume_on_ui_awaitable
    {
        dispatcher* disp{nullptr};

        [[nodiscard]] bool await_ready() const noexcept;
        void await_suspend(std::coroutine_handle<> h) const;
        void await_resume() const noexcept {}
    };

    /// Pure UI-thread dispatcher abstraction implemented natively by every platform backend.
    class dispatcher
    {
    public:
        dispatcher() = default;
        virtual ~dispatcher() = default;
        dispatcher(const dispatcher&) = delete;
        dispatcher& operator=(const dispatcher&) = delete;
        dispatcher(dispatcher&&) = delete;
        dispatcher& operator=(dispatcher&&) = delete;

        [[nodiscard]] virtual bool is_on_ui_thread() const noexcept = 0;
        virtual void post(move_only_function<void()> fn) = 0;

        [[nodiscard]] resume_on_ui_awaitable resume_on_ui() noexcept
        {
            return resume_on_ui_awaitable{this};
        }
    };

    inline bool resume_on_ui_awaitable::await_ready() const noexcept
    {
        return disp == nullptr || disp->is_on_ui_thread();
    }

    inline void resume_on_ui_awaitable::await_suspend(std::coroutine_handle<> h) const
    {
        if (disp != nullptr)
        {
            disp->post([h]() mutable { h.resume(); });
        }
        else
        {
            h.resume();
        }
    }

    /// Thread-safe, deterministic in-memory dispatcher for headless unit tests.
    class manual_dispatcher final : public dispatcher
    {
    public:
        manual_dispatcher() = default;

        [[nodiscard]] bool is_on_ui_thread() const noexcept override;
        void post(move_only_function<void()> fn) override;

        std::size_t drain();
        [[nodiscard]] std::size_t pending_count() const;

    private:
        mutable std::mutex mutex_;
        std::vector<move_only_function<void()>> queue_;
    };

    /// Thread-safe, re-entrancy-safe repeating/one-shot test timer.
    class manual_timer
    {
    public:
        manual_timer() = default;
        ~manual_timer()
        {
            stop();
        }

        manual_timer(const manual_timer&) = delete;
        manual_timer& operator=(const manual_timer&) = delete;
        manual_timer(manual_timer&&) = delete;
        manual_timer& operator=(manual_timer&&) = delete;

        void set_interval(std::chrono::milliseconds interval) noexcept;
        void set_repeating(bool repeating) noexcept;
        void start();
        void stop() noexcept;
        [[nodiscard]] bool is_running() const noexcept;

        void advance(std::chrono::milliseconds elapsed);

        signal<> tick;

    private:
        struct state
        {
            bool running = false;
            bool repeating = true;
            std::chrono::milliseconds interval{16};
            std::chrono::milliseconds accumulator{0};
        };

        std::shared_ptr<state> state_ = std::make_shared<state>();
    };
} // namespace natui::core
