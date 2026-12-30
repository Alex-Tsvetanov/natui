#pragma once

#include <chrono>

#include "natui/core/signal.hpp"

namespace natui::core
{
    /// Pure frame-clock abstraction implemented by CADisplayLink / Choreographer / CompositionTarget / GdkFrameClock.
    class frame_clock
    {
    public:
        frame_clock() = default;
        virtual ~frame_clock() = default;
        frame_clock(const frame_clock&) = delete;
        frame_clock& operator=(const frame_clock&) = delete;
        frame_clock(frame_clock&&) = delete;
        frame_clock& operator=(frame_clock&&) = delete;

        virtual void start() = 0;
        virtual void stop() = 0;
        [[nodiscard]] virtual bool is_running() const noexcept = 0;

        signal<std::chrono::nanoseconds> frame;
    };

    class manual_frame_clock final : public frame_clock
    {
    public:
        void start() override
        {
            running_ = true;
        }
        void stop() override
        {
            running_ = false;
        }
        [[nodiscard]] bool is_running() const noexcept override
        {
            return running_;
        }

        void step(std::chrono::nanoseconds dt = std::chrono::milliseconds{16})
        {
            if (running_)
            {
                now_ += dt;
                frame.emit(now_);
            }
        }

    private:
        bool running_ = false;
        std::chrono::nanoseconds now_{0};
    };
} // namespace natui::core
