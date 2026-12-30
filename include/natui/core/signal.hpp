#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "natui/core/move_only_function.hpp"

namespace natui::core
{
    using connection_id = std::uint64_t;

    namespace detail
    {
        struct signal_slot_base
        {
            std::atomic<bool> alive{true};
            connection_id id{0};
        };
    } // namespace detail

    /// RAII token that disconnects a signal subscriber deterministically on destruction.
    class scoped_connection
    {
    public:
        scoped_connection() noexcept = default;
        scoped_connection(move_only_function<void()> disconnect_fn) noexcept
            : disconnect_(std::move(disconnect_fn))
        {
        }

        scoped_connection(scoped_connection&& other) noexcept
            : disconnect_(std::move(other.disconnect_))
        {
        }

        scoped_connection& operator=(scoped_connection&& other) noexcept
        {
            if (this != &other)
            {
                reset();
                disconnect_ = std::move(other.disconnect_);
            }
            return *this;
        }

        scoped_connection(const scoped_connection&) = delete;
        scoped_connection& operator=(const scoped_connection&) = delete;

        ~scoped_connection()
        {
            reset();
        }

        void reset() noexcept
        {
            if (disconnect_)
            {
                auto fn = std::move(disconnect_);
                disconnect_.reset();
                fn();
            }
        }

        [[nodiscard]] explicit operator bool() const noexcept
        {
            return static_cast<bool>(disconnect_);
        }

    private:
        move_only_function<void()> disconnect_;
    };

    /// Disconnect-safe signal: skips any subscriber disconnected mid-emission (prevents peer-destruction UAF).
    template <class... Args>
    class signal
    {
    public:
        using callback_type = move_only_function<void(Args...)>;

        signal() = default;
        ~signal()
        {
            clear();
        }

        signal(const signal&) = delete;
        signal& operator=(const signal&) = delete;
        signal(signal&&) = delete;
        signal& operator=(signal&&) = delete;

        connection_id connect(callback_type cb)
        {
            if (!cb)
            {
                return 0;
            }
            if (!liveness_)
            {
                liveness_ = std::make_shared<std::atomic<bool>>(true);
            }
            const connection_id id = ++next_id_;
            auto st = std::make_shared<slot_state>(id, std::move(cb));
            slots_.push_back(std::move(st));
            return id;
        }

        [[nodiscard]] scoped_connection connect_scoped(callback_type cb)
        {
            const connection_id id = connect(std::move(cb));
            if (id == 0)
            {
                return {};
            }
            std::weak_ptr<std::atomic<bool>> weak_live = liveness_;
            return scoped_connection([this, weak_live = std::move(weak_live), id]() noexcept {
                if (auto live = weak_live.lock(); live && live->load(std::memory_order_acquire))
                {
                    disconnect(id);
                }
            });
        }

        void disconnect(connection_id id) noexcept
        {
            if (id == 0)
            {
                return;
            }
            for (auto it = slots_.begin(); it != slots_.end(); ++it)
            {
                if ((*it)->id == id)
                {
                    (*it)->alive.store(false, std::memory_order_release);
                    slots_.erase(it);
                    return;
                }
            }
        }

        void clear() noexcept
        {
            if (liveness_)
            {
                liveness_->store(false, std::memory_order_release);
            }
            for (const auto& s : slots_)
            {
                s->alive.store(false, std::memory_order_release);
            }
            slots_.clear();
        }

        void emit(Args... args) const
        {
            if (slots_.empty())
            {
                return;
            }
            // Snapshot shared slot states so handlers can safely connect/disconnect/destroy siblings mid-emit.
            auto snapshot = slots_;
            for (const auto& s : snapshot)
            {
                if (s->alive.load(std::memory_order_acquire) && s->fn)
                {
                    s->fn(args...);
                }
            }
        }

        [[nodiscard]] std::size_t subscriber_count() const noexcept
        {
            return slots_.size();
        }

    private:
        struct slot_state
        {
            std::atomic<bool> alive{true};
            connection_id id{0};
            callback_type fn;

            slot_state(connection_id cid, callback_type cb)
                : id(cid), fn(std::move(cb))
            {
            }
        };

        std::shared_ptr<std::atomic<bool>> liveness_;
        std::vector<std::shared_ptr<slot_state>> slots_;
        connection_id next_id_{0};
    };
} // namespace natui::core
