#pragma once

#include <coroutine>
#include <exception>
#include <optional>
#include <utility>

namespace natui::core
{
    /// Lazy, exception-propagating C++23/26 coroutine task (coroute-interoperable, symmetric transfer).
    template <class T = void>
    class task;

    namespace detail
    {
        struct final_awaiter
        {
            [[nodiscard]] bool await_ready() const noexcept
            {
                return false;
            }

            template <class Promise>
            [[nodiscard]] std::coroutine_handle<> await_suspend(std::coroutine_handle<Promise> h) noexcept
            {
                auto cont = h.promise().continuation;
                return cont ? cont : std::noop_coroutine();
            }

            void await_resume() const noexcept {}
        };

        template <class T>
        struct task_promise_base
        {
            std::coroutine_handle<> continuation{};
            std::exception_ptr exception{};

            [[nodiscard]] std::suspend_always initial_suspend() const noexcept
            {
                return {};
            }

            [[nodiscard]] final_awaiter final_suspend() const noexcept
            {
                return {};
            }

            void unhandled_exception() noexcept
            {
                exception = std::current_exception();
            }
        };
    } // namespace detail

    template <class T>
    class [[nodiscard]] task
    {
    public:
        struct promise_type : detail::task_promise_base<T>
        {
            std::optional<T> value;

            [[nodiscard]] task get_return_object() noexcept
            {
                return task{std::coroutine_handle<promise_type>::from_promise(*this)};
            }

            template <class U>
            void return_value(U&& v)
            {
                value.emplace(std::forward<U>(v));
            }
        };

        using handle_type = std::coroutine_handle<promise_type>;

        task() noexcept = default;
        explicit task(handle_type h) noexcept : handle_(h) {}

        task(task&& other) noexcept : handle_(std::exchange(other.handle_, {})) {}

        task& operator=(task&& other) noexcept
        {
            if (this != &other)
            {
                if (handle_)
                {
                    handle_.destroy();
                }
                handle_ = std::exchange(other.handle_, {});
            }
            return *this;
        }

        task(const task&) = delete;
        task& operator=(const task&) = delete;

        ~task()
        {
            if (handle_)
            {
                handle_.destroy();
            }
        }

        [[nodiscard]] bool valid() const noexcept
        {
            return static_cast<bool>(handle_);
        }

        [[nodiscard]] bool await_ready() const noexcept
        {
            return handle_.done();
        }

        [[nodiscard]] std::coroutine_handle<> await_suspend(std::coroutine_handle<> awaiting) noexcept
        {
            handle_.promise().continuation = awaiting;
            return handle_;
        }

        T await_resume()
        {
            auto& p = handle_.promise();
            if (p.exception)
            {
                std::rethrow_exception(p.exception);
            }
            return std::move(*p.value);
        }

        T sync_wait()
        {
            handle_.resume();
            while (!handle_.done())
            {
                handle_.resume();
            }
            return await_resume();
        }

    private:
        handle_type handle_{};
    };

    template <>
    class [[nodiscard]] task<void>
    {
    public:
        struct promise_type : detail::task_promise_base<void>
        {
            [[nodiscard]] task get_return_object() noexcept
            {
                return task{std::coroutine_handle<promise_type>::from_promise(*this)};
            }

            void return_void() const noexcept {}
        };

        using handle_type = std::coroutine_handle<promise_type>;

        task() noexcept = default;
        explicit task(handle_type h) noexcept : handle_(h) {}

        task(task&& other) noexcept : handle_(std::exchange(other.handle_, {})) {}

        task& operator=(task&& other) noexcept
        {
            if (this != &other)
            {
                if (handle_)
                {
                    handle_.destroy();
                }
                handle_ = std::exchange(other.handle_, {});
            }
            return *this;
        }

        task(const task&) = delete;
        task& operator=(const task&) = delete;

        ~task()
        {
            if (handle_)
            {
                handle_.destroy();
            }
        }

        [[nodiscard]] bool valid() const noexcept
        {
            return static_cast<bool>(handle_);
        }

        [[nodiscard]] bool await_ready() const noexcept
        {
            return handle_.done();
        }

        [[nodiscard]] std::coroutine_handle<> await_suspend(std::coroutine_handle<> awaiting) noexcept
        {
            handle_.promise().continuation = awaiting;
            return handle_;
        }

        void await_resume()
        {
            auto& p = handle_.promise();
            if (p.exception)
            {
                std::rethrow_exception(p.exception);
            }
        }

        void sync_wait()
        {
            handle_.resume();
            while (!handle_.done())
            {
                handle_.resume();
            }
            await_resume();
        }

    private:
        handle_type handle_{};
    };
} // namespace natui::core
