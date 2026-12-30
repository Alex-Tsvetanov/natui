#pragma once

#include <cstdint>
#include <mutex>
#include <vector>

namespace natui::core
{
    /// Opaque 64-bit generation-indexed handle safe to pass across Obj-C++, JNI, WinRT, and GTK boundaries.
    struct node_handle
    {
        std::uint64_t raw = 0;

        [[nodiscard]] constexpr bool is_null() const noexcept
        {
            return raw == 0;
        }

        [[nodiscard]] constexpr explicit operator bool() const noexcept
        {
            return raw != 0;
        }

        [[nodiscard]] constexpr std::uint32_t slot() const noexcept
        {
            return static_cast<std::uint32_t>(raw & 0xFFFFFFFFULL);
        }

        [[nodiscard]] constexpr std::uint32_t generation() const noexcept
        {
            return static_cast<std::uint32_t>(raw >> 32U);
        }

        [[nodiscard]] static constexpr node_handle make(std::uint32_t slot_idx, std::uint32_t gen) noexcept
        {
            return node_handle{(static_cast<std::uint64_t>(gen) << 32U) | static_cast<std::uint64_t>(slot_idx)};
        }

        friend constexpr bool operator==(node_handle, node_handle) noexcept = default;
    };

    /// Generation-indexed handle table preventing use-after-free on native OS callbacks.
    template <class T>
    class handle_table
    {
    public:
        node_handle insert(T* ptr)
        {
            if (ptr == nullptr)
            {
                return {};
            }
            const std::scoped_lock lock(mutex_);
            std::uint32_t slot_idx = 0;
            if (!free_slots_.empty())
            {
                slot_idx = free_slots_.back();
                free_slots_.pop_back();
            }
            else
            {
                slot_idx = static_cast<std::uint32_t>(slots_.size());
                slots_.push_back(entry{});
            }
            auto& e = slots_[slot_idx];
            if (e.generation == 0)
            {
                e.generation = 1;
            }
            e.ptr = ptr;
            return node_handle::make(slot_idx, e.generation);
        }

        /// Resolves handle on the owning UI thread; returns nullptr if stale or detached.
        [[nodiscard]] T* resolve(node_handle h) const
        {
            if (h.is_null())
            {
                return nullptr;
            }
            const std::scoped_lock lock(mutex_);
            const auto idx = h.slot();
            if (idx >= slots_.size())
            {
                return nullptr;
            }
            const auto& e = slots_[idx];
            if (e.generation != h.generation())
            {
                return nullptr;
            }
            return e.ptr;
        }

        /// Executes fn(T*) while holding the table lock for cross-thread existence verification.
        /// Note: fn must NOT re-enter this handle_table.
        template <class Fn>
        bool with_locked(node_handle h, Fn&& fn) const
        {
            if (h.is_null())
            {
                return false;
            }
            const std::scoped_lock lock(mutex_);
            const auto idx = h.slot();
            if (idx >= slots_.size())
            {
                return false;
            }
            const auto& e = slots_[idx];
            if (e.generation != h.generation() || e.ptr == nullptr)
            {
                return false;
            }
            std::forward<Fn>(fn)(e.ptr);
            return true;
        }

        void remove(node_handle h)
        {
            if (h.is_null())
            {
                return;
            }
            const std::scoped_lock lock(mutex_);
            const auto idx = h.slot();
            if (idx >= slots_.size())
            {
                return;
            }
            auto& e = slots_[idx];
            if (e.generation != h.generation() || e.ptr == nullptr)
            {
                return;
            }
            e.ptr = nullptr;
            ++e.generation;
            if (e.generation == 0)
            {
                e.generation = 1; // never generate 0 (reserved for null/invalid)
            }
            free_slots_.push_back(idx);
        }

        [[nodiscard]] std::size_t live_count() const
        {
            const std::scoped_lock lock(mutex_);
            return slots_.size() - free_slots_.size();
        }

    private:
        struct entry
        {
            T* ptr = nullptr;
            std::uint32_t generation = 1;
        };

        mutable std::mutex mutex_;
        std::vector<entry> slots_;
        std::vector<std::uint32_t> free_slots_;
    };
} // namespace natui::core
