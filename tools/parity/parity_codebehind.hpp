#pragma once

#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

#include "natui/ui/node.hpp"

namespace natui::parity
{
    namespace detail
    {
        inline void collect_by_kind(ui::node& root, core::control_kind kind, std::vector<ui::node*>& out)
        {
            if (root.kind() == kind)
            {
                out.push_back(&root);
            }
            for (const auto& c : root.children())
            {
                if (c)
                {
                    collect_by_kind(*c, kind, out);
                }
            }
        }

        [[nodiscard]] inline ui::collection_item_data make_team(std::string name,
                                                                 std::initializer_list<const char*> members)
        {
            ui::collection_item_data grp;
            grp.text = std::move(name);
            grp.fields = {{"Name", grp.text}};
            for (const char* m : members)
            {
                ui::collection_item_data item;
                item.text = m;
                item.fields = {{"Name", m}};
                grp.children.push_back(std::move(item));
            }
            return grp;
        }

        [[nodiscard]] inline std::vector<ui::collection_item_data> super_teams()
        {
            return {
                make_team("Avengers",
                          {"Thor", "Captain America", "Iron Man", "The Hulk", "Ant-Man", "Wasp", "Hawkeye",
                           "Black Panther", "Black Widow", "Doctor Druid", "She-Hulk", "Mockingbird"}),
                make_team("Fantastic Four",
                          {"The Thing", "The Human Torch", "The Invisible Woman", "Mr. Fantastic"}),
                make_team("Defenders",
                          {"Doctor Strange", "Namor", "Hulk", "Silver Surfer", "Hellcat", "Nighthawk",
                           "Yellowjacket"}),
                make_team("Heroes for Hire",
                          {"Luke Cage", "Iron Fist", "Misty Knight", "Colleen Wing", "Shang-Chi"}),
                make_team("West Coast Avengers",
                          {"Hawkeye", "Mockingbird", "War Machine", "Wonder Man", "Tigra"}),
                make_team("Great Lakes Avengers",
                          {"Squirrel Girl", "Dinah Soar", "Mr. Immortal", "Flatman", "Doorman"}),
            };
        }
    } // namespace detail

    inline void apply_reference_codebehind(std::string_view key, ui::node& root)
    {
        if (key == "basic_grouping" || key == "grid_grouping" || key == "grouping_no_templates" ||
            key == "grouping_plus_selection" || key == "measure_first_strategy" || key == "scroll_to_group" ||
            key == "switch_grouping")
        {
            if (ui::node* const cv = root.find_by_name("CollectionView"))
            {
                auto& st = cv->ensure_collection();
                st.items = detail::super_teams();
                st.has_structured_items = true;
                cv->rebuild_collection_items();
            }
            return;
        }

        if (key == "some_empty_groups")
        {
            if (ui::node* const cv = root.find_by_name("CollectionView"))
            {
                auto& st = cv->ensure_collection();
                st.items = {
                    detail::make_team("Avengers", {"Thor", "Captain America"}),
                    detail::make_team("Thundercats", {}),
                    detail::make_team("Avengers", {"Thor", "Captain America"}),
                    detail::make_team("Bionic Six", {}),
                    detail::make_team("Fantastic Four",
                                      {"The Thing", "The Human Torch", "The Invisible Woman", "Mr. Fantastic"}),
                };
                st.has_structured_items = true;
                cv->rebuild_collection_items();
            }
            return;
        }

        if (key == "header_footer_template")
        {
            if (ui::node* const cv = root.find_by_name("ItemsCV"))
            {
                auto& st = cv->ensure_collection();
                st.items.clear();
                const char* const imgs[] = {"cover1.jpg", "oasis.jpg", "photo.jpg"};
                for (int n = 0; n < 3; ++n)
                {
                    const std::string img = imgs[n];
                    const std::string cap = img + ", " + std::to_string(n);
                    st.items.push_back(ui::collection_item_data{
                        .text = cap,
                        .fields = {{"Image", img}, {"Caption", cap}},
                        .children = {},
                    });
                }
                st.has_structured_items = true;
                cv->rebuild_collection_items();
            }
            return;
        }

        if (key == "nested_collection")
        {
            if (ui::node* const cv = root.find_by_name("CollectionView"))
            {
                auto& st = cv->ensure_collection();
                st.items.clear();
                const char* const imgs[] = {
                    "cover1.jpg", "oasis.jpg", "photo.jpg", "Vegetables.jpg", "Fruits.jpg", "FlowerBuds.jpg",
                    "Legumes.jpg",
                };
                for (int n = 0; n < 20; ++n)
                {
                    const std::string title = "Source " + std::to_string(n);
                    ui::collection_item_data src;
                    src.text = title;
                    src.fields = {{"Title", title}};
                    const int count = 6 + (n % 9);
                    for (int m = 0; m < count; ++m)
                    {
                        const std::string img = imgs[m % 7];
                        const std::string cap = img + ", " + std::to_string(m);
                        src.children.push_back(ui::collection_item_data{
                            .text = cap,
                            .fields = {{"Caption", cap}, {"Image", img}, {"Index", std::to_string(m)}},
                            .children = {},
                        });
                    }
                    st.items.push_back(std::move(src));
                }
                st.has_structured_items = true;
                cv->rebuild_collection_items();
            }
            return;
        }

        if (key == "selection_synchronization")
        {
            std::vector<ui::node*> cvs;
            detail::collect_by_kind(root, core::control_kind::collection_view, cvs);
            const core::string_list items{"Item 1", "Item 2", "Item 3", "Item 4"};
            const core::string_list in_source_many{"Item 3", "Item 2"};
            const core::string_list not_in_source_many{"Foo", "Bar", "Baz"};
            for (std::size_t i = 0; i < cvs.size(); ++i)
            {
                ui::node* const cv = cvs[i];
                cv->set_prop(core::prop_id::items_source, items);
                if (i == 0 || i == 1 || i == 8)
                {
                    cv->set_prop(core::prop_id::selected_items, in_source_many);
                }
                else if (i == 2 || i == 3)
                {
                    cv->set_prop(core::prop_id::selected_item, std::string("Item 2"));
                }
                else if (i == 4 || i == 5)
                {
                    cv->set_prop(core::prop_id::selected_items, not_in_source_many);
                }
                else if (i == 6 || i == 7)
                {
                    cv->set_prop(core::prop_id::selected_item, std::string("Foo"));
                }
                cv->rebuild_collection_items();
            }
            return;
        }

        if (key == "gap_carousel_position_binding")
        {
            std::vector<ui::node*> cvs;
            detail::collect_by_kind(root, core::control_kind::carousel_view, cvs);
            if (!cvs.empty())
            {
                cvs[0]->set_prop(core::prop_id::position, std::int32_t{1});
            }
        }
    }
} // namespace natui::parity
