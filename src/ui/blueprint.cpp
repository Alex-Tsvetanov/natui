#include "natui/ui/blueprint.hpp"

#include <algorithm>
#include <unordered_set>

namespace natui::ui
{
    namespace
    {
        void apply_blueprint_props(node& dst, const blueprint& bp)
        {
            if (!bp.key().empty() && dst.key() != bp.key())
            {
                dst.set_key(bp.key());
            }

            // Clear properties previously set manually that are no longer in bp.
            // Only clear properties present in schema range.
            for (const auto& pd : core::all_properties())
            {
                if ((pd.flags & core::k_flag_read_only) != 0U)
                {
                    continue;
                }
                bool in_bp = false;
                for (const auto& p : bp.props())
                {
                    if (p.id == pd.id)
                    {
                        in_bp = true;
                        break;
                    }
                }
                if (!in_bp && dst.is_prop_set(pd.id))
                {
                    dst.clear_prop(pd.id, core::setter_specificity::manual());
                }
            }

            for (const auto& p : bp.props())
            {
                dst.set_prop(p.id, p.value, core::setter_specificity::manual());
            }
        }
    } // namespace

    std::unique_ptr<node> blueprint::materialize(ui_context* ctx) const
    {
        auto n = node::create(kind_, ctx);
        if (!key_.empty())
        {
            n->set_key(key_);
        }
        for (const auto& p : props_)
        {
            n->set_prop(p.id, p.value, core::setter_specificity::manual());
        }
        for (const auto& c : children_)
        {
            n->add_child(c.materialize(ctx));
        }
        return n;
    }

    std::unique_ptr<node> reconcile(std::unique_ptr<node> target, const blueprint& bp, ui_context* ctx)
    {
        if (!target || target->kind() != bp.kind())
        {
            return bp.materialize(ctx);
        }

        if (ctx != nullptr && target->context() != ctx)
        {
            target->attach_context(*ctx);
        }

        apply_blueprint_props(*target, bp);

        const std::size_t new_count = bp.children().size();
        // Match existing children by (kind, key) or positional kind.
        std::size_t idx = 0;
        for (; idx < new_count; ++idx)
        {
            const auto& child_bp = bp.children()[idx];
            // Search matching existing child at >= idx
            std::size_t match_idx = target->child_count();
            for (std::size_t j = idx; j < target->child_count(); ++j)
            {
                const node* cand = target->child_at(j);
                if (cand->kind() == child_bp.kind() && cand->key() == child_bp.key())
                {
                    match_idx = j;
                    break;
                }
            }

            if (match_idx == idx)
            {
                // Reconcile in-place without unmounting/remounting native peers!
                auto& slot = target->child_slot(idx);
                slot = reconcile(std::move(slot), child_bp, ctx);
            }
            else if (match_idx < target->child_count())
            {
                auto existing = target->remove_child_at(match_idx);
                auto updated = reconcile(std::move(existing), child_bp, ctx);
                target->insert_child(idx, std::move(updated));
            }
            else
            {
                target->insert_child(idx, child_bp.materialize(ctx));
            }
        }

        while (target->child_count() > new_count)
        {
            (void)target->remove_child_at(target->child_count() - 1);
        }

        return target;
    }
} // namespace natui::ui
