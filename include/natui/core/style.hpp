#pragma once

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <variant>
#include <vector>

#include "natui/core/prop_value.hpp"
#include "natui/core/schema.hpp"
#include "natui/core/specificity.hpp"

namespace natui::core
{
    class resource_dictionary;
    class sparse_property_store;

    struct setter_dynamic_resource
    {
        std::string key;
    };

    struct style_setter
    {
        prop_id id;
        std::variant<prop_value, setter_dynamic_resource> value;
    };

    /// Cycle-safe MAUI-compatible Style supporting BasedOn, BaseResourceKey, and literal/DynamicResource setters.
    class style : public std::enable_shared_from_this<style>
    {
    public:
        explicit style(std::string target_type) : target_type_(std::move(target_type)) {}

        [[nodiscard]] const std::string& target_type() const noexcept
        {
            return target_type_;
        }

        void set_based_on(std::shared_ptr<style> base);
        [[nodiscard]] const std::shared_ptr<style>& based_on() const noexcept
        {
            return based_on_;
        }

        void set_base_resource_key(std::string key)
        {
            base_resource_key_ = std::move(key);
        }
        [[nodiscard]] const std::string& base_resource_key() const noexcept
        {
            return base_resource_key_;
        }

        void set_apply_to_derived_types(bool apply) noexcept
        {
            apply_to_derived_types_ = apply;
        }
        [[nodiscard]] bool apply_to_derived_types() const noexcept
        {
            return apply_to_derived_types_;
        }

        void add_setter(prop_id id, prop_value value);
        void add_dynamic_resource_setter(prop_id id, std::string resource_key);

        [[nodiscard]] const std::vector<style_setter>& setters() const noexcept
        {
            return setters_;
        }

        using resource_resolver = bool (*)(void* ctx, std::string_view key, prop_value& out);

        /// Applies style chain (oldest base first) into store at base specificity + depth.
        void apply(sparse_property_store& store, setter_specificity base_spec, void* res_ctx = nullptr,
                   resource_resolver resolver = nullptr) const;

        /// Unapplies style chain safely using the exact keys/props from the style.
        void unapply(sparse_property_store& store, setter_specificity base_spec, void* res_ctx = nullptr,
                     resource_resolver resolver = nullptr) const;

    private:
        void collect_chain(std::vector<const style*>& out, std::unordered_set<const style*>& visited, void* res_ctx,
                           resource_resolver resolver) const;

        std::string target_type_;
        std::shared_ptr<style> based_on_;
        std::string base_resource_key_;
        bool apply_to_derived_types_{false};
        std::vector<style_setter> setters_;
    };
} // namespace natui::core
