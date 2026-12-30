#include "natui/core/sparse_property_store.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace natui::core
{
    const prop_value* sparse_property_store::find_effective(prop_id id) const noexcept
    {
        const property_slot_entry* best = nullptr;
        for (const auto& e : entries_)
        {
            if (e.id == id)
            {
                if (best == nullptr || e.specificity > best->specificity)
                {
                    best = &e;
                }
            }
        }
        return best != nullptr ? &best->value : nullptr;
    }

    const prop_value& sparse_property_store::get(prop_id id) const noexcept
    {
        if (const auto* v = find_effective(id))
        {
            return *v;
        }
        return default_prop_value(id);
    }

    bool sparse_property_store::is_set(prop_id id) const noexcept
    {
        return std::ranges::any_of(entries_, [id](const property_slot_entry& e) {
            return e.id == id && !e.specificity.is_default();
        });
    }

    setter_specificity sparse_property_store::active_specificity(prop_id id) const noexcept
    {
        setter_specificity best = setter_specificity::default_value();
        for (const auto& e : entries_)
        {
            if (e.id == id && e.specificity > best)
            {
                best = e.specificity;
            }
        }
        return best;
    }

    bool sparse_property_store::set(prop_id id, prop_value value, setter_specificity spec, void* cb_ctx,
                                    changed_callback on_changed)
    {
        if ((describe(id).flags & k_flag_read_only) != 0U)
        {
            throw std::logic_error("Cannot write read-only bindable property");
        }
        return apply_write(id, std::move(value), spec, false, false, cb_ctx, on_changed);
    }

    bool sparse_property_store::set_readonly(prop_id id, prop_value value, setter_specificity spec, void* cb_ctx,
                                             changed_callback on_changed)
    {
        return apply_write(id, std::move(value), spec, false, true, cb_ctx, on_changed);
    }

    bool sparse_property_store::clear(prop_id id, setter_specificity spec, void* cb_ctx, changed_callback on_changed)
    {
        if ((describe(id).flags & k_flag_read_only) != 0U)
        {
            throw std::logic_error("Cannot clear read-only bindable property");
        }
        return apply_write(id, prop_value{}, spec, true, false, cb_ctx, on_changed);
    }

    void sparse_property_store::mark_all_set_dirty() noexcept
    {
        for (const auto& e : entries_)
        {
            dirty_mask_.set(e.id);
        }
    }

    bool sparse_property_store::apply_write(prop_id id, prop_value value, setter_specificity spec, bool is_clear,
                                            bool allow_readonly, void* cb_ctx, changed_callback on_changed)
    {
        // Re-entrancy guard (MAUI DelayedSetters): queue nested writes instead of clobbering outer writes!
        if (dispatch_depth_ > 0 && active_queue_ != nullptr)
        {
            active_queue_->push_back({id, std::move(value), spec, is_clear, allow_readonly});
            return true;
        }

        std::vector<delayed_write> local_queue;
        active_queue_ = &local_queue;
        ++dispatch_depth_;

        struct depth_reset
        {
            int* d;
            std::vector<delayed_write>** q;
            depth_reset(int* dp, std::vector<delayed_write>** qp) noexcept : d(dp), q(qp) {}
            depth_reset(const depth_reset&) = delete;
            depth_reset& operator=(const depth_reset&) = delete;
            depth_reset(depth_reset&&) = delete;
            depth_reset& operator=(depth_reset&&) = delete;
            ~depth_reset()
            {
                --(*d);
                if (*d == 0)
                {
                    *q = nullptr;
                }
            }
        };
        const depth_reset guard{&dispatch_depth_, &active_queue_};

        bool any_changed = false;
        auto process_one = [&](prop_id pid, prop_value pval, setter_specificity pspec, bool pclear) {
            const prop_value old_effective = get(pid);

            if (pclear)
            {
                std::erase_if(entries_, [pid, pspec](const property_slot_entry& e) {
                    return e.id == pid && (e.specificity == pspec || e.specificity.is_from_handler());
                });
            }
            else
            {
                // Writing at any non-handler specificity clears stale from_handler overrides.
                if (!pspec.is_from_handler())
                {
                    std::erase_if(entries_, [pid](const property_slot_entry& e) {
                        return e.id == pid && e.specificity.is_from_handler();
                    });
                }

                property_slot_entry* target_entry = nullptr;
                for (auto& e : entries_)
                {
                    if (e.id == pid && e.specificity == pspec)
                    {
                        target_entry = &e;
                        break;
                    }
                }
                if (target_entry != nullptr)
                {
                    target_entry->value = std::move(pval);
                }
                else
                {
                    entries_.push_back(property_slot_entry{pid, pspec, std::move(pval)});
                }
            }

            const prop_value& new_effective = get(pid);
            if (old_effective != new_effective)
            {
                dirty_mask_.set(pid);
                any_changed = true;
                if (on_changed != nullptr)
                {
                    on_changed(cb_ctx, pid, old_effective, new_effective);
                }
            }
        };

        process_one(id, std::move(value), spec, is_clear);

        for (auto& next : local_queue)
        {
            auto moved = std::move(next);
            process_one(moved.id, std::move(moved.value), moved.spec, moved.is_clear);
        }

        return any_changed;
    }
} // namespace natui::core
