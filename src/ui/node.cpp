#include "natui/ui/node.hpp"

#include <array>
#include <utility>

namespace natui::ui
{
    namespace
    {
        bool resolve_node_resource_cb(void* ctx, std::string_view key, core::prop_value& out)
        {
            const auto* n = static_cast<const node*>(ctx);
            return n != nullptr && n->try_get_resource(key, out);
        }
    } // namespace

    node::node(core::control_kind kind, ui_context* ctx) : kind_(kind), context_(ctx)
    {
        if (context_ != nullptr)
        {
            handle_ = context_->handles.insert(this);
        }
    }

    node::~node()
    {
        // Phase 1: Detach native OS peer & invalidate generation handle BEFORE destroying children/extras!
        try
        {
            unmount_native();
            if (context_ != nullptr && !handle_.is_null())
            {
                context_->handles.remove(handle_);
                handle_ = {};
            }
            if (extras_)
            {
                extras_->app_res_conn.reset();
                extras_->self_res_conn.reset();
                extras_->command_can_exec_conn.reset();
                extras_->bindings.clear();
            }
            // Phase 2: Destroy children in deterministic order.
            children_.clear();
        }
        catch (...) // NOLINT(bugprone-empty-catch)
        {
        }
    }

    node* node::parent() const noexcept
    {
        if (context_ == nullptr || parent_.is_null())
        {
            return nullptr;
        }
        return context_->resolve(parent_);
    }

    node_extras& node::ensure_extras()
    {
        if (!extras_)
        {
            extras_ = std::make_unique<node_extras>();
        }
        return *extras_;
    }

    void node::attach_context(ui_context& ctx)
    {
        if (context_ == &ctx && !handle_.is_null())
        {
            return;
        }
        if (context_ != nullptr && !handle_.is_null())
        {
            context_->handles.remove(handle_);
            handle_ = {};
        }
        context_ = &ctx;
        handle_ = ctx.handles.insert(this);

        if (extras_)
        {
            if (ctx.app_resources)
            {
                extras_->app_res_conn = ctx.app_resources->values_changed.connect_scoped(
                    [this] { refresh_resources_and_styles(); });
            }
        }
        for (auto& c : children_)
        {
            if (c)
            {
                c->parent_ = handle_;
                c->attach_context(ctx);
            }
        }
    }

    void node::mount_native(native_peer_factory& factory)
    {
        if (extras_ && extras_->peer)
        {
            return;
        }
        if (context_ == nullptr || handle_.is_null())
        {
            return;
        }
        auto peer_obj = factory.create_peer(kind_);
        if (peer_obj)
        {
            auto& ex = ensure_extras();
            ex.peer = std::move(peer_obj);
            ex.peer->mount(*this, handle_);
            props_.mark_all_set_dirty();
            if (!is_effectively_enabled())
            {
                props_.mark_dirty(core::prop_id::is_enabled);
            }
            ex.peer->flush_properties(*this, props_.dirty_mask());
            props_.clear_dirty_mask();
        }

        for (std::size_t i = 0; i < children_.size(); ++i)
        {
            auto& c = children_[i];
            if (!c)
            {
                continue;
            }
            c->mount_native(factory);
            if (extras_ && extras_->peer && c->peer() != nullptr)
            {
                if (kind_ == core::control_kind::window)
                {
                    extras_->peer->set_window_content_peer(c->peer());
                }
                else
                {
                    extras_->peer->insert_child_peer(i, *c->peer());
                }
            }
        }

        if (extras_)
        {
            extras_->loaded.emit();
        }
    }

    void node::unmount_native()
    {
        for (auto& c : children_)
        {
            if (c)
            {
                c->unmount_native();
            }
        }
        if (extras_ && extras_->peer)
        {
            extras_->unloaded.emit();
            extras_->peer->unmount();
            extras_->peer.reset();
        }
    }

    void node::flush_native()
    {
        if (extras_ && extras_->peer && props_.dirty_mask().any())
        {
            extras_->peer->flush_properties(*this, props_.dirty_mask());
            props_.clear_dirty_mask();
        }
        for (auto& c : children_)
        {
            if (c)
            {
                c->flush_native();
            }
        }
    }

    node& node::add_child(std::unique_ptr<node> child)
    {
        return insert_child(children_.size(), std::move(child));
    }

    node& node::insert_child(std::size_t index, std::unique_ptr<node> child)
    {
        index = std::min(index, children_.size());
        node* raw = child.get();
        raw->parent_ = handle_;
        if (context_ != nullptr)
        {
            raw->attach_context(*context_);
            raw->parent_ = handle_; // attach_context sets handle_, preserve parent_
            if (context_->peer_factory != nullptr && extras_ && extras_->peer)
            {
                raw->mount_native(*context_->peer_factory);
                if (raw->peer() != nullptr)
                {
                    if (kind_ == core::control_kind::window)
                    {
                        extras_->peer->set_window_content_peer(raw->peer());
                    }
                    else
                    {
                        extras_->peer->insert_child_peer(index, *raw->peer());
                    }
                }
            }
        }
        children_.insert(children_.begin() + static_cast<std::ptrdiff_t>(index), std::move(child));
        raw->refresh_resources_and_styles();
        invalidate_measure();
        return *raw;
    }

    std::unique_ptr<node> node::remove_child_at(std::size_t index)
    {
        if (index >= children_.size())
        {
            return nullptr;
        }
        auto child = std::move(children_[index]);
        children_.erase(children_.begin() + static_cast<std::ptrdiff_t>(index));
        if (child)
        {
            if (extras_ && extras_->peer && child->peer() != nullptr)
            {
                if (kind_ == core::control_kind::window)
                {
                    extras_->peer->set_window_content_peer(nullptr);
                }
                else
                {
                    extras_->peer->remove_child_peer(*child->peer());
                }
            }
            child->unmount_native();
            child->parent_ = {};
        }
        invalidate_measure();
        return child;
    }

    void node::clear_children()
    {
        while (!children_.empty())
        {
            (void)remove_child_at(children_.size() - 1);
        }
    }

    bool node::is_effectively_enabled() const
    {
        for (const node* cur = this; cur != nullptr; cur = cur->parent())
        {
            if (!cur->is_enabled())
            {
                return false;
            }
        }
        return true;
    }

    void node::mark_subtree_prop_dirty(core::prop_id id)
    {
        for (auto& c : children_)
        {
            if (c)
            {
                c->props_.mark_dirty(id);
                c->mark_subtree_prop_dirty(id);
            }
        }
    }

    bool node::set_prop(core::prop_id id, core::prop_value value, core::setter_specificity spec)
    {
        auto cb = [](void* ctx, core::prop_id pid, const core::prop_value& old_v, const core::prop_value& new_v) {
            static_cast<node*>(ctx)->on_property_changed_internal(pid, old_v, new_v);
        };
        const bool changed = props_.set(id, std::move(value), spec, this, cb);
        if (changed && id == core::prop_id::is_enabled)
        {
            mark_subtree_prop_dirty(core::prop_id::is_enabled);
        }
        return changed;
    }

    bool node::set_prop_readonly(core::prop_id id, core::prop_value value, core::setter_specificity spec)
    {
        auto cb = [](void* ctx, core::prop_id pid, const core::prop_value& old_v, const core::prop_value& new_v) {
            static_cast<node*>(ctx)->on_property_changed_internal(pid, old_v, new_v);
        };
        return props_.set_readonly(id, std::move(value), spec, this, cb);
    }

    bool node::set_prop_from_handler(core::prop_id id, core::prop_value value)
    {
        auto cb = [](void* ctx, core::prop_id pid, const core::prop_value& old_v, const core::prop_value& new_v) {
            static_cast<node*>(ctx)->on_property_changed_internal(pid, old_v, new_v);
        };
        return props_.set(id, std::move(value), core::setter_specificity::from_handler(), this, cb);
    }

    bool node::clear_prop(core::prop_id id, core::setter_specificity spec)
    {
        auto cb = [](void* ctx, core::prop_id pid, const core::prop_value& old_v, const core::prop_value& new_v) {
            static_cast<node*>(ctx)->on_property_changed_internal(pid, old_v, new_v);
        };
        const bool changed = props_.clear(id, spec, this, cb);
        if (changed && id == core::prop_id::is_enabled)
        {
            mark_subtree_prop_dirty(core::prop_id::is_enabled);
        }
        return changed;
    }

    void node::on_property_changed_internal(core::prop_id id, const core::prop_value& old_val,
                                            const core::prop_value& new_val)
    {
        if ((core::describe(id).flags & core::k_flag_affects_measure) != 0U)
        {
            invalidate_measure();
        }
        if (id == core::prop_id::text && extras_)
        {
            const auto* o = std::get_if<std::string>(&old_val);
            const auto* n = std::get_if<std::string>(&new_val);
            extras_->text_changed.emit(o != nullptr ? std::string_view{*o} : std::string_view{},
                                       n != nullptr ? std::string_view{*n} : std::string_view{});
        }
        if (id == core::prop_id::style)
        {
            apply_styles_internal();
        }
        if (id == core::prop_id::command)
        {
            const auto* cmd = std::get_if<core::command_ptr>(&new_val);
            wire_command_internal(cmd != nullptr ? *cmd : core::command_ptr{});
        }
        // Forward TwoWay/OneWayToSource bindings attached to this property
        if (extras_)
        {
            for (const auto& b : extras_->bindings)
            {
                if (!b || b->target_prop != id || b->updating)
                {
                    continue;
                }
                if ((b->mode == core::binding_mode::two_way || b->mode == core::binding_mode::one_way_to_source) &&
                    b->write_to_source)
                {
                    b->updating = true;
                    b->write_to_source(new_val);
                    b->updating = false;
                }
            }
        }
    }

    void node::wire_command_internal(const core::command_ptr& cmd)
    {
        auto& ex = ensure_extras();
        ex.command_can_exec_conn.reset();
        ex.wired_command = cmd;
        if (cmd)
        {
            set_prop(core::prop_id::is_enabled, cmd->can_execute(), core::setter_specificity::manual());
            ex.command_can_exec_conn = cmd->can_execute_changed.connect_scoped([this] {
                if (extras_ && extras_->wired_command)
                {
                    set_prop(core::prop_id::is_enabled, extras_->wired_command->can_execute(),
                             core::setter_specificity::manual());
                }
            });
        }
    }

    void node::set_key(std::string key)
    {
        ensure_extras().key = std::move(key);
    }

    void node::set_name(std::string name)
    {
        ensure_extras().name = std::move(name);
    }

    node* node::find_by_name(std::string_view target_name) noexcept
    {
        if (target_name.empty())
        {
            return nullptr;
        }
        if (name() == target_name)
        {
            return this;
        }
        for (const auto& c : children_)
        {
            if (c)
            {
                if (auto* found = c->find_by_name(target_name))
                {
                    return found;
                }
            }
        }
        return nullptr;
    }

    node* node::find_by_automation_id(std::string_view target_id) noexcept
    {
        if (target_id.empty())
        {
            return nullptr;
        }
        if (automation_id() == target_id)
        {
            return this;
        }
        for (const auto& c : children_)
        {
            if (c)
            {
                if (auto* found = c->find_by_automation_id(target_id))
                {
                    return found;
                }
            }
        }
        return nullptr;
    }

    core::resource_dictionary& node::resources()
    {
        auto& ex = ensure_extras();
        if (!ex.resources)
        {
            ex.resources = std::make_shared<core::resource_dictionary>();
            ex.self_res_conn =
                ex.resources->values_changed.connect_scoped([this] { refresh_resources_and_styles(); });
        }
        return *ex.resources;
    }

    bool node::try_get_resource(std::string_view key, core::prop_value& out) const
    {
        if (extras_ && extras_->resources && extras_->resources->try_get(key, out))
        {
            return true;
        }
        if (const node* p = parent())
        {
            return p->try_get_resource(key, out);
        }
        if (context_ != nullptr && context_->app_resources)
        {
            return context_->app_resources->try_get(key, out);
        }
        return false;
    }

    void node::set_dynamic_resource(core::prop_id id, std::string resource_key)
    {
        auto& ex = ensure_extras();
        for (auto& [pid, k] : ex.dynamic_resources)
        {
            if (pid == id)
            {
                k = std::move(resource_key);
                refresh_resources_and_styles();
                return;
            }
        }
        ex.dynamic_resources.emplace_back(id, std::move(resource_key));
        if (context_ != nullptr && context_->app_resources && !ex.app_res_conn)
        {
            ex.app_res_conn =
                context_->app_resources->values_changed.connect_scoped([this] { refresh_resources_and_styles(); });
        }
        refresh_resources_and_styles();
    }

    void node::apply_styles_internal()
    {
        std::shared_ptr<core::style> implicit;
        const std::string_view type_name = core::describe(kind_).xaml_name;
        for (const node* cur = this; cur != nullptr; cur = cur->parent())
        {
            if (cur->extras_ && cur->extras_->resources)
            {
                implicit = cur->extras_->resources->find_implicit_style(type_name);
                if (implicit)
                {
                    break;
                }
            }
        }
        if (!implicit && context_ != nullptr && context_->app_resources)
        {
            implicit = context_->app_resources->find_implicit_style(type_name);
        }

        const core::style_handle explicit_style = get<core::style_handle>(core::prop_id::style);

        if (extras_ && !extras_->applied_style_slots.empty())
        {
            for (const auto& [pid, pspec] : extras_->applied_style_slots)
            {
                clear_prop(pid, pspec);
            }
            extras_->applied_style_slots.clear();
            extras_->applied_explicit_style.reset();
            extras_->applied_implicit_style.reset();
        }

        auto record_and_apply = [this](const std::shared_ptr<core::style>& st, core::setter_specificity base_spec) {
            auto& ex = ensure_extras();
            // Apply via style and also record the effective setter slots so dynamic BaseResourceKey swaps unapply cleanly.
            st->apply(props_, base_spec, this, &resolve_node_resource_cb);
            std::vector<const core::style*> stack;
            if (const auto& b = st->based_on())
            {
                stack.push_back(b.get());
            }
            else if (!st->base_resource_key().empty())
            {
                core::prop_value resolved;
                if (try_get_resource(st->base_resource_key(), resolved))
                {
                    if (const auto* sh = std::get_if<core::style_handle>(&resolved); sh != nullptr && *sh)
                    {
                        stack.push_back(sh->get());
                    }
                }
            }
            stack.push_back(st.get());
            std::uint16_t depth = 0;
            for (const auto* s : stack)
            {
                const core::setter_specificity spec{base_spec.raw + static_cast<std::uint64_t>(depth & 0xFFFU)};
                for (const auto& setter : s->setters())
                {
                    if (std::holds_alternative<core::prop_value>(setter.value))
                    {
                        ex.applied_style_slots.emplace_back(setter.id, spec);
                    }
                    else
                    {
                        ex.applied_style_slots.emplace_back(setter.id, core::setter_specificity::dynamic_resource());
                    }
                }
                ++depth;
            }
        };

        if (implicit)
        {
            ensure_extras().applied_implicit_style = implicit;
            record_and_apply(implicit, core::setter_specificity::style(1));
        }
        if (explicit_style)
        {
            ensure_extras().applied_explicit_style = explicit_style;
            record_and_apply(explicit_style, core::setter_specificity::style(100));
        }
    }

    void node::refresh_resources_and_styles()
    {
        if (extras_)
        {
            for (const auto& [pid, key] : extras_->dynamic_resources)
            {
                core::prop_value val;
                if (try_get_resource(key, val))
                {
                    set_prop(pid, std::move(val), core::setter_specificity::dynamic_resource());
                }
                else
                {
                    clear_prop(pid, core::setter_specificity::dynamic_resource());
                }
            }
        }
        apply_styles_internal();
        for (auto& c : children_)
        {
            if (c)
            {
                c->refresh_resources_and_styles();
            }
        }
    }

    void node::add_binding(std::shared_ptr<core::binding_entry> b)
    {
        if (!b)
        {
            return;
        }
        auto apply_from_source = [this, raw_b = b.get()] {
            if (!raw_b->read_from_source || raw_b->updating)
            {
                return;
            }
            raw_b->updating = true;
            core::prop_value val = raw_b->read_from_source();
            if (!raw_b->string_format.empty())
            {
                core::format_arg arg;
                if (const auto* s = std::get_if<std::string>(&val))
                {
                    arg = *s;
                }
                else if (const auto* d = std::get_if<double>(&val))
                {
                    arg = *d;
                }
                else if (const auto* iv = std::get_if<std::int32_t>(&val))
                {
                    arg = static_cast<std::int64_t>(*iv);
                }
                else if (const auto* bv = std::get_if<bool>(&val))
                {
                    arg = *bv;
                }
                const std::array<core::format_arg, 1> args{arg};
                if (auto formatted = core::try_format_dotnet(raw_b->string_format, args))
                {
                    val = std::move(*formatted);
                }
            }
            if (std::holds_alternative<std::monostate>(val) &&
                !std::holds_alternative<std::monostate>(raw_b->target_null_value))
            {
                val = raw_b->target_null_value;
            }
            if (!std::holds_alternative<std::monostate>(val))
            {
                set_prop(raw_b->target_prop, std::move(val), core::setter_specificity::binding());
            }
            raw_b->updating = false;
        };

        if (b->mode != core::binding_mode::one_way_to_source)
        {
            apply_from_source();
        }
        if (b->mode == core::binding_mode::one_way || b->mode == core::binding_mode::two_way)
        {
            if (auto vm = b->source_vm.lock())
            {
                const std::weak_ptr<core::binding_entry> wb = b;
                b->vm_conn = vm->property_changed.connect_scoped(
                    [wb, apply_from_source](std::string_view prop_name) {
                        if (auto locked = wb.lock())
                        {
                            if (locked->source_property_name.empty() || locked->source_property_name == prop_name)
                            {
                                apply_from_source();
                            }
                        }
                    });
            }
        }
        ensure_extras().bindings.push_back(std::move(b));
    }

    node* node::find_templated_parent() const noexcept
    {
        if (context_ == nullptr || templated_parent_.is_null())
        {
            return nullptr;
        }
        return context_->resolve(templated_parent_);
    }

    core::signal<>& node::on_clicked()
    {
        return ensure_extras().clicked;
    }
    core::signal<std::string_view, std::string_view>& node::on_text_changed()
    {
        return ensure_extras().text_changed;
    }
    core::signal<>& node::on_completed()
    {
        return ensure_extras().completed;
    }
    core::signal<>& node::on_loaded()
    {
        return ensure_extras().loaded;
    }
    core::signal<>& node::on_unloaded()
    {
        return ensure_extras().unloaded;
    }
    core::signal<gfx::size>& node::on_size_changed()
    {
        return ensure_extras().size_changed;
    }

    void node::send_clicked()
    {
        if (!is_effectively_enabled())
        {
            return;
        }
        if (extras_)
        {
            // Pin handle across callbacks so self-destructing handlers never UAF!
            const core::node_handle h = handle_;
            const ui_context* ctx = context_;
            extras_->clicked.emit();
            if (ctx != nullptr && !h.is_null() && ctx->resolve(h) != this)
            {
                return;
            }
            if (extras_ && extras_->wired_command)
            {
                extras_->wired_command->execute();
            }
        }
    }

    void node::send_text_changed_from_native(std::string new_text)
    {
        if (props_.active_specificity(core::prop_id::text) == core::setter_specificity::binding())
        {
            // Keep specificity at binding() so TwoWay write-back triggers without locking out future VM updates.
            set_prop(core::prop_id::text, std::move(new_text), core::setter_specificity::binding());
            return;
        }
        set_prop_from_handler(core::prop_id::text, std::move(new_text));
    }

    void node::send_completed()
    {
        if (extras_)
        {
            extras_->completed.emit();
        }
    }

    void node::set_frame(gfx::rect r)
    {
        const bool size_diff = (frame_.width != r.width || frame_.height != r.height);
        frame_ = r;
        if (size_diff && extras_)
        {
            extras_->size_changed.emit({r.width, r.height});
        }
    }
} // namespace natui::ui
