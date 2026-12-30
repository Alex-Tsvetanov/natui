#pragma once

#include <utility>

#include "natui/core/move_only_function.hpp"
#include "natui/core/signal.hpp"

namespace natui::core
{
    /// Unified bindable command interface across all interactive controls.
    class i_command
    {
    public:
        i_command() = default;
        virtual ~i_command() = default;
        i_command(const i_command&) = delete;
        i_command& operator=(const i_command&) = delete;
        i_command(i_command&&) = delete;
        i_command& operator=(i_command&&) = delete;

        [[nodiscard]] virtual bool can_execute() const = 0;
        virtual void execute() = 0;

        signal<> can_execute_changed;
    };

    class relay_command final : public i_command
    {
    public:
        using execute_fn = move_only_function<void()>;
        using can_execute_fn = move_only_function<bool()>;

        explicit relay_command(execute_fn exec, can_execute_fn can_exec = {})
            : exec_(std::move(exec)), can_exec_(std::move(can_exec))
        {
        }

        [[nodiscard]] bool can_execute() const override
        {
            return can_exec_ ? can_exec_() : true;
        }

        void execute() override
        {
            if (exec_ && can_execute())
            {
                exec_();
            }
        }

        void notify_can_execute_changed()
        {
            can_execute_changed.emit();
        }

    private:
        execute_fn exec_;
        can_execute_fn can_exec_;
    };
} // namespace natui::core
