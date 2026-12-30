#include "natui/core/style.hpp"

#include <stdexcept>

#include "natui/core/sparse_property_store.hpp"

namespace natui::core
{
    void style::set_based_on(std::shared_ptr<style> base)
    {
        if (base.get() == this)
        {
            throw std::invalid_argument("style cannot be based on itself");
        }
        // Check cycle through existing based_on chain.
        const style* cur = base.get();
        while (cur != nullptr)
        {
            if (cur == this)
            {
                throw std::invalid_argument("cyclic style::based_on detected");
            }
            cur = cur->based_on_.get();
        }
        based_on_ = std::move(base);
    }

    void style::add_setter(prop_id id, prop_value value)
    {
        for (auto& s : setters_)
        {
            if (s.id == id)
            {
                s.value = std::move(value);
                return;
            }
        }
        setters_.push_back(style_setter{id, std::move(value)});
    }

    void style::add_dynamic_resource_setter(prop_id id, std::string resource_key)
    {
        for (auto& s : setters_)
        {
            if (s.id == id)
            {
                s.value = setter_dynamic_resource{std::move(resource_key)};
                return;
            }
        }
        setters_.push_back(style_setter{id, setter_dynamic_resource{std::move(resource_key)}});
    }

    void style::collect_chain(std::vector<const style*>& out, std::unordered_set<const style*>& visited, void* res_ctx,
                              resource_resolver resolver) const
    {
        if (!visited.insert(this).second)
        {
            return; // break any dynamic BaseResourceKey cycle
        }
        if (based_on_)
        {
            based_on_->collect_chain(out, visited, res_ctx, resolver);
        }
        else if (!base_resource_key_.empty() && resolver != nullptr)
        {
            prop_value resolved;
            if (resolver(res_ctx, base_resource_key_, resolved))
            {
                if (const auto* sh = std::get_if<style_handle>(&resolved); sh != nullptr && *sh)
                {
                    (*sh)->collect_chain(out, visited, res_ctx, resolver);
                }
            }
        }
        out.push_back(this);
    }

    void style::apply(sparse_property_store& store, setter_specificity base_spec, void* res_ctx,
                      resource_resolver resolver) const
    {
        std::vector<const style*> chain;
        std::unordered_set<const style*> visited;
        collect_chain(chain, visited, res_ctx, resolver);

        std::uint16_t depth = 0;
        for (const style* s : chain)
        {
            const setter_specificity spec{base_spec.raw + static_cast<std::uint64_t>(depth & 0xFFFU)};
            for (const auto& st : s->setters_)
            {
                if (const auto* lit = std::get_if<prop_value>(&st.value))
                {
                    store.set(st.id, *lit, spec);
                }
                else if (const auto* dyn = std::get_if<setter_dynamic_resource>(&st.value))
                {
                    prop_value resolved;
                    if (resolver != nullptr && resolver(res_ctx, dyn->key, resolved))
                    {
                        store.set(st.id, std::move(resolved), setter_specificity::dynamic_resource());
                    }
                }
            }
            ++depth;
        }
    }

    void style::unapply(sparse_property_store& store, setter_specificity base_spec, void* res_ctx,
                        resource_resolver resolver) const
    {
        std::vector<const style*> chain;
        std::unordered_set<const style*> visited;
        collect_chain(chain, visited, res_ctx, resolver);

        std::uint16_t depth = 0;
        for (const style* s : chain)
        {
            const setter_specificity spec{base_spec.raw + static_cast<std::uint64_t>(depth & 0xFFFU)};
            for (const auto& st : s->setters_)
            {
                if (std::holds_alternative<prop_value>(st.value))
                {
                    store.clear(st.id, spec);
                }
                else
                {
                    store.clear(st.id, setter_specificity::dynamic_resource());
                }
            }
            ++depth;
        }
    }
} // namespace natui::core
