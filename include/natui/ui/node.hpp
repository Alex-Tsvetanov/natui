#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "natui/core/binding.hpp"
#include "natui/core/dispatcher.hpp"
#include "natui/core/format_string.hpp"
#include "natui/core/handle_table.hpp"
#include "natui/core/prop_value.hpp"
#include "natui/core/resource_dictionary.hpp"
#include "natui/core/schema.hpp"
#include "natui/core/signal.hpp"
#include "natui/core/sparse_property_store.hpp"
#include "natui/core/style.hpp"
#include "natui/gfx/geometry.hpp"
#include "natui/ui/native_peer.hpp"

namespace natui::ui
{
    class node;
    struct collection_state;

    /// Owns cross-tree generation handles, app-wide ResourceDictionary, and optional native peer factory.
    class ui_context
    {
    public:
        core::handle_table<node> handles;
        std::shared_ptr<core::resource_dictionary> app_resources = std::make_shared<core::resource_dictionary>();
        core::dispatcher* disp{nullptr};
        native_peer_factory* peer_factory{nullptr};
        std::string asset_root;
        bool dark_theme{false};
        bool grouped_grid_omits_text_header_footer{false};
        double default_collection_item_font_size{14.0};
        double default_collection_item_min_height{0.0};
        double default_collection_header_font_size{0.0};
        double default_empty_view_font_size{17.0};
        gfx::thickness title_bar_content_margin{0.0, 0.0, 0.0, 0.0};
        double collection_item_pixel_scale{0.0};
        double collection_grid_col_pixel_scale{0.0};
        double measure_pixel_scale{0.0};
        gfx::thickness collection_group_header_inset;
        double collection_group_header_min_height{0.0};
        double collection_empty_group_header_height{0.0};
        double collection_ungrouped_items_top_inset{0.0};
        double collection_default_header_min_height{0.0};
        bool collection_header_height_ceil{false};
        bool collection_pin_footer_to_bottom{false};
        bool collection_horizontal_grid_uniform_first_width{false};
        double collection_horizontal_grid_min_row_height{0.0};
        bool collection_grid_items_keep_desired_height{false};
        bool collection_grid_group_footer_as_item{false};
        bool collection_grid_untemplated_flexible_row_width{false};
        double named_font_large{22.0};
        double activity_indicator_min_size{0.0};
        double check_box_min_width{0.0};

        [[nodiscard]] node* resolve(core::node_handle h) const
        {
            return handles.resolve(h);
        }
    };

    /// Lazily allocated sidecar for optional node state (x:Name, resources, bindings, events, native peer).
    /// Keeps an unstyled `node` at <= 1 heap allocation total!
    struct node_extras
    {
        std::string key; // reconciler key
        std::string name; // x:Name
        std::shared_ptr<core::resource_dictionary> resources;
        core::scoped_connection app_res_conn;
        core::scoped_connection self_res_conn;
        std::vector<std::shared_ptr<core::binding_entry>> bindings;
        core::signal<> clicked;
        core::signal<std::string_view, std::string_view> text_changed;
        core::signal<> completed;
        core::signal<> loaded;
        core::signal<> unloaded;
        core::signal<gfx::size> size_changed;
        std::unique_ptr<native_peer> peer;
        std::shared_ptr<core::style> applied_implicit_style;
        std::shared_ptr<core::style> applied_explicit_style;
        std::vector<std::pair<core::prop_id, core::setter_specificity>> applied_style_slots;
        std::vector<std::pair<core::prop_id, std::string>> dynamic_resources;
        core::command_ptr wired_command;
        core::scoped_connection command_can_exec_conn;
        std::unique_ptr<collection_state> collection;
    };

    /// Single-owner visual tree node (`std::unique_ptr<node>`).
    /// Guarantees <= 1 heap allocation on construction and deterministic two-phase native teardown.
    class node
    {
    public:
        explicit node(core::control_kind kind, ui_context* ctx = nullptr);
        ~node();

        node(const node&) = delete;
        node& operator=(const node&) = delete;
        node(node&&) = delete;
        node& operator=(node&&) = delete;

        [[nodiscard]] static std::unique_ptr<node> create(core::control_kind kind, ui_context* ctx = nullptr)
        {
            return std::make_unique<node>(kind, ctx);
        }

        [[nodiscard]] core::control_kind kind() const noexcept
        {
            return kind_;
        }
        [[nodiscard]] core::node_handle handle() const noexcept
        {
            return handle_;
        }
        [[nodiscard]] core::node_handle parent_handle() const noexcept
        {
            return parent_;
        }
        [[nodiscard]] node* parent() const noexcept;
        [[nodiscard]] ui_context* context() const noexcept
        {
            return context_;
        }

        // Context & mounting lifecycle
        void attach_context(ui_context& ctx);
        void mount_native(native_peer_factory& factory);
        void unmount_native();
        void flush_native();

        [[nodiscard]] native_peer* peer() const noexcept
        {
            return extras_ ? extras_->peer.get() : nullptr;
        }

        // Visual children (strict single ownership)
        node& add_child(std::unique_ptr<node> child);
        node& insert_child(std::size_t index, std::unique_ptr<node> child);
        std::unique_ptr<node> remove_child_at(std::size_t index);
        void clear_children();

        [[nodiscard]] const std::vector<std::unique_ptr<node>>& children() const noexcept
        {
            return children_;
        }
        [[nodiscard]] std::size_t child_count() const noexcept
        {
            return children_.size();
        }
        [[nodiscard]] node* child_at(std::size_t idx) const noexcept
        {
            return idx < children_.size() ? children_[idx].get() : nullptr;
        }
        [[nodiscard]] std::unique_ptr<node>& child_slot(std::size_t idx)
        {
            return children_.at(idx);
        }

        // Properties (zero-copy default fallback, bitmask dirty tracking)
        [[nodiscard]] const core::prop_value& get_prop(core::prop_id id) const noexcept
        {
            return props_.get(id);
        }
        template <class T>
        [[nodiscard]] const T& get(core::prop_id id) const
        {
            return props_.get_as<T>(id);
        }
        [[nodiscard]] bool is_prop_set(core::prop_id id) const noexcept
        {
            return props_.is_set(id);
        }
        [[nodiscard]] const core::prop_dirty_mask& dirty_mask() const noexcept
        {
            return props_.dirty_mask();
        }
        void clear_dirty_mask() noexcept
        {
            props_.clear_dirty_mask();
        }
        void clear_dirty_mask(const core::prop_dirty_mask& bits) noexcept
        {
            props_.clear_dirty_mask(bits);
        }

        bool set_prop(core::prop_id id, core::prop_value value,
                      core::setter_specificity spec = core::setter_specificity::manual());
        bool set_prop_readonly(core::prop_id id, core::prop_value value,
                               core::setter_specificity spec = core::setter_specificity::manual());
        bool set_prop_from_handler(core::prop_id id, core::prop_value value);
        bool clear_prop(core::prop_id id, core::setter_specificity spec = core::setter_specificity::manual());

        // Typed fluent helpers matching MAUI properties
        [[nodiscard]] bool is_visible() const
        {
            return get<bool>(core::prop_id::is_visible);
        }
        [[nodiscard]] bool is_enabled() const
        {
            return get<bool>(core::prop_id::is_enabled);
        }
        [[nodiscard]] bool is_effectively_enabled() const;
        [[nodiscard]] double opacity() const
        {
            return get<double>(core::prop_id::opacity);
        }
        [[nodiscard]] const std::string& text() const
        {
            return get<std::string>(core::prop_id::text);
        }
        [[nodiscard]] std::string_view automation_id() const noexcept
        {
            const auto* s = std::get_if<std::string>(&get_prop(core::prop_id::automation_id));
            return s != nullptr ? std::string_view{*s} : std::string_view{};
        }
        [[nodiscard]] const gfx::thickness& margin() const
        {
            return get<gfx::thickness>(core::prop_id::margin);
        }
        [[nodiscard]] const gfx::thickness& padding() const
        {
            return get<gfx::thickness>(core::prop_id::padding);
        }
        [[nodiscard]] core::layout_options horizontal_options() const
        {
            return get<core::layout_options>(core::prop_id::horizontal_options);
        }
        [[nodiscard]] core::layout_options vertical_options() const
        {
            return get<core::layout_options>(core::prop_id::vertical_options);
        }

        // Identity / scoping
        void set_key(std::string key);
        [[nodiscard]] std::string_view key() const noexcept
        {
            return extras_ ? std::string_view{extras_->key} : std::string_view{};
        }

        void set_name(std::string name);
        [[nodiscard]] std::string_view name() const noexcept
        {
            return extras_ ? std::string_view{extras_->name} : std::string_view{};
        }
        [[nodiscard]] node* find_by_name(std::string_view target_name) noexcept;
        [[nodiscard]] node* find_by_automation_id(std::string_view target_id) noexcept;

        // Resources & Styles (walks parent -> app_resources!)
        core::resource_dictionary& resources();
        [[nodiscard]] bool try_get_resource(std::string_view key, core::prop_value& out) const;
        void set_dynamic_resource(core::prop_id id, std::string resource_key);
        void refresh_resources_and_styles();

        // Bindings & TemplatedParent
        void add_binding(std::shared_ptr<core::binding_entry> b);
        void set_templated_parent(core::node_handle tp) noexcept
        {
            templated_parent_ = tp;
        }
        [[nodiscard]] node* find_templated_parent() const noexcept;

        // Events (lazy in extras_; zero alloc unless connected)
        core::signal<>& on_clicked();
        core::signal<std::string_view, std::string_view>& on_text_changed();
        core::signal<>& on_completed();
        core::signal<>& on_loaded();
        core::signal<>& on_unloaded();
        core::signal<gfx::size>& on_size_changed();

        /// Invoked by native controls or DevFlow to trigger a button click + Command execution.
        void send_clicked();
        /// Invoked by native Entry/TextField controls when user edits text.
        void send_text_changed_from_native(std::string new_text);
        void send_completed();

        // Layout geometry (managed by natui_layout)
        [[nodiscard]] gfx::size desired_size() const noexcept
        {
            return desired_size_;
        }
        void set_desired_size(gfx::size s) noexcept
        {
            desired_size_ = s;
        }
        [[nodiscard]] gfx::rect frame() const noexcept
        {
            return frame_;
        }
        void set_frame(gfx::rect r);

        void invalidate_measure() noexcept
        {
            measure_valid_ = false;
        }
        [[nodiscard]] bool is_measure_valid() const noexcept
        {
            return measure_valid_;
        }
        void mark_measure_valid() noexcept
        {
            measure_valid_ = true;
        }
        void set_last_measure_constrained(bool w, bool h) noexcept
        {
            last_measure_constrained_w_ = w;
            last_measure_constrained_h_ = h;
        }
        [[nodiscard]] bool last_measure_constrained_w() const noexcept
        {
            return last_measure_constrained_w_;
        }
        [[nodiscard]] bool last_measure_constrained_h() const noexcept
        {
            return last_measure_constrained_h_;
        }

        [[nodiscard]] std::size_t allocated_property_slots() const noexcept
        {
            return props_.allocated_slots();
        }
        [[nodiscard]] bool has_extras() const noexcept
        {
            return static_cast<bool>(extras_);
        }

        collection_state& ensure_collection();
        [[nodiscard]] const collection_state* collection() const noexcept;
        void rebuild_collection_items();

    private:
        node_extras& ensure_extras();
        void on_property_changed_internal(core::prop_id id, const core::prop_value& old_val,
                                          const core::prop_value& new_val);
        void apply_styles_internal();
        void wire_command_internal(const core::command_ptr& cmd);
        void propagate_context_and_mount(ui_context& ctx);
        void mark_subtree_prop_dirty(core::prop_id id);

        core::control_kind kind_;
        bool measure_valid_{false};
        bool last_measure_constrained_w_{false};
        bool last_measure_constrained_h_{false};
        core::node_handle handle_{};
        core::node_handle parent_{};
        core::node_handle templated_parent_{};
        ui_context* context_{nullptr};
        core::sparse_property_store props_;
        std::vector<std::unique_ptr<node>> children_;
        gfx::size desired_size_{};
        gfx::rect frame_{};
        std::unique_ptr<node_extras> extras_;
    };
} // namespace natui::ui

#include "natui/ui/collection_view.hpp"
