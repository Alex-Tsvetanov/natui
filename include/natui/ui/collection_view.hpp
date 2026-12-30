#pragma once

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace natui::ui
{
    class node;
    class ui_context;

    /// Lightweight data model item passed into CollectionView/CarouselView DataTemplate builders.
    struct collection_item_data
    {
        std::string text;
        std::vector<std::pair<std::string, std::string>> fields;
        std::vector<collection_item_data> children;

        [[nodiscard]] std::string field_or_text(std::string_view key) const;
        [[nodiscard]] std::string format_field(std::string_view key, std::string_view fmt) const;
    };

    using item_template_fn = std::function<std::unique_ptr<node>(ui_context*, const collection_item_data&)>;

    /// Lazily attached CollectionView / CarouselView item source & template state inside node_extras.
    struct collection_state
    {
        std::vector<collection_item_data> items;
        bool has_structured_items{false};
        item_template_fn item_template;
        item_template_fn group_header_template;
        item_template_fn group_footer_template;
        item_template_fn header_template;
        item_template_fn footer_template;
        item_template_fn empty_view_template;
        std::function<std::unique_ptr<node>(ui_context*)> empty_view_factory;
    };
} // namespace natui::ui
