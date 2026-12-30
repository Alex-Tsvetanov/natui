#include "natui/core/resource_dictionary.hpp"

#include <algorithm>
#include <ranges>
#include <stdexcept>

#include "natui/core/style.hpp"

namespace natui::core
{
    namespace
    {
        std::string implicit_style_key(std::string_view target_type)
        {
            std::string k = "__implicit_style__:";
            k.append(target_type);
            return k;
        }
    } // namespace

    resource_dictionary::~resource_dictionary()
    {
        try
        {
            std::vector<resource_dictionary*> outers;
            outers.swap(merged_into_);
            for (resource_dictionary* outer : outers)
            {
                if (outer != nullptr)
                {
                    outer->detach_merged(*this);
                }
            }
            merged_tokens_.clear();
            for (const auto& m : merged_)
            {
                if (m)
                {
                    std::erase(m->merged_into_, this);
                }
            }
        }
        catch (...) // NOLINT(bugprone-empty-catch)
        {
        }
    }

    void resource_dictionary::set(std::string key, prop_value value)
    {
        entries_.insert_or_assign(std::move(key), std::move(value));
        values_changed.emit();
    }

    void resource_dictionary::add_style(std::shared_ptr<style> s)
    {
        if (!s)
        {
            throw std::invalid_argument("resource_dictionary::add_style requires non-null style");
        }
        const std::string key = implicit_style_key(s->target_type());
        entries_.insert_or_assign(key, prop_value{std::move(s)});
        values_changed.emit();
    }

    bool resource_dictionary::remove(std::string_view key)
    {
        const auto it = entries_.find(std::string(key));
        if (it == entries_.end())
        {
            return false;
        }
        entries_.erase(it);
        values_changed.emit();
        return true;
    }

    void resource_dictionary::clear()
    {
        if (entries_.empty())
        {
            return;
        }
        entries_.clear();
        values_changed.emit();
    }

    bool resource_dictionary::try_get(std::string_view key, prop_value& out) const
    {
        std::unordered_set<const resource_dictionary*> visited;
        return try_get_impl(key, out, visited);
    }

    bool resource_dictionary::try_get_impl(std::string_view key, prop_value& out,
                                           std::unordered_set<const resource_dictionary*>& visited) const
    {
        if (!visited.insert(this).second)
        {
            return false; // cycle broken safely
        }
        if (const auto it = entries_.find(std::string(key)); it != entries_.end())
        {
            out = it->second;
            return true;
        }
        for (const auto& dict : std::ranges::reverse_view(merged_))
        {
            if (dict && dict->try_get_impl(key, out, visited))
            {
                return true;
            }
        }
        return false;
    }

    std::shared_ptr<style> resource_dictionary::find_implicit_style(std::string_view target_type) const
    {
        std::unordered_set<const resource_dictionary*> visited;
        return find_implicit_impl(target_type, visited);
    }

    std::shared_ptr<style> resource_dictionary::find_implicit_impl(
        std::string_view target_type, std::unordered_set<const resource_dictionary*>& visited) const
    {
        prop_value val;
        if (try_get_impl(implicit_style_key(target_type), val, visited))
        {
            if (const auto* sh = std::get_if<style_handle>(&val))
            {
                return *sh;
            }
        }
        return nullptr;
    }

    bool resource_dictionary::add_merged_dictionary(std::shared_ptr<resource_dictionary> dict)
    {
        if (!dict || dict.get() == this)
        {
            return false;
        }
        for (const auto& existing : merged_)
        {
            if (existing.get() == dict.get())
            {
                return false; // prevent duplicate merge UAF
            }
        }
        // Reject cycles: ensure `this` isn't already reachable from `dict`.
        std::unordered_set<const resource_dictionary*> visited;
        prop_value dummy;
        dict->try_get_impl("__cycle_probe__", dummy, visited);
        if (visited.contains(this))
        {
            return false;
        }

        dict->merged_into_.push_back(this);
        merged_tokens_.push_back(dict->values_changed.connect_scoped([this] { values_changed.emit(); }));
        merged_.push_back(std::move(dict));
        values_changed.emit();
        return true;
    }

    void resource_dictionary::remove_merged_dictionary(const resource_dictionary& dict)
    {
        detach_merged(dict);
        values_changed.emit();
    }

    void resource_dictionary::detach_merged(const resource_dictionary& child)
    {
        for (std::size_t i = 0; i < merged_.size(); ++i)
        {
            if (merged_[i].get() == &child)
            {
                std::erase(merged_[i]->merged_into_, this);
                merged_.erase(merged_.begin() + static_cast<std::ptrdiff_t>(i));
                if (i < merged_tokens_.size())
                {
                    merged_tokens_.erase(merged_tokens_.begin() + static_cast<std::ptrdiff_t>(i));
                }
                return;
            }
        }
    }
} // namespace natui::core
