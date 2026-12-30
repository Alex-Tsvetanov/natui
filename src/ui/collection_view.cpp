#include "natui/ui/node.hpp"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "natui/core/charconv_sv.hpp"
#include "natui/core/format_string.hpp"

namespace natui::ui
{
    std::string collection_item_data::field_or_text(std::string_view key) const
    {
        if (key.empty() || key == ".")
        {
            return text;
        }
        for (const auto& [k, v] : fields)
        {
            if (k == key)
            {
                return v;
            }
        }
        if (key == "Count")
        {
            return std::to_string(children.size());
        }
        return {};
    }

    std::string collection_item_data::format_field(std::string_view key, std::string_view fmt) const
    {
        std::string val = field_or_text(key);
        if (fmt.empty())
        {
            return val;
        }
        if (key == "Count")
        {
            std::int64_t num = 0;
            if (core::parse_exact_sv(val, num))
            {
                const core::format_arg arg{num};
                if (const auto formatted = core::try_format_dotnet(fmt, std::span<const core::format_arg>(&arg, 1)))
                {
                    return *formatted;
                }
            }
        }
        const core::format_arg arg{val};
        if (const auto formatted = core::try_format_dotnet(fmt, std::span<const core::format_arg>(&arg, 1)))
        {
            return *formatted;
        }
        return val;
    }

    namespace
    {
        [[nodiscard]] std::unique_ptr<node> make_default_collection_label(ui_context* ctx, std::string label_text,
                                                                          bool is_header_or_footer)
        {
            auto lbl = node::create(core::control_kind::label, ctx);
            lbl->set_prop(core::prop_id::text, std::move(label_text));
            if (!is_header_or_footer)
            {
                const double item_fs =
                    (ctx != nullptr && ctx->default_collection_item_font_size > 0.0)
                        ? ctx->default_collection_item_font_size
                        : 14.0;
                lbl->set_prop(core::prop_id::font_size, item_fs);
                if (ctx != nullptr && ctx->default_collection_item_min_height > 0.0)
                {
                    lbl->set_prop(core::prop_id::minimum_height_request, ctx->default_collection_item_min_height);
                }
            }
            else if (ctx != nullptr && ctx->default_collection_header_font_size > 0.0)
            {
                lbl->set_prop(core::prop_id::font_size, ctx->default_collection_header_font_size);
            }
            return lbl;
        }

        [[nodiscard]] bool is_item_selected(const collection_item_data& it, core::selection_mode mode,
                                            std::string_view sel_one, const core::string_list& sel_many)
        {
            if (mode == core::selection_mode::single)
            {
                return !sel_one.empty() && it.text == sel_one;
            }
            if (mode == core::selection_mode::multiple)
            {
                return std::ranges::find(sel_many, it.text) != sel_many.end();
            }
            return false;
        }
    } // namespace

    collection_state& node::ensure_collection()
    {
        auto& ex = ensure_extras();
        if (!ex.collection)
        {
            ex.collection = std::make_unique<collection_state>();
        }
        return *ex.collection;
    }

    const collection_state* node::collection() const noexcept
    {
        return (extras_ && extras_->collection) ? extras_->collection.get() : nullptr;
    }

    void node::rebuild_collection_items()
    {
        if (kind_ != core::control_kind::collection_view && kind_ != core::control_kind::carousel_view)
        {
            return;
        }

        clear_children();

        const collection_state* const st = collection();
        std::vector<collection_item_data> fallback_items;
        const std::vector<collection_item_data>* active_items = nullptr;
        if (st != nullptr && st->has_structured_items)
        {
            active_items = &st->items;
        }
        else
        {
            const auto& src = get<core::string_list>(core::prop_id::items_source);
            fallback_items.reserve(src.size());
            for (const auto& s : src)
            {
                fallback_items.push_back(collection_item_data{.text = s, .fields = {}, .children = {}});
            }
            active_items = &fallback_items;
        }

        auto append_child = [&](std::unique_ptr<node> ch, core::collection_child_role role, bool selected = false) {
            if (!ch)
            {
                return;
            }
            ch->set_prop(core::prop_id::child_role, role);
            if (selected && role == core::collection_child_role::item)
            {
                const auto m = ch->margin();
                if (m.left > 0.0 || m.top > 0.0 || m.right > 0.0 || m.bottom > 0.0)
                {
                    auto cell = node::create(core::control_kind::content_view, context_);
                    cell->set_prop(core::prop_id::child_role, role);
                    cell->set_prop(core::prop_id::is_selected, true);
                    cell->add_child(std::move(ch));
                    add_child(std::move(cell));
                    return;
                }
            }
            if (selected)
            {
                ch->set_prop(core::prop_id::is_selected, true);
            }
            add_child(std::move(ch));
        };

        bool showing_empty = false;
        if (active_items->empty())
        {
            const auto& empty_txt = get<std::string>(core::prop_id::empty_view_text);
            if (st != nullptr && st->empty_view_factory)
            {
                append_child(st->empty_view_factory(context_), core::collection_child_role::empty_view);
                showing_empty = true;
            }
            else if (st != nullptr && st->empty_view_template)
            {
                const collection_item_data empty_datum{};
                append_child(st->empty_view_template(context_, empty_datum), core::collection_child_role::empty_view);
                showing_empty = true;
            }
            else if (!empty_txt.empty())
            {
                auto lbl = node::create(core::control_kind::label, context_);
                lbl->set_prop(core::prop_id::text, empty_txt);
                const double empty_fs = (context_ != nullptr && context_->default_empty_view_font_size > 0.0)
                                            ? context_->default_empty_view_font_size
                                            : 17.0;
                lbl->set_prop(core::prop_id::font_size, empty_fs);
                lbl->set_prop(core::prop_id::horizontal_options, core::layout_options::fill());
                lbl->set_prop(core::prop_id::vertical_options, core::layout_options::fill());
                lbl->set_prop(core::prop_id::horizontal_text_alignment, core::text_alignment::center);
                lbl->set_prop(core::prop_id::vertical_text_alignment, core::text_alignment::center);
                append_child(std::move(lbl), core::collection_child_role::empty_view);
                showing_empty = true;
            }
        }

        if (!showing_empty)
        {
            const auto layout_spec = get<core::items_layout_spec>(core::prop_id::items_layout);
            const bool is_grouped_grid =
                (kind_ == core::control_kind::collection_view) && get<bool>(core::prop_id::is_grouped) &&
                (layout_spec.kind == core::items_layout_kind::vertical_grid ||
                 layout_spec.kind == core::items_layout_kind::horizontal_grid);
            const bool suppress_text_hf =
                is_grouped_grid && context_ != nullptr && context_->grouped_grid_omits_text_header_footer;

            const auto& hdr_txt = get<std::string>(core::prop_id::header_text);
            if (st != nullptr && st->header_template)
            {
                const collection_item_data empty_datum{};
                append_child(st->header_template(context_, empty_datum), core::collection_child_role::header);
            }
            else if (!suppress_text_hf && !hdr_txt.empty())
            {
                append_child(make_default_collection_label(context_, hdr_txt, true),
                             core::collection_child_role::header);
            }

            const auto sel_mode = get<core::selection_mode>(core::prop_id::selection_mode_prop);
            const auto& sel_one = get<std::string>(core::prop_id::selected_item);
            const auto& sel_many = get<core::string_list>(core::prop_id::selected_items);

            if (kind_ == core::control_kind::collection_view && get<bool>(core::prop_id::is_grouped))
            {
                for (const auto& grp : *active_items)
                {
                    if (st != nullptr && st->group_header_template)
                    {
                        append_child(st->group_header_template(context_, grp),
                                     core::collection_child_role::group_header);
                    }
                    else if (context_ != nullptr && context_->collection_empty_group_header_height > 0.0)
                    {
                        auto spacer = node::create(core::control_kind::content_view, context_);
                        const gfx::thickness& ghi = context_->collection_group_header_inset;
                        const double inner_h =
                            std::max(0.0, context_->collection_empty_group_header_height - ghi.top - ghi.bottom);
                        spacer->set_prop(core::prop_id::height_request, inner_h);
                        append_child(std::move(spacer), core::collection_child_role::group_header);
                    }

                    for (const auto& m : grp.children)
                    {
                        std::unique_ptr<node> item_node =
                            (st != nullptr && st->item_template)
                                ? st->item_template(context_, m)
                                : make_default_collection_label(context_, m.field_or_text("Name"), false);
                        append_child(std::move(item_node), core::collection_child_role::item,
                                     is_item_selected(m, sel_mode, sel_one, sel_many));
                    }

                    if (st != nullptr && st->group_footer_template)
                    {
                        append_child(st->group_footer_template(context_, grp),
                                     core::collection_child_role::group_footer);
                    }
                }
            }
            else
            {
                for (const auto& it : *active_items)
                {
                    std::unique_ptr<node> item_node = (st != nullptr && st->item_template)
                                                          ? st->item_template(context_, it)
                                                          : make_default_collection_label(context_, it.text, false);
                    append_child(std::move(item_node), core::collection_child_role::item,
                                 is_item_selected(it, sel_mode, sel_one, sel_many));
                }
            }

            const auto& ftr_txt = get<std::string>(core::prop_id::footer_text);
            if (st != nullptr && st->footer_template)
            {
                const collection_item_data empty_datum{};
                append_child(st->footer_template(context_, empty_datum), core::collection_child_role::footer);
            }
            else if (!suppress_text_hf && !ftr_txt.empty())
            {
                append_child(make_default_collection_label(context_, ftr_txt, true),
                             core::collection_child_role::footer);
            }
        }

        if (extras_ && extras_->peer && context_ != nullptr && context_->peer_factory != nullptr)
        {
            for (std::size_t i = 0; i < children_.size(); ++i)
            {
                auto& ch = children_[i];
                if (!ch)
                {
                    continue;
                }
                ch->mount_native(*context_->peer_factory);
                if (ch->peer() != nullptr)
                {
                    extras_->peer->insert_child_peer(i, *ch->peer());
                }
            }
        }
    }
} // namespace natui::ui
