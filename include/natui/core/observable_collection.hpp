#pragma once

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <utility>
#include <vector>

#include "natui/core/signal.hpp"

namespace natui::core
{
    enum class collection_action
    {
        add,
        remove,
        replace,
        move,
        reset
    };

    struct collection_changed_args
    {
        collection_action action{collection_action::reset};
        std::size_t new_index{0};
        std::size_t new_count{0};
        std::size_t old_index{0};
        std::size_t old_count{0};
    };

    /// Bounds-checked, overflow-safe, re-entrancy-guarded observable collection.
    template <class T>
    class observable_collection
    {
    public:
        using iterator = typename std::vector<T>::const_iterator;

        [[nodiscard]] std::size_t size() const noexcept
        {
            return items_.size();
        }
        [[nodiscard]] bool empty() const noexcept
        {
            return items_.empty();
        }
        [[nodiscard]] const T& operator[](std::size_t i) const
        {
            return items_.at(i);
        }
        [[nodiscard]] iterator begin() const noexcept
        {
            return items_.begin();
        }
        [[nodiscard]] iterator end() const noexcept
        {
            return items_.end();
        }

        void add(T item)
        {
            check_reentrancy();
            const std::size_t idx = items_.size();
            items_.push_back(std::move(item));
            emit_change({collection_action::add, idx, 1, 0, 0});
        }

        void insert(std::size_t index, T item)
        {
            check_reentrancy();
            if (index > items_.size())
            {
                throw std::out_of_range("observable_collection::insert index out of range");
            }
            items_.insert(items_.begin() + static_cast<std::ptrdiff_t>(index), std::move(item));
            emit_change({collection_action::add, index, 1, 0, 0});
        }

        void set(std::size_t index, T item)
        {
            check_reentrancy();
            require_range(index, 1);
            items_[index] = std::move(item);
            emit_change({collection_action::replace, index, 1, index, 1});
        }

        void remove_at(std::size_t index, std::size_t count = 1)
        {
            check_reentrancy();
            require_range(index, count);
            if (count == 0)
            {
                return;
            }
            const auto first = items_.begin() + static_cast<std::ptrdiff_t>(index);
            items_.erase(first, first + static_cast<std::ptrdiff_t>(count));
            emit_change({collection_action::remove, 0, 0, index, count});
        }

        void replace_range(std::size_t index, std::size_t old_count, std::vector<T> replacements)
        {
            check_reentrancy();
            require_range(index, old_count);
            const std::size_t new_count = replacements.size();
            const auto first = items_.begin() + static_cast<std::ptrdiff_t>(index);
            auto pos = items_.erase(first, first + static_cast<std::ptrdiff_t>(old_count));
            items_.insert(pos, std::make_move_iterator(replacements.begin()),
                          std::make_move_iterator(replacements.end()));
            emit_change({collection_action::replace, index, new_count, index, old_count});
        }

        /// Moves `count` elements starting at `old_index` so they occupy `new_index` in the resulting collection.
        void move(std::size_t old_index, std::size_t new_index, std::size_t count = 1)
        {
            check_reentrancy();
            require_range(old_index, count);
            require_range(new_index, count);
            if (count == 0 || old_index == new_index)
            {
                return;
            }
            const auto old_first = items_.begin() + static_cast<std::ptrdiff_t>(old_index);
            const auto old_last = old_first + static_cast<std::ptrdiff_t>(count);
            if (new_index > old_index)
            {
                const auto target_end =
                    items_.begin() + static_cast<std::ptrdiff_t>(new_index + count);
                std::rotate(old_first, old_last, target_end);
            }
            else
            {
                const auto new_first = items_.begin() + static_cast<std::ptrdiff_t>(new_index);
                std::rotate(new_first, old_first, old_last);
            }
            emit_change({collection_action::move, new_index, count, old_index, count});
        }

        void clear()
        {
            check_reentrancy();
            if (items_.empty())
            {
                return;
            }
            const std::size_t prev = items_.size();
            items_.clear();
            emit_change({collection_action::reset, 0, 0, 0, prev});
        }

        signal<const collection_changed_args&> collection_changed;

    private:
        struct reentrancy_guard
        {
            int& depth;
            explicit reentrancy_guard(int& d) noexcept : depth(d)
            {
                ++depth;
            }
            ~reentrancy_guard() noexcept
            {
                --depth;
            }
        };

        void check_reentrancy() const
        {
            if (notify_depth_ > 0 && collection_changed.subscriber_count() > 1)
            {
                throw std::logic_error("observable_collection: re-entrant mutation while notifying subscribers");
            }
        }

        void require_range(std::size_t index, std::size_t count) const
        {
            // Overflow-safe check: avoids unsigned `index + count` wraparound!
            if (index > items_.size() || count > items_.size() - index)
            {
                throw std::out_of_range("observable_collection: index/count out of range");
            }
        }

        void emit_change(const collection_changed_args& args)
        {
            const reentrancy_guard guard(notify_depth_);
            collection_changed.emit(args);
        }

        std::vector<T> items_;
        int notify_depth_{0};
    };
} // namespace natui::core
