#include <gtest/gtest.h>

#include <gtk/gtk.h>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

#include "natui/hosting/app.hpp"
#include "natui/ui/blueprint.hpp"
#include "natui/ui/collection_view.hpp"

namespace natui::tests
{
    TEST(Gtk4PlatformTests, MountsRealGtk4WidgetsFiresSignalsAndDisconnectsCleanly)
    {
        hosting::app application;
        EXPECT_EQ(application.backend_name(), "linux_gtk4");

        const auto screen = ui::content_page("GTK4 Smoke")
                                .children({
                                    ui::vstack(8.0)
                                        .padding(gfx::thickness{12.0})
                                        .children({
                                            ui::label("Hello GTK4").automation_id("lbl"),
                                            ui::button("Press").automation_id("btn"),
                                            ui::entry("Hint").text("seed").automation_id("ent"),
                                        }),
                                });
        application.mount_screen(screen, {640.0, 480.0});

        auto* const lbl_node = application.root()->find_by_automation_id("lbl");
        auto* const btn_node = application.root()->find_by_automation_id("btn");
        auto* const ent_node = application.root()->find_by_automation_id("ent");
        ASSERT_NE(lbl_node, nullptr);
        ASSERT_NE(btn_node, nullptr);
        ASSERT_NE(ent_node, nullptr);

        GtkWidget* lbl_w = static_cast<GtkWidget*>(lbl_node->peer()->native_widget_handle());
        GtkWidget* btn_w = static_cast<GtkWidget*>(btn_node->peer()->native_widget_handle());
        GtkWidget* ent_w = static_cast<GtkWidget*>(ent_node->peer()->native_widget_handle());
        ASSERT_TRUE(GTK_IS_LABEL(lbl_w));
        ASSERT_TRUE(GTK_IS_BUTTON(btn_w));
        ASSERT_TRUE(GTK_IS_EDITABLE(ent_w));

        EXPECT_STREQ(gtk_label_get_text(GTK_LABEL(lbl_w)), "Hello GTK4");
        EXPECT_STREQ(gtk_button_get_label(GTK_BUTTON(btn_w)), "Press");
        EXPECT_STREQ(gtk_editable_get_text(GTK_EDITABLE(ent_w)), "seed");

        int clicks = 0;
        btn_node->on_clicked().connect([&]() { ++clicks; });
        g_signal_emit_by_name(btn_w, "clicked");
        EXPECT_EQ(clicks, 1);

        // Two-phase unmount disconnects GTK signal handlers cleanly.
        g_object_ref(btn_w);
        btn_node->unmount_native();
        g_signal_emit_by_name(btn_w, "clicked");
        EXPECT_EQ(clicks, 1);
        g_object_unref(btn_w);
    }

    namespace
    {
        [[nodiscard]] GtkWidget* unwrap_scrolled_fixed(GtkWidget* sw)
        {
            if (sw == nullptr || !GTK_IS_SCROLLED_WINDOW(sw))
            {
                return nullptr;
            }
            GtkWidget* child = gtk_scrolled_window_get_child(GTK_SCROLLED_WINDOW(sw));
            if (child != nullptr && GTK_IS_VIEWPORT(child))
            {
                child = gtk_viewport_get_child(GTK_VIEWPORT(child));
            }
            return (child != nullptr && GTK_IS_FIXED(child)) ? child : nullptr;
        }

        [[nodiscard]] int count_gtk_children(GtkWidget* container)
        {
            int count = 0;
            for (GtkWidget* ch = gtk_widget_get_first_child(container); ch != nullptr;
                 ch = gtk_widget_get_next_sibling(ch))
            {
                ++count;
            }
            return count;
        }
    } // namespace

    TEST(Gtk4PlatformTests, MountsWave2To4ScrollableCollectionTableAndShapeWidgets)
    {
        hosting::app application;
        EXPECT_EQ(application.backend_name(), "linux_gtk4");

        const auto screen =
            ui::content_page("GTK4 Wave 2-4")
                .children({
                    ui::vstack(8.0)
                        .padding(gfx::thickness{8.0})
                        .children({
                            ui::blueprint(core::control_kind::slider)
                                .set(core::prop_id::minimum, 0.0)
                                .set(core::prop_id::maximum, 100.0)
                                .set(core::prop_id::value, 42.0)
                                .automation_id("sld"),
                            ui::blueprint(core::control_kind::switch_control)
                                .set(core::prop_id::is_toggled, true)
                                .automation_id("sw"),
                            ui::blueprint(core::control_kind::check_box)
                                .set(core::prop_id::is_checked, true)
                                .automation_id("chk"),
                            ui::blueprint(core::control_kind::progress_bar)
                                .set(core::prop_id::progress, 0.75)
                                .automation_id("pb"),
                            ui::blueprint(core::control_kind::activity_indicator)
                                .set(core::prop_id::is_running, true)
                                .automation_id("act"),
                            ui::blueprint(core::control_kind::collection_view)
                                .height(160.0)
                                .automation_id("cv"),
                            ui::blueprint(core::control_kind::carousel_view)
                                .height(120.0)
                                .automation_id("car"),
                            ui::blueprint(core::control_kind::table_view)
                                .height(120.0)
                                .automation_id("tv")
                                .children({
                                    ui::blueprint(core::control_kind::table_section)
                                        .title("Section 1")
                                        .children({
                                            ui::blueprint(core::control_kind::text_cell).text("Row 1"),
                                            ui::blueprint(core::control_kind::switch_cell)
                                                .set(core::prop_id::is_on, true),
                                        }),
                                }),
                            ui::blueprint(core::control_kind::ellipse).width(40.0).height(40.0).automation_id("ell"),
                            ui::blueprint(core::control_kind::indicator_view)
                                .set(core::prop_id::count_prop, 3)
                                .automation_id("ind"),
                        }),
                });
        application.mount_screen(screen, {640.0, 960.0});

        auto* const sld_node = application.root()->find_by_automation_id("sld");
        auto* const sw_node = application.root()->find_by_automation_id("sw");
        auto* const chk_node = application.root()->find_by_automation_id("chk");
        auto* const pb_node = application.root()->find_by_automation_id("pb");
        auto* const act_node = application.root()->find_by_automation_id("act");
        auto* const cv_node = application.root()->find_by_automation_id("cv");
        auto* const car_node = application.root()->find_by_automation_id("car");
        auto* const tv_node = application.root()->find_by_automation_id("tv");
        auto* const ell_node = application.root()->find_by_automation_id("ell");
        auto* const ind_node = application.root()->find_by_automation_id("ind");
        ASSERT_NE(sld_node, nullptr);
        ASSERT_NE(sw_node, nullptr);
        ASSERT_NE(chk_node, nullptr);
        ASSERT_NE(pb_node, nullptr);
        ASSERT_NE(act_node, nullptr);
        ASSERT_NE(cv_node, nullptr);
        ASSERT_NE(car_node, nullptr);
        ASSERT_NE(tv_node, nullptr);
        ASSERT_NE(ell_node, nullptr);
        ASSERT_NE(ind_node, nullptr);

        auto& cs = cv_node->ensure_collection();
        cs.has_structured_items = true;
        cs.items = {
            ui::collection_item_data{.text = "Alpha", .fields = {}, .children = {}},
            ui::collection_item_data{.text = "Beta", .fields = {}, .children = {}},
            ui::collection_item_data{.text = "Gamma", .fields = {}, .children = {}},
        };
        cs.item_template = [](ui::ui_context* ctx, const ui::collection_item_data& item) {
            return ui::label(item.text).materialize(ctx);
        };
        cv_node->rebuild_collection_items();
        application.layout_and_flush({640.0, 960.0});

        auto* const sld_w = static_cast<GtkWidget*>(sld_node->peer()->native_widget_handle());
        auto* const sw_w = static_cast<GtkWidget*>(sw_node->peer()->native_widget_handle());
        auto* const chk_w = static_cast<GtkWidget*>(chk_node->peer()->native_widget_handle());
        auto* const pb_w = static_cast<GtkWidget*>(pb_node->peer()->native_widget_handle());
        auto* const act_w = static_cast<GtkWidget*>(act_node->peer()->native_widget_handle());
        auto* const cv_w = static_cast<GtkWidget*>(cv_node->peer()->native_widget_handle());
        auto* const car_w = static_cast<GtkWidget*>(car_node->peer()->native_widget_handle());
        auto* const tv_w = static_cast<GtkWidget*>(tv_node->peer()->native_widget_handle());
        auto* const ell_w = static_cast<GtkWidget*>(ell_node->peer()->native_widget_handle());
        auto* const ind_w = static_cast<GtkWidget*>(ind_node->peer()->native_widget_handle());

        ASSERT_TRUE(GTK_IS_RANGE(sld_w));
        EXPECT_NEAR(gtk_range_get_value(GTK_RANGE(sld_w)), 42.0, 0.5);
        ASSERT_TRUE(GTK_IS_SWITCH(sw_w));
        EXPECT_NE(gtk_switch_get_active(GTK_SWITCH(sw_w)), FALSE);
        ASSERT_TRUE(GTK_IS_CHECK_BUTTON(chk_w));
        EXPECT_NE(gtk_check_button_get_active(GTK_CHECK_BUTTON(chk_w)), FALSE);
        ASSERT_TRUE(GTK_IS_PROGRESS_BAR(pb_w));
        EXPECT_NEAR(gtk_progress_bar_get_fraction(GTK_PROGRESS_BAR(pb_w)), 0.75, 0.01);
        ASSERT_TRUE(GTK_IS_SPINNER(act_w));
        EXPECT_NE(gtk_spinner_get_spinning(GTK_SPINNER(act_w)), FALSE);

        GtkWidget* const cv_fixed = unwrap_scrolled_fixed(cv_w);
        ASSERT_NE(cv_fixed, nullptr);
        EXPECT_EQ(count_gtk_children(cv_fixed), 3);
        GtkWidget* const first_item = gtk_widget_get_first_child(cv_fixed);
        ASSERT_TRUE(GTK_IS_LABEL(first_item));
        EXPECT_STREQ(gtk_label_get_text(GTK_LABEL(first_item)), "Alpha");

        EXPECT_TRUE(GTK_IS_SCROLLED_WINDOW(car_w));
        GtkWidget* const tv_fixed = unwrap_scrolled_fixed(tv_w);
        ASSERT_NE(tv_fixed, nullptr);
        EXPECT_GE(count_gtk_children(tv_fixed), 1);

        EXPECT_TRUE(GTK_IS_DRAWING_AREA(ell_w));
        EXPECT_TRUE(GTK_IS_DRAWING_AREA(ind_w));

        cv_node->unmount_native();
    }

    TEST(Gtk4PlatformTests, AppliesVisualStylesShapesTypographyWebViewGuardAndCapturesValidPng)
    {
        const std::filesystem::path tmp_dir =
            std::filesystem::temp_directory_path() / "natui_gtk4_visual_test";
        std::error_code ec;
        std::filesystem::remove_all(tmp_dir, ec);
        std::filesystem::create_directories(tmp_dir / "Images", ec);

        const std::filesystem::path sample_img = tmp_dir / "Images" / "sample.png";
        {
            cairo_surface_t* const img_surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 16, 16);
            cairo_t* const icr = cairo_create(img_surf);
            cairo_set_source_rgba(icr, 0.2, 0.4, 0.9, 1.0);
            cairo_paint(icr);
            cairo_destroy(icr);
            ASSERT_EQ(cairo_surface_write_to_png(img_surf, sample_img.c_str()), CAIRO_STATUS_SUCCESS);
            cairo_surface_destroy(img_surf);
        }

        hosting::app application;
        application.context().asset_root = tmp_dir.string();

        core::formatted_text_spans spans;
        core::text_span s1;
        s1.text = "Hello ";
        s1.text_color = gfx::colors::red;
        s1.font_attrs = core::font_attributes::bold;
        spans.push_back(s1);
        core::text_span s2;
        s2.text = "GTK4";
        s2.font_attrs = core::font_attributes::italic;
        spans.push_back(s2);

        core::image_source_spec img_spec;
        img_spec.source = "sample.png";
        core::image_source_spec ok_url;
        ok_url.source = "https://example.com";
        core::image_source_spec bad_url;
        bad_url.source = "javascript:alert(1)";

        const auto screen =
            ui::content_page("GTK4 Visual")
                .children({
                    ui::vstack(8.0)
                        .padding(gfx::thickness{12.0})
                        .children({
                            ui::blueprint(core::control_kind::border)
                                .automation_id("bdr")
                                .background_color(gfx::color::from_rgba_u8(230, 240, 255, 255))
                                .set(core::prop_id::border_color, gfx::colors::blue)
                                .set(core::prop_id::border_width, 2.0)
                                .set(core::prop_id::corner_radius, gfx::corner_radius{8.0})
                                .children({
                                    ui::label("")
                                        .automation_id("lbl")
                                        .set(core::prop_id::formatted_text, spans)
                                        .set(core::prop_id::horizontal_text_alignment, core::text_alignment::center)
                                        .set(core::prop_id::text_decorations_prop, core::text_decorations::underline),
                                }),
                            ui::entry("Secret")
                                .automation_id("ent")
                                .text("pass")
                                .set(core::prop_id::is_password, true)
                                .set(core::prop_id::is_read_only, true),
                            ui::blueprint(core::control_kind::stepper)
                                .automation_id("stp")
                                .set(core::prop_id::minimum, 1.0)
                                .set(core::prop_id::maximum, 10.0)
                                .set(core::prop_id::increment, 2.0)
                                .set(core::prop_id::value, 5.0),
                            ui::blueprint(core::control_kind::picker)
                                .automation_id("pck")
                                .set(core::prop_id::items, core::string_list{"One", "Two", "Three"})
                                .set(core::prop_id::selected_index, std::int32_t{1}),
                            ui::blueprint(core::control_kind::ellipse)
                                .automation_id("ell")
                                .set(core::prop_id::width_request, 40.0)
                                .set(core::prop_id::height_request, 24.0)
                                .set(core::prop_id::fill, gfx::paint{gfx::solid_paint{gfx::colors::orange}})
                                .set(core::prop_id::stroke, gfx::paint{gfx::solid_paint{gfx::colors::black}})
                                .set(core::prop_id::stroke_thickness, 2.0),
                            ui::blueprint(core::control_kind::path_shape)
                                .automation_id("pth")
                                .set(core::prop_id::width_request, 40.0)
                                .set(core::prop_id::height_request, 40.0)
                                .set(core::prop_id::path_data, std::string("M 0 0 L 40 40 L 0 40 Z"))
                                .set(core::prop_id::fill, gfx::paint{gfx::solid_paint{gfx::colors::green}}),
                            ui::blueprint(core::control_kind::indicator_view)
                                .automation_id("ind")
                                .set(core::prop_id::width_request, 80.0)
                                .set(core::prop_id::height_request, 20.0)
                                .set(core::prop_id::count_prop, std::int32_t{3})
                                .set(core::prop_id::position, std::int32_t{1}),
                            ui::blueprint(core::control_kind::image)
                                .automation_id("img")
                                .set(core::prop_id::width_request, 32.0)
                                .set(core::prop_id::height_request, 32.0)
                                .set(core::prop_id::source, img_spec),
                            ui::blueprint(core::control_kind::web_view)
                                .automation_id("web_ok")
                                .set(core::prop_id::source, ok_url),
                            ui::blueprint(core::control_kind::web_view)
                                .automation_id("web_bad")
                                .set(core::prop_id::source, bad_url),
                        }),
                });
        application.mount_screen(screen, {400.0, 600.0});

        auto* const bdr_w = static_cast<GtkWidget*>(application.root()->find_by_automation_id("bdr")->peer()->native_widget_handle());
        auto* const lbl_w = static_cast<GtkWidget*>(application.root()->find_by_automation_id("lbl")->peer()->native_widget_handle());
        auto* const ent_w = static_cast<GtkWidget*>(application.root()->find_by_automation_id("ent")->peer()->native_widget_handle());
        auto* const stp_w = static_cast<GtkWidget*>(application.root()->find_by_automation_id("stp")->peer()->native_widget_handle());
        auto* const pck_w = static_cast<GtkWidget*>(application.root()->find_by_automation_id("pck")->peer()->native_widget_handle());
        auto* const ell_w = static_cast<GtkWidget*>(application.root()->find_by_automation_id("ell")->peer()->native_widget_handle());
        auto* const pth_w = static_cast<GtkWidget*>(application.root()->find_by_automation_id("pth")->peer()->native_widget_handle());
        auto* const ind_w = static_cast<GtkWidget*>(application.root()->find_by_automation_id("ind")->peer()->native_widget_handle());
        auto* const img_w = static_cast<GtkWidget*>(application.root()->find_by_automation_id("img")->peer()->native_widget_handle());
        auto* const web_ok_w = static_cast<GtkWidget*>(application.root()->find_by_automation_id("web_ok")->peer()->native_widget_handle());
        auto* const web_bad_w = static_cast<GtkWidget*>(application.root()->find_by_automation_id("web_bad")->peer()->native_widget_handle());

        ASSERT_NE(bdr_w, nullptr);
        char** classes = gtk_widget_get_css_classes(bdr_w);
        ASSERT_NE(classes, nullptr);
        bool has_natui_class = false;
        for (int i = 0; classes[i] != nullptr; ++i)
        {
            if (std::string_view{classes[i]}.starts_with("natui-w-"))
            {
                has_natui_class = true;
            }
        }
        g_strfreev(classes);
        EXPECT_TRUE(has_natui_class);

        ASSERT_TRUE(GTK_IS_LABEL(lbl_w));
        EXPECT_NEAR(gtk_label_get_xalign(GTK_LABEL(lbl_w)), 0.5F, 0.01F);
        EXPECT_STREQ(gtk_label_get_text(GTK_LABEL(lbl_w)), "Hello GTK4");

        ASSERT_TRUE(GTK_IS_ENTRY(ent_w));
        EXPECT_EQ(gtk_entry_get_visibility(GTK_ENTRY(ent_w)), FALSE);
        EXPECT_EQ(gtk_editable_get_editable(GTK_EDITABLE(ent_w)), FALSE);

        ASSERT_TRUE(GTK_IS_SPIN_BUTTON(stp_w));
        EXPECT_NEAR(gtk_spin_button_get_value(GTK_SPIN_BUTTON(stp_w)), 5.0, 0.01);

        ASSERT_TRUE(GTK_IS_DROP_DOWN(pck_w));
        EXPECT_EQ(gtk_drop_down_get_selected(GTK_DROP_DOWN(pck_w)), 1U);

        EXPECT_TRUE(GTK_IS_DRAWING_AREA(ell_w));
        EXPECT_TRUE(GTK_IS_DRAWING_AREA(pth_w));
        EXPECT_TRUE(GTK_IS_DRAWING_AREA(ind_w));

        ASSERT_TRUE(GTK_IS_PICTURE(img_w));
        EXPECT_NE(gtk_picture_get_file(GTK_PICTURE(img_w)), nullptr);

        ASSERT_TRUE(GTK_IS_LABEL(web_ok_w));
        ASSERT_TRUE(GTK_IS_LABEL(web_bad_w));
        EXPECT_STREQ(gtk_label_get_text(GTK_LABEL(web_ok_w)), "https://example.com");
        EXPECT_STREQ(gtk_label_get_text(GTK_LABEL(web_bad_w)), "");

        const std::filesystem::path out_png = tmp_dir / "capture.png";
        ASSERT_TRUE(application.capture_png({400.0, 600.0}, 0.0, 1.0, out_png.string()));
        ASSERT_TRUE(std::filesystem::exists(out_png));
        EXPECT_GT(std::filesystem::file_size(out_png), 200U);

        {
            std::ifstream ifs(out_png, std::ios::binary);
            std::uint8_t sig[8]{};
            ifs.read(reinterpret_cast<char*>(sig), 8);
            ASSERT_TRUE(ifs.good());
            const std::uint8_t expected[8]{0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
            for (int i = 0; i < 8; ++i)
            {
                EXPECT_EQ(sig[i], expected[i]);
            }
        }

        cairo_surface_t* const loaded = cairo_image_surface_create_from_png(out_png.c_str());
        ASSERT_NE(loaded, nullptr);
        EXPECT_EQ(cairo_surface_status(loaded), CAIRO_STATUS_SUCCESS);
        EXPECT_EQ(cairo_image_surface_get_width(loaded), 400);
        EXPECT_EQ(cairo_image_surface_get_height(loaded), 600);
        const unsigned char* const data = cairo_image_surface_get_data(loaded);
        const int stride = cairo_image_surface_get_stride(loaded);
        bool has_nonwhite = false;
        for (int y = 0; y < 600 && !has_nonwhite; ++y)
        {
            const auto* const row = reinterpret_cast<const std::uint32_t*>(data + y * stride);
            for (int x = 0; x < 400; ++x)
            {
                if (row[x] != 0xFFFFFFFFU)
                {
                    has_nonwhite = true;
                    break;
                }
            }
        }
        EXPECT_TRUE(has_nonwhite);
        cairo_surface_destroy(loaded);

        std::filesystem::remove_all(tmp_dir, ec);
    }
} // namespace natui::tests
