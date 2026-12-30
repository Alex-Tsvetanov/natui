#pragma once

#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "natui/core/prop_value.hpp"
#include "natui/core/signal.hpp"

namespace natui::core
{
    class style;

    /// Cycle-safe, teardown-safe ResourceDictionary supporting explicit keys and keyless implicit styles.
    class resource_dictionary : public std::enable_shared_from_this<resource_dictionary>
    {
    public:
        resource_dictionary() = default;
        ~resource_dictionary();

        resource_dictionary(const resource_dictionary&) = delete;
        resource_dictionary& operator=(const resource_dictionary&) = delete;
        resource_dictionary(resource_dictionary&&) = delete;
        resource_dictionary& operator=(resource_dictionary&&) = delete;

        void set(std::string key, prop_value value);
        void add_style(std::shared_ptr<style> s);
        bool remove(std::string_view key);
        void clear();

        [[nodiscard]] bool try_get(std::string_view key, prop_value& out) const;
        [[nodiscard]] std::shared_ptr<style> find_implicit_style(std::string_view target_type) const;

        bool add_merged_dictionary(std::shared_ptr<resource_dictionary> dict);
        void remove_merged_dictionary(const resource_dictionary& dict);

        signal<> values_changed;

    private:
        bool try_get_impl(std::string_view key, prop_value& out,
                          std::unordered_set<const resource_dictionary*>& visited) const;
        std::shared_ptr<style> find_implicit_impl(std::string_view target_type,
                                                  std::unordered_set<const resource_dictionary*>& visited) const;
        void detach_merged(const resource_dictionary& child);

        std::unordered_map<std::string, prop_value> entries_;
        std::vector<std::shared_ptr<resource_dictionary>> merged_;
        std::vector<resource_dictionary*> merged_into_;
        std::vector<scoped_connection> merged_tokens_;
    };
} // namespace natui::core
