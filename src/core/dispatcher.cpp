#include "natui/core/dispatcher.hpp"

#include <algorithm>
#include <thread>

namespace natui::core
{
    bool manual_dispatcher::is_on_ui_thread() const noexcept
    {
        return true;
    }

    void manual_dispatcher::post(move_only_function<void()> fn)
    {
        if (!fn)
        {
            return;
        }
        const std::scoped_lock lock(mutex_);
        queue_.push_back(std::move(fn));
    }

    std::size_t manual_dispatcher::drain()
    {
        std::size_t executed = 0;
        constexpr std::size_t k_max_iterations = 10000;
        while (executed < k_max_iterations)
        {
            std::vector<move_only_function<void()>> batch;
            {
                const std::scoped_lock lock(mutex_);
                if (queue_.empty())
                {
                    break;
                }
                batch.swap(queue_);
            }
            for (auto& fn : batch)
            {
                if (fn)
                {
                    fn();
                    ++executed;
                }
            }
        }
        return executed;
    }

    std::size_t manual_dispatcher::pending_count() const
    {
        const std::scoped_lock lock(mutex_);
        return queue_.size();
    }

    void manual_timer::set_interval(std::chrono::milliseconds interval) noexcept
    {
        state_->interval = std::max(std::chrono::milliseconds{1}, interval);
    }

    void manual_timer::set_repeating(bool repeating) noexcept
    {
        state_->repeating = repeating;
    }

    void manual_timer::start()
    {
        state_->running = true;
        state_->accumulator = std::chrono::milliseconds{0};
    }

    void manual_timer::stop() noexcept
    {
        state_->running = false;
    }

    bool manual_timer::is_running() const noexcept
    {
        return state_->running;
    }

    void manual_timer::advance(std::chrono::milliseconds elapsed)
    {
        // Pin state via shared_ptr so if a tick handler destroys `this`, we never UAF.
        auto st = state_;
        if (!st->running || elapsed.count() <= 0)
        {
            return;
        }
        st->accumulator += elapsed;
        constexpr int k_max_ticks = 1024;
        int ticks = 0;
        while (st->running && st->accumulator >= st->interval && ticks < k_max_ticks)
        {
            st->accumulator -= st->interval;
            ++ticks;
            tick.emit();
            if (!st->repeating)
            {
                st->running = false;
                break;
            }
        }
    }
} // namespace natui::core
