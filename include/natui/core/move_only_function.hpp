#pragma once

#include <array>
#include <cstddef>
#include <functional>
#include <memory>
#include <new>
#include <type_traits>
#include <utility>

namespace natui::core
{
    /// Move-only type-erased callable with 32-byte small-buffer optimization (zero heap alloc for [this]/[handle] lambdas).
    template <class Signature>
    class move_only_function;

    template <class R, class... Args>
    class move_only_function<R(Args...)>
    {
    public:
        move_only_function() noexcept = default;
        move_only_function(std::nullptr_t) noexcept {}

        template <class F>
            requires(!std::is_same_v<std::decay_t<F>, move_only_function> &&
                     std::is_invocable_r_v<R, std::decay_t<F>&, Args...>)
        move_only_function(F&& fn)
        {
            using Fn = std::decay_t<F>;
            if constexpr (sizeof(Fn) <= k_sbo_size && alignof(Fn) <= alignof(std::max_align_t) &&
                          std::is_nothrow_move_constructible_v<Fn>)
            {
                // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
                std::construct_at(reinterpret_cast<Fn*>(sbo_.data()), std::forward<F>(fn));
                ops_ = get_sbo_ops<Fn>();
            }
            else
            {
                auto heap_ptr = std::make_unique<Fn>(std::forward<F>(fn));
                // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast,cppcoreguidelines-owning-memory)
                std::construct_at(reinterpret_cast<Fn**>(sbo_.data()), heap_ptr.release());
                ops_ = get_heap_ops<Fn>();
            }
        }

        move_only_function(move_only_function&& other) noexcept
        {
            move_from(other);
        }

        move_only_function& operator=(move_only_function&& other) noexcept
        {
            if (this != &other)
            {
                reset();
                move_from(other);
            }
            return *this;
        }

        move_only_function(const move_only_function&) = delete;
        move_only_function& operator=(const move_only_function&) = delete;

        ~move_only_function()
        {
            reset();
        }

        explicit operator bool() const noexcept
        {
            return ops_ != nullptr;
        }

        R operator()(Args... args) const
        {
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-const-cast)
            return ops_->invoke(const_cast<std::byte*>(sbo_.data()), std::forward<Args>(args)...);
        }

        void reset() noexcept
        {
            if (ops_ != nullptr)
            {
                ops_->destroy(sbo_.data());
                ops_ = nullptr;
            }
        }

    private:
        static constexpr std::size_t k_sbo_size = 32;

        struct vtable
        {
            R (*invoke)(std::byte*, Args&&...);
            void (*move)(std::byte* dst, std::byte* src) noexcept;
            void (*destroy)(std::byte*) noexcept;
        };

        template <class Fn>
        static R sbo_invoke(std::byte* buf, Args&&... args)
        {
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
            auto& fn = *std::launder(reinterpret_cast<Fn*>(buf));
            if constexpr (std::is_void_v<R>)
            {
                std::invoke(fn, std::forward<Args>(args)...);
            }
            else
            {
                return std::invoke(fn, std::forward<Args>(args)...);
            }
        }

        template <class Fn>
        static void sbo_move(std::byte* dst, std::byte* src) noexcept
        {
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
            auto& s = *std::launder(reinterpret_cast<Fn*>(src));
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
            std::construct_at(reinterpret_cast<Fn*>(dst), std::move(s));
            std::destroy_at(&s);
        }

        template <class Fn>
        static void sbo_destroy(std::byte* buf) noexcept
        {
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
            std::destroy_at(std::launder(reinterpret_cast<Fn*>(buf)));
        }

        template <class Fn>
        [[nodiscard]] static const vtable* get_sbo_ops() noexcept
        {
            static constexpr vtable tbl{&sbo_invoke<Fn>, &sbo_move<Fn>, &sbo_destroy<Fn>};
            return &tbl;
        }

        template <class Fn>
        static R heap_invoke(std::byte* buf, Args&&... args)
        {
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
            auto* fn = *std::launder(reinterpret_cast<Fn**>(buf));
            if constexpr (std::is_void_v<R>)
            {
                std::invoke(*fn, std::forward<Args>(args)...);
            }
            else
            {
                return std::invoke(*fn, std::forward<Args>(args)...);
            }
        }

        template <class Fn>
        static void heap_move(std::byte* dst, std::byte* src) noexcept
        {
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
            auto** s = std::launder(reinterpret_cast<Fn**>(src));
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
            std::construct_at(reinterpret_cast<Fn**>(dst), *s);
            *s = nullptr;
        }

        template <class Fn>
        static void heap_destroy(std::byte* buf) noexcept
        {
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast,cppcoreguidelines-owning-memory)
            auto* fn = *std::launder(reinterpret_cast<Fn**>(buf));
            // NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
            delete fn;
        }

        template <class Fn>
        [[nodiscard]] static const vtable* get_heap_ops() noexcept
        {
            static constexpr vtable tbl{&heap_invoke<Fn>, &heap_move<Fn>, &heap_destroy<Fn>};
            return &tbl;
        }

        void move_from(move_only_function& other) noexcept
        {
            if (other.ops_ != nullptr)
            {
                other.ops_->move(sbo_.data(), other.sbo_.data());
                ops_ = other.ops_;
                other.ops_ = nullptr;
            }
        }

        alignas(std::max_align_t) std::array<std::byte, k_sbo_size> sbo_{};
        const vtable* ops_ = nullptr;
    };
} // namespace natui::core
