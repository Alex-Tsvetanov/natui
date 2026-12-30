#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "natui/core/move_only_function.hpp"
#include "natui/core/prop_value.hpp"
#include "natui/core/schema.hpp"
#include "natui/core/signal.hpp"

namespace natui::core
{
    enum class binding_mode : std::uint8_t
    {
        default_mode,
        one_way,
        two_way,
        one_time,
        one_way_to_source
    };

    /// Base class for bindable ViewModels (uses weak_ptr subscriptions, zero strong reference cycles).
    class observable_object : public std::enable_shared_from_this<observable_object>
    {
    public:
        observable_object() = default;
        virtual ~observable_object() = default;
        observable_object(const observable_object&) = delete;
        observable_object& operator=(const observable_object&) = delete;
        observable_object(observable_object&&) = delete;
        observable_object& operator=(observable_object&&) = delete;

        signal<std::string_view> property_changed;

    protected:
        void notify_property_changed(std::string_view prop_name) const
        {
            property_changed.emit(prop_name);
        }
    };

    /// Compiled / type-safe binding contract applied to a node's property store.
    struct binding_entry
    {
        prop_id target_prop{};
        binding_mode mode{binding_mode::one_way};
        std::string source_property_name;
        std::string string_format;
        prop_value fallback_value;
        prop_value target_null_value;
        std::weak_ptr<observable_object> source_vm;
        move_only_function<prop_value()> read_from_source;
        move_only_function<void(const prop_value&)> write_to_source;
        scoped_connection vm_conn;
        scoped_connection target_conn;
        bool updating{false};
    };
} // namespace natui::core
