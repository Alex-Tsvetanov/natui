#pragma once

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "natui/core/move_only_function.hpp"
#include "natui/core/prop_value.hpp"
#include "natui/core/schema.hpp"
#include "natui/ui/node.hpp"

namespace natui::ui
{
    struct blueprint_prop
    {
        core::prop_id id;
        core::prop_value value;
    };

    /// Pure value-semantic declarative UI node (`coroute`-route returnable, decoupled from OS mounting).
    /// Supports tree reconciliation onto mounted `natui::ui::node` trees in O(changes).
    class blueprint
    {
    public:
        explicit blueprint(core::control_kind kind) : kind_(kind) {}

        [[nodiscard]] core::control_kind kind() const noexcept
        {
            return kind_;
        }
        [[nodiscard]] const std::string& key() const noexcept
        {
            return key_;
        }
        [[nodiscard]] const std::vector<blueprint_prop>& props() const noexcept
        {
            return props_;
        }
        [[nodiscard]] const std::vector<blueprint>& children() const noexcept
        {
            return children_;
        }

        blueprint& with_key(std::string k) &
        {
            key_ = std::move(k);
            return *this;
        }
        blueprint&& with_key(std::string k) &&
        {
            key_ = std::move(k);
            return std::move(*this);
        }

        blueprint& set(core::prop_id id, core::prop_value v) &
        {
            for (auto& p : props_)
            {
                if (p.id == id)
                {
                    p.value = std::move(v);
                    return *this;
                }
            }
            props_.push_back(blueprint_prop{id, std::move(v)});
            return *this;
        }
        blueprint&& set(core::prop_id id, core::prop_value v) &&
        {
            set(id, std::move(v));
            return std::move(*this);
        }

        blueprint& text(std::string v) & { return set(core::prop_id::text, std::move(v)); }
        blueprint&& text(std::string v) && { return std::move(text(std::move(v))); }

        blueprint& title(std::string v) & { return set(core::prop_id::title, std::move(v)); }
        blueprint&& title(std::string v) && { return std::move(title(std::move(v))); }

        blueprint& automation_id(std::string v) & { return set(core::prop_id::automation_id, std::move(v)); }
        blueprint&& automation_id(std::string v) && { return std::move(automation_id(std::move(v))); }

        blueprint& placeholder(std::string v) & { return set(core::prop_id::placeholder, std::move(v)); }
        blueprint&& placeholder(std::string v) && { return std::move(placeholder(std::move(v))); }

        blueprint& font_size(double v) & { return set(core::prop_id::font_size, v); }
        blueprint&& font_size(double v) && { return std::move(font_size(v)); }

        blueprint& text_color(gfx::color c) & { return set(core::prop_id::text_color, c); }
        blueprint&& text_color(gfx::color c) && { return std::move(text_color(c)); }

        blueprint& background_color(gfx::color c) & { return set(core::prop_id::background_color, c); }
        blueprint&& background_color(gfx::color c) && { return std::move(background_color(c)); }

        blueprint& margin(gfx::thickness t) & { return set(core::prop_id::margin, t); }
        blueprint&& margin(gfx::thickness t) && { return std::move(margin(t)); }

        blueprint& padding(gfx::thickness t) & { return set(core::prop_id::padding, t); }
        blueprint&& padding(gfx::thickness t) && { return std::move(padding(t)); }

        blueprint& spacing(double v) & { return set(core::prop_id::spacing, v); }
        blueprint&& spacing(double v) && { return std::move(spacing(v)); }

        blueprint& width(double v) & { return set(core::prop_id::width_request, v); }
        blueprint&& width(double v) && { return std::move(width(v)); }

        blueprint& height(double v) & { return set(core::prop_id::height_request, v); }
        blueprint&& height(double v) && { return std::move(height(v)); }

        blueprint& horizontal(core::layout_options o) & { return set(core::prop_id::horizontal_options, o); }
        blueprint&& horizontal(core::layout_options o) && { return std::move(horizontal(o)); }

        blueprint& vertical(core::layout_options o) & { return set(core::prop_id::vertical_options, o); }
        blueprint&& vertical(core::layout_options o) && { return std::move(vertical(o)); }

        blueprint& grid_row(std::int32_t r) & { return set(core::prop_id::grid_row, r); }
        blueprint&& grid_row(std::int32_t r) && { return std::move(grid_row(r)); }

        blueprint& grid_column(std::int32_t c) & { return set(core::prop_id::grid_column, c); }
        blueprint&& grid_column(std::int32_t c) && { return std::move(grid_column(c)); }

        blueprint& row_defs(core::grid_length_list defs) & { return set(core::prop_id::row_definitions, std::move(defs)); }
        blueprint&& row_defs(core::grid_length_list defs) && { return std::move(row_defs(std::move(defs))); }

        blueprint& col_defs(core::grid_length_list defs) & { return set(core::prop_id::column_definitions, std::move(defs)); }
        blueprint&& col_defs(core::grid_length_list defs) && { return std::move(col_defs(std::move(defs))); }

        blueprint& row_spacing(double v) & { return set(core::prop_id::row_spacing, v); }
        blueprint&& row_spacing(double v) && { return std::move(row_spacing(v)); }

        blueprint& col_spacing(double v) & { return set(core::prop_id::column_spacing, v); }
        blueprint&& col_spacing(double v) && { return std::move(col_spacing(v)); }

        blueprint& command(core::command_ptr cmd) & { return set(core::prop_id::command, std::move(cmd)); }
        blueprint&& command(core::command_ptr cmd) && { return std::move(command(std::move(cmd))); }

        blueprint& children(std::vector<blueprint> ch) &
        {
            children_ = std::move(ch);
            return *this;
        }
        blueprint&& children(std::vector<blueprint> ch) &&
        {
            children_ = std::move(ch);
            return std::move(*this);
        }

        blueprint& child(blueprint ch) &
        {
            children_.push_back(std::move(ch));
            return *this;
        }
        blueprint&& child(blueprint ch) &&
        {
            children_.push_back(std::move(ch));
            return std::move(*this);
        }

        [[nodiscard]] std::unique_ptr<node> materialize(ui_context* ctx = nullptr) const;

    private:
        core::control_kind kind_;
        std::string key_;
        std::vector<blueprint_prop> props_;
        std::vector<blueprint> children_;
    };

    using screen = blueprint;

    /// Reconciles `target` in place against `bp` (updating only changed prop_ids and matching keyed/kind children).
    /// Returns a brand-new materialized node if `target->kind() != bp.kind()`.
    std::unique_ptr<node> reconcile(std::unique_ptr<node> target, const blueprint& bp, ui_context* ctx = nullptr);

    // Ergonomic fluent builders (coroute-friendly)
    [[nodiscard]] inline blueprint label(std::string txt = {})
    {
        blueprint b(core::control_kind::label);
        if (!txt.empty())
        {
            b.text(std::move(txt));
        }
        return b;
    }

    [[nodiscard]] inline blueprint button(std::string txt = {})
    {
        blueprint b(core::control_kind::button);
        if (!txt.empty())
        {
            b.text(std::move(txt));
        }
        return b;
    }

    [[nodiscard]] inline blueprint entry(std::string ph = {})
    {
        blueprint b(core::control_kind::entry);
        if (!ph.empty())
        {
            b.placeholder(std::move(ph));
        }
        return b;
    }

    [[nodiscard]] inline blueprint vstack(double spacing_val = 0.0)
    {
        blueprint b(core::control_kind::vertical_stack_layout);
        if (spacing_val != 0.0)
        {
            b.spacing(spacing_val);
        }
        return b;
    }

    [[nodiscard]] inline blueprint hstack(double spacing_val = 0.0)
    {
        blueprint b(core::control_kind::horizontal_stack_layout);
        if (spacing_val != 0.0)
        {
            b.spacing(spacing_val);
        }
        return b;
    }

    [[nodiscard]] inline blueprint grid()
    {
        return blueprint(core::control_kind::grid);
    }

    [[nodiscard]] inline blueprint content_page(std::string page_title = {})
    {
        blueprint b(core::control_kind::content_page);
        if (!page_title.empty())
        {
            b.title(std::move(page_title));
        }
        return b;
    }
} // namespace natui::ui
