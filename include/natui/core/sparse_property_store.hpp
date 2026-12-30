#pragma once

#include <cstdint>
#include <vector>

#include "natui/core/prop_value.hpp"
#include "natui/core/schema.hpp"
#include "natui/core/specificity.hpp"

namespace natui::core
{
    struct property_slot_entry
    {
        prop_id id{};
        setter_specificity specificity{};
        prop_value value;
    };

    /// Compact sorted sparse store for node properties.
    /// - Zero heap allocations when empty (unstyled node/button).
    /// - Zero std::any, zero per-property lambdas, zero string hashing on hot paths.
    /// - Enforces is_read_only, setter_specificity ordering, from_handler override, and DelayedSetters.
    class sparse_property_store
    {
    public:
        using changed_callback = void (*)(void* ctx, prop_id id, const prop_value& old_val, const prop_value& new_val);
        using internal_key = struct
        {
        };

        [[nodiscard]] const prop_value& get(prop_id id) const noexcept;
        [[nodiscard]] bool is_set(prop_id id) const noexcept;
        [[nodiscard]] setter_specificity active_specificity(prop_id id) const noexcept;

        /// Sets property at given specificity. Throws std::logic_error if read-only (unless internal_set is used).
        bool set(prop_id id, prop_value value, setter_specificity spec = setter_specificity::manual(),
                 void* cb_ctx = nullptr, changed_callback on_changed = nullptr);

        /// Internal write bypassing read-only check (e.g. CanGoBack updated by NavigationPage).
        bool set_readonly(prop_id id, prop_value value, setter_specificity spec = setter_specificity::manual(),
                          void* cb_ctx = nullptr, changed_callback on_changed = nullptr);

        bool clear(prop_id id, setter_specificity spec = setter_specificity::manual(), void* cb_ctx = nullptr,
                   changed_callback on_changed = nullptr);

        [[nodiscard]] const prop_dirty_mask& dirty_mask() const noexcept
        {
            return dirty_mask_;
        }
        void clear_dirty_mask() noexcept
        {
            dirty_mask_ = {};
        }
        void clear_dirty_mask(const prop_dirty_mask& bits) noexcept
        {
            dirty_mask_ &= ~bits;
        }
        void mark_all_set_dirty() noexcept;
        void mark_dirty(prop_id id) noexcept
        {
            dirty_mask_.set(id);
        }

        [[nodiscard]] std::size_t allocated_slots() const noexcept
        {
            return entries_.size();
        }

        template <class T>
        [[nodiscard]] const T& get_as(prop_id id) const
        {
            return std::get<T>(get(id));
        }

    private:
        struct delayed_write
        {
            prop_id id;
            prop_value value;
            setter_specificity spec;
            bool is_clear;
            bool allow_readonly;
        };

        bool apply_write(prop_id id, prop_value value, setter_specificity spec, bool is_clear, bool allow_readonly,
                         void* cb_ctx, changed_callback on_changed);
        [[nodiscard]] const prop_value* find_effective(prop_id id) const noexcept;

        std::vector<property_slot_entry> entries_;
        prop_dirty_mask dirty_mask_{};
        int dispatch_depth_{0};
        std::vector<delayed_write>* active_queue_{nullptr};
    };
} // namespace natui::core
