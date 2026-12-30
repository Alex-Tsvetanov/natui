#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

#include "natui/core/prop_value.hpp"
#include "natui/core/resource_dictionary.hpp"
#include "natui/core/schema.hpp"
#include "natui/core/style.hpp"
#include "natui/gfx/color.hpp"
#include "natui/gfx/geometry.hpp"
#include "natui/gfx/paint.hpp"
#include "natui/ui/blueprint.hpp"
#include "natui/ui/collection_view.hpp"
#include "natui/ui/node.hpp"

namespace natui::examples::gallery
{
    inline constexpr std::array<std::string_view, 6> k_page_names{
        "controls", "layouts", "shapes", "collections", "theming", "xaml",
    };

    [[nodiscard]] inline const std::array<std::string_view, 6>& page_names() noexcept
    {
        return k_page_names;
    }

    [[nodiscard]] inline ui::screen build_controls_page(int tap_count = 0)
    {
        core::formatted_text_spans fmt_spans;
        core::text_span sp1;
        sp1.text = "natui ";
        sp1.font_attrs = core::font_attributes::bold;
        sp1.text_color = gfx::color::from_rgba_u8(81, 43, 212, 255);
        fmt_spans.push_back(sp1);
        core::text_span sp2;
        sp2.text = "Controls ";
        sp2.font_attrs = core::font_attributes::italic;
        fmt_spans.push_back(sp2);
        core::text_span sp3;
        sp3.text = "Showcase";
        sp3.decorations = core::text_decorations::underline;
        fmt_spans.push_back(sp3);

        return ui::content_page("Controls")
            .children({
                ui::blueprint(core::control_kind::scroll_view)
                    .child(
                        ui::vstack(10.0)
                            .padding(gfx::thickness{16.0})
                            .children({
                                ui::label("")
                                    .set(core::prop_id::formatted_text, fmt_spans)
                                    .font_size(20.0)
                                    .automation_id("gallery_header_lbl"),
                                ui::button("Tap Counter: " + std::to_string(tap_count))
                                    .background_color(gfx::color::from_rgba_u8(81, 43, 212, 255))
                                    .text_color(gfx::colors::white)
                                    .set(core::prop_id::corner_radius, gfx::corner_radius{8.0})
                                    .automation_id("gallery_tap_btn"),
                                ui::entry("Username").text("ada.lovelace").automation_id("gallery_entry"),
                                ui::entry("Password")
                                    .text("secret")
                                    .set(core::prop_id::is_password, true)
                                    .automation_id("gallery_pwd"),
                                ui::blueprint(core::control_kind::search_bar)
                                    .placeholder("Search controls...")
                                    .automation_id("gallery_search"),
                                ui::blueprint(core::control_kind::editor)
                                    .height(68.0)
                                    .text("Multi-line editor sample")
                                    .automation_id("gallery_editor"),
                                ui::blueprint(core::control_kind::slider)
                                    .set(core::prop_id::minimum, 0.0)
                                    .set(core::prop_id::maximum, 100.0)
                                    .set(core::prop_id::value, 65.0)
                                    .automation_id("gallery_slider"),
                                ui::hstack(12.0)
                                    .children({
                                        ui::blueprint(core::control_kind::switch_control)
                                            .set(core::prop_id::is_toggled, true)
                                            .automation_id("gallery_switch"),
                                        ui::blueprint(core::control_kind::check_box)
                                            .set(core::prop_id::is_checked, true)
                                            .automation_id("gallery_check"),
                                        ui::blueprint(core::control_kind::radio_button)
                                            .set(core::prop_id::content_text, std::string("Option A"))
                                            .set(core::prop_id::is_checked, true)
                                            .automation_id("gallery_radio"),
                                    }),
                                ui::blueprint(core::control_kind::stepper)
                                    .set(core::prop_id::minimum, 0.0)
                                    .set(core::prop_id::maximum, 10.0)
                                    .set(core::prop_id::increment, 1.0)
                                    .set(core::prop_id::value, 4.0)
                                    .automation_id("gallery_stepper"),
                                ui::blueprint(core::control_kind::progress_bar)
                                    .set(core::prop_id::progress, 0.72)
                                    .automation_id("gallery_progress"),
                                ui::hstack(12.0)
                                    .children({
                                        ui::blueprint(core::control_kind::activity_indicator)
                                            .set(core::prop_id::is_running, true)
                                            .automation_id("gallery_spinner"),
                                        ui::blueprint(core::control_kind::picker)
                                            .set(core::prop_id::items,
                                                 core::string_list{"C++26", "Win32/D2D", "GTK4", "UIKit", "Android"})
                                            .set(core::prop_id::selected_index, std::int32_t{0})
                                            .automation_id("gallery_picker"),
                                    }),
                                ui::hstack(12.0)
                                    .children({
                                        ui::blueprint(core::control_kind::date_picker)
                                            .set(core::prop_id::date_text, std::string("2026-12-14"))
                                            .automation_id("gallery_date"),
                                        ui::blueprint(core::control_kind::time_picker)
                                            .set(core::prop_id::time_text, std::string("09:30"))
                                            .automation_id("gallery_time"),
                                    }),
                            })),
            });
    }

    [[nodiscard]] inline ui::screen build_layouts_page()
    {
        gfx::linear_gradient_paint hero_grad;
        hero_grad.start = {0.0, 0.0};
        hero_grad.end = {1.0, 1.0};
        hero_grad.stops = {
            gfx::gradient_stop{0.0F, gfx::color::from_rgba_u8(81, 43, 212, 255)},
            gfx::gradient_stop{1.0F, gfx::color::from_rgba_u8(37, 99, 235, 255)},
        };

        return ui::content_page("Layouts")
            .children({
                ui::blueprint(core::control_kind::scroll_view)
                    .child(
                        ui::vstack(14.0)
                            .padding(gfx::thickness{16.0})
                            .children({
                                ui::blueprint(core::control_kind::border)
                                    .padding(gfx::thickness{14.0})
                                    .set(core::prop_id::corner_radius, gfx::corner_radius{12.0})
                                    .set(core::prop_id::border_color, gfx::color::from_rgba_u8(199, 210, 254, 255))
                                    .set(core::prop_id::border_width, 1.5)
                                    .set(core::prop_id::background, gfx::paint{hero_grad})
                                    .children({
                                        ui::label("Border + LinearGradientBrush")
                                            .text_color(gfx::colors::white)
                                            .font_size(18.0),
                                    }),
                                ui::grid()
                                    .row_defs({core::grid_length::auto_len(), core::grid_length::absolute(64.0)})
                                    .col_defs({core::grid_length::star(1.0), core::grid_length::star(2.0)})
                                    .row_spacing(8.0)
                                    .col_spacing(8.0)
                                    .children({
                                        ui::label("Col 0")
                                            .grid_row(0)
                                            .grid_column(0)
                                            .background_color(gfx::color::from_rgba_u8(224, 231, 255, 255))
                                            .padding(gfx::thickness{8.0}),
                                        ui::label("Col 1 (2*)")
                                            .grid_row(0)
                                            .grid_column(1)
                                            .background_color(gfx::color::from_rgba_u8(219, 234, 254, 255))
                                            .padding(gfx::thickness{8.0}),
                                        ui::label("ColumnSpan=2 Footer")
                                            .grid_row(1)
                                            .grid_column(0)
                                            .set(core::prop_id::grid_column_span, std::int32_t{2})
                                            .background_color(gfx::color::from_rgba_u8(243, 244, 246, 255))
                                            .padding(gfx::thickness{8.0}),
                                    }),
                                ui::blueprint(core::control_kind::flex_layout)
                                    .set(core::prop_id::flex_direction_prop, core::flex_direction::row)
                                    .height(48.0)
                                    .children({
                                        ui::button("Flex 1").set(core::prop_id::flex_grow, 1.0),
                                        ui::button("Flex 2").set(core::prop_id::flex_grow, 2.0),
                                    }),
                                ui::blueprint(core::control_kind::absolute_layout)
                                    .height(72.0)
                                    .background_color(gfx::color::from_rgba_u8(248, 250, 252, 255))
                                    .children({
                                        ui::label("Pinned Top-Left")
                                            .set(core::prop_id::absolute_bounds, gfx::rect{10.0, 10.0, 150.0, 28.0}),
                                        ui::label("Pinned Bottom-Right")
                                            .set(core::prop_id::absolute_bounds, gfx::rect{180.0, 34.0, 160.0, 28.0}),
                                    }),
                                ui::blueprint(core::control_kind::frame)
                                    .padding(gfx::thickness{12.0})
                                    .background_color(gfx::colors::white)
                                    .set(core::prop_id::border_color, gfx::color::from_rgba_u8(203, 213, 225, 255))
                                    .set(core::prop_id::corner_radius, gfx::corner_radius{10.0})
                                    .set(core::prop_id::has_shadow, true)
                                    .children({
                                        ui::label("Elevated Frame Card"),
                                    }),
                            })),
            });
    }

    [[nodiscard]] inline ui::screen build_shapes_page()
    {
        gfx::radial_gradient_paint rad_fill;
        rad_fill.center = {0.5, 0.5};
        rad_fill.radius = 0.6;
        rad_fill.stops = {
            gfx::gradient_stop{0.0F, gfx::color::from_rgba_u8(253, 224, 71, 255)},
            gfx::gradient_stop{1.0F, gfx::color::from_rgba_u8(234, 88, 12, 255)},
        };

        return ui::content_page("Shapes")
            .children({
                ui::vstack(14.0)
                    .padding(gfx::thickness{16.0})
                    .children({
                        ui::label("Vector Shapes & Gradients").font_size(20.0),
                        ui::hstack(12.0)
                            .children({
                                ui::blueprint(core::control_kind::box_view)
                                    .width(64.0)
                                    .height(64.0)
                                    .set(core::prop_id::color, gfx::color::from_rgba_u8(99, 102, 241, 255))
                                    .set(core::prop_id::corner_radius, gfx::corner_radius{12.0}),
                                ui::blueprint(core::control_kind::ellipse)
                                    .width(80.0)
                                    .height(64.0)
                                    .set(core::prop_id::fill, gfx::paint{rad_fill})
                                    .set(core::prop_id::stroke, gfx::paint{gfx::solid_paint{gfx::colors::black}})
                                    .set(core::prop_id::stroke_thickness, 2.0),
                                ui::blueprint(core::control_kind::rectangle)
                                    .width(80.0)
                                    .height(64.0)
                                    .set(core::prop_id::radius_x, 10.0)
                                    .set(core::prop_id::radius_y, 10.0)
                                    .set(core::prop_id::fill,
                                         gfx::paint{gfx::solid_paint{gfx::color::from_rgba_u8(219, 234, 254, 255)}})
                                    .set(core::prop_id::stroke,
                                         gfx::paint{gfx::solid_paint{gfx::color::from_rgba_u8(37, 99, 235, 255)}})
                                    .set(core::prop_id::stroke_thickness, 2.0)
                                    .set(core::prop_id::stroke_dash_array, core::double_list{4.0, 2.0}),
                            }),
                        ui::blueprint(core::control_kind::line)
                            .width(240.0)
                            .height(20.0)
                            .set(core::prop_id::x1, 4.0)
                            .set(core::prop_id::y1, 10.0)
                            .set(core::prop_id::x2, 236.0)
                            .set(core::prop_id::y2, 10.0)
                            .set(core::prop_id::stroke,
                                 gfx::paint{gfx::solid_paint{gfx::color::from_rgba_u8(220, 38, 38, 255)}})
                            .set(core::prop_id::stroke_thickness, 3.0),
                        ui::hstack(16.0)
                            .children({
                                ui::blueprint(core::control_kind::polygon)
                                    .width(80.0)
                                    .height(80.0)
                                    .set(core::prop_id::points,
                                         core::point_list{{40.0, 4.0}, {76.0, 74.0}, {4.0, 74.0}})
                                    .set(core::prop_id::fill,
                                         gfx::paint{gfx::solid_paint{gfx::color::from_rgba_u8(34, 197, 94, 255)}})
                                    .set(core::prop_id::stroke, gfx::paint{gfx::solid_paint{gfx::colors::black}})
                                    .set(core::prop_id::stroke_thickness, 2.0),
                                ui::blueprint(core::control_kind::polyline)
                                    .width(120.0)
                                    .height(80.0)
                                    .set(core::prop_id::points,
                                         core::point_list{{4.0, 60.0}, {34.0, 14.0}, {64.0, 60.0}, {94.0, 14.0}})
                                    .set(core::prop_id::stroke,
                                         gfx::paint{gfx::solid_paint{gfx::color::from_rgba_u8(147, 51, 234, 255)}})
                                    .set(core::prop_id::stroke_thickness, 3.0),
                                ui::blueprint(core::control_kind::path_shape)
                                    .width(100.0)
                                    .height(100.0)
                                    .set(core::prop_id::path_data,
                                         std::string(
                                             "M 50 5 L 61 38 L 95 38 L 68 58 L 78 92 L 50 72 L 22 92 L 32 58 L 5 38 L 39 38 Z"))
                                    .set(core::prop_id::fill,
                                         gfx::paint{gfx::solid_paint{gfx::color::from_rgba_u8(250, 204, 21, 255)}})
                                    .set(core::prop_id::stroke, gfx::paint{gfx::solid_paint{gfx::colors::black}})
                                    .set(core::prop_id::stroke_thickness, 2.0)
                                    .set(core::prop_id::shape_aspect, core::stretch_mode::uniform),
                            }),
                        ui::blueprint(core::control_kind::indicator_view)
                            .width(140.0)
                            .height(24.0)
                            .set(core::prop_id::count_prop, std::int32_t{4})
                            .set(core::prop_id::position, std::int32_t{1})
                            .set(core::prop_id::indicator_size, 10.0)
                            .set(core::prop_id::indicator_color, gfx::colors::light_gray)
                            .set(core::prop_id::selected_indicator_color,
                                 gfx::color::from_rgba_u8(81, 43, 212, 255)),
                    }),
            });
    }

    [[nodiscard]] inline ui::screen build_collections_page()
    {
        return ui::content_page("Collections")
            .children({
                ui::vstack(12.0)
                    .padding(gfx::thickness{16.0})
                    .children({
                        ui::label("CollectionView, CarouselView & TableView").font_size(18.0),
                        ui::blueprint(core::control_kind::collection_view)
                            .height(180.0)
                            .set(core::prop_id::header_text, std::string("Architecture Modules"))
                            .set(core::prop_id::footer_text, std::string("End of Modules"))
                            .set(core::prop_id::selection_mode_prop, core::selection_mode::single)
                            .automation_id("gallery_cv"),
                        ui::blueprint(core::control_kind::carousel_view)
                            .height(100.0)
                            .set(core::prop_id::items_source,
                                 core::string_list{"Slide 1: UIKit & Catalyst", "Slide 2: Win32 & D2D",
                                                   "Slide 3: GTK4 & Android"})
                            .set(core::prop_id::position, std::int32_t{0})
                            .automation_id("gallery_car"),
                        ui::blueprint(core::control_kind::indicator_view)
                            .height(20.0)
                            .set(core::prop_id::count_prop, std::int32_t{3})
                            .set(core::prop_id::position, std::int32_t{0}),
                        ui::blueprint(core::control_kind::table_view)
                            .height(140.0)
                            .automation_id("gallery_tv")
                            .children({
                                ui::blueprint(core::control_kind::table_section)
                                    .title("Settings")
                                    .children({
                                        ui::blueprint(core::control_kind::text_cell).text("Version 1.0"),
                                        ui::blueprint(core::control_kind::switch_cell)
                                            .set(core::prop_id::is_on, true),
                                        ui::blueprint(core::control_kind::entry_cell)
                                            .text("Device Name"),
                                    }),
                            }),
                    }),
            });
    }

    inline void populate_collections_page(ui::node& root)
    {
        if (auto* const cv = root.find_by_automation_id("gallery_cv"))
        {
            auto& st = cv->ensure_collection();
            st.has_structured_items = true;
            st.items = {
                ui::collection_item_data{"natui_core — Single-Source Schema", {{"Tag", "C++26"}}, {}},
                ui::collection_item_data{"natui_gfx — Vector & Color", {{"Tag", "Zero-UB"}}, {}},
                ui::collection_item_data{"natui_layout — Constraints Pass", {{"Tag", "MAUI"}}, {}},
                ui::collection_item_data{"natui_xamlc — AOT XAML Compiler", {{"Tag", "Safe"}}, {}},
            };
            st.item_template = [](ui::ui_context* ctx, const ui::collection_item_data& item) {
                return ui::label(item.text).padding(gfx::thickness{6.0, 4.0}).materialize(ctx);
            };
            cv->rebuild_collection_items();
        }
        if (auto* const car = root.find_by_automation_id("gallery_car"))
        {
            car->rebuild_collection_items();
        }
    }

    inline void apply_theming_resources(ui::ui_context& ctx, bool dark_theme)
    {
        ctx.dark_theme = dark_theme;
        if (!ctx.app_resources)
        {
            ctx.app_resources = std::make_shared<core::resource_dictionary>();
        }
        ctx.app_resources->set(
            "CardBg",
            dark_theme ? gfx::color::from_rgba_u8(39, 39, 42, 255) : gfx::color::from_rgba_u8(241, 245, 249, 255));
        ctx.app_resources->set("PrimaryText", dark_theme ? gfx::colors::white : gfx::color::from_rgba_u8(15, 23, 42, 255));
    }

    [[nodiscard]] inline ui::screen build_theming_page(bool dark_theme)
    {
        auto base_card = std::make_shared<core::style>("Border");
        base_card->add_setter(core::prop_id::corner_radius, gfx::corner_radius{10.0});
        base_card->add_setter(core::prop_id::border_width, 1.5);

        auto accent_card = std::make_shared<core::style>("Border");
        accent_card->set_based_on(base_card);
        accent_card->add_setter(core::prop_id::border_color, gfx::color::from_rgba_u8(81, 43, 212, 255));
        accent_card->add_dynamic_resource_setter(core::prop_id::background_color, "CardBg");

        return ui::content_page("Theming")
            .children({
                ui::vstack(14.0)
                    .padding(gfx::thickness{16.0})
                    .children({
                        ui::label(dark_theme ? "Theme: Dark" : "Theme: Light")
                            .font_size(20.0)
                            .automation_id("theme_state_lbl"),
                        ui::button(dark_theme ? "Switch to Light Theme" : "Switch to Dark Theme")
                            .automation_id("theme_toggle_btn"),
                        ui::blueprint(core::control_kind::border)
                            .padding(gfx::thickness{14.0})
                            .set(core::prop_id::style, core::style_handle{accent_card})
                            .automation_id("themed_card")
                            .children({
                                ui::label("DynamicResource + BasedOn Style Card")
                                    .automation_id("themed_card_lbl"),
                            }),
                        ui::vstack(8.0)
                            .set(core::prop_id::is_enabled, false)
                            .automation_id("disabled_group")
                            .children({
                                ui::button("Cascaded Disabled Button").automation_id("cascaded_disabled_btn"),
                                ui::label("Inherits disabled visual hierarchy"),
                            }),
                    }),
            });
    }
} // namespace natui::examples::gallery
