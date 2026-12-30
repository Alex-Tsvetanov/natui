#include <gtest/gtest.h>

#import <QuartzCore/QuartzCore.h>
#import <UIKit/UIKit.h>
#import <WebKit/WebKit.h>

#include <cmath>
#include <memory>
#include <string>

#include "natui/gfx/color.hpp"
#include "natui/hosting/app.hpp"
#include "natui/ui/blueprint.hpp"
#include "natui/ui/collection_view.hpp"

namespace natui::tests
{
    TEST(AppleUiKitTests, MountsRealUiKitWidgetsFiresEventsAndDetachesSafely)
    {
        hosting::app application;
        EXPECT_EQ(application.backend_name(), "apple_uikit");

        const auto screen = ui::content_page("UIKit Smoke")
                                .children({
                                    ui::vstack(10.0)
                                        .padding(gfx::thickness{16.0})
                                        .children({
                                            ui::label("Initial Label").automation_id("lbl"),
                                            ui::button("Tap Me").automation_id("btn"),
                                            ui::entry("Placeholder").text("abc").automation_id("ent"),
                                        }),
                                });

        application.mount_screen(screen, {390.0, 844.0});

        auto* const lbl_node = application.root()->find_by_automation_id("lbl");
        auto* const btn_node = application.root()->find_by_automation_id("btn");
        auto* const ent_node = application.root()->find_by_automation_id("ent");
        ASSERT_NE(lbl_node, nullptr);
        ASSERT_NE(btn_node, nullptr);
        ASSERT_NE(ent_node, nullptr);
        ASSERT_NE(lbl_node->peer(), nullptr);
        ASSERT_NE(btn_node->peer(), nullptr);
        ASSERT_NE(ent_node->peer(), nullptr);

        UIView* const lbl_raw = (__bridge UIView*)lbl_node->peer()->native_widget_handle();
        UIView* const btn_raw = (__bridge UIView*)btn_node->peer()->native_widget_handle();
        UIView* const ent_raw = (__bridge UIView*)ent_node->peer()->native_widget_handle();
        ASSERT_TRUE([lbl_raw isKindOfClass:[UILabel class]]);
        ASSERT_TRUE([btn_raw isKindOfClass:[UIButton class]]);
        ASSERT_TRUE([ent_raw isKindOfClass:[UITextField class]]);

        UILabel* const ui_lbl = static_cast<UILabel*>(lbl_raw);
        UIButton* const ui_btn = static_cast<UIButton*>(btn_raw);
        UITextField* const ui_tf = static_cast<UITextField*>(ent_raw);

        EXPECT_STREQ([ui_lbl.text UTF8String], "Initial Label");
        EXPECT_STREQ([[ui_btn titleForState:UIControlStateNormal] UTF8String], "Tap Me");
        EXPECT_STREQ([ui_tf.text UTF8String], "abc");
        EXPECT_GT(ui_btn.frame.origin.y, ui_lbl.frame.origin.y);
        EXPECT_GT(ui_tf.frame.size.width, 100.0);

        int clicks = 0;
        lbl_node->set_prop(core::prop_id::text, std::string("Updated Label"));
        application.layout_and_flush({390.0, 844.0});
        EXPECT_STREQ([ui_lbl.text UTF8String], "Updated Label");

        btn_node->on_clicked().connect([&]() { ++clicks; });

        ASSERT_EQ(ui_btn.allTargets.count, 1U);
        id const attached_target = ui_btn.allTargets.anyObject;
        ASSERT_NE(attached_target, nil);
        NSArray<NSString*>* const actions =
            [ui_btn actionsForTarget:attached_target forControlEvent:UIControlEventTouchUpInside];
        ASSERT_EQ(actions.count, 1U);

        // In CLI test hosts without UIApplicationMain, [UIControl sendActionsForControlEvents:] no-ops because
        // [UIApplication sharedApplication] is nil; invoke the registered UIButton target-action directly when nil.
        if ([UIApplication sharedApplication] != nil)
        {
            [ui_btn sendActionsForControlEvents:UIControlEventTouchUpInside];
        }
        else
        {
            const SEL sel = NSSelectorFromString(actions.firstObject);
            using msg_fn = void (*)(id, SEL, id);
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
            auto const fn = reinterpret_cast<msg_fn>([attached_target methodForSelector:sel]);
            fn(attached_target, sel, ui_btn);
        }
        EXPECT_EQ(clicks, 1);

        // Two-phase detach must remove UIButton targets cleanly AND render any stale target delivery a safe no-op.
        const SEL stale_sel = NSSelectorFromString(actions.firstObject);
        btn_node->unmount_native();
        EXPECT_EQ(ui_btn.allTargets.count, 0U);
        using msg_fn = void (*)(id, SEL, id);
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
        auto const stale_fn = reinterpret_cast<msg_fn>([attached_target methodForSelector:stale_sel]);
        stale_fn(attached_target, stale_sel, ui_btn);
        EXPECT_EQ(clicks, 1);
    }

    TEST(AppleUiKitTests, ToggleValueAndActivityControlsMirrorRealUiKitState)
    {
        hosting::app application;
        const auto screen =
            ui::content_page("Value Controls")
                .children({
                    ui::vstack(8.0)
                        .padding(gfx::thickness{12.0})
                        .children({
                            ui::blueprint(core::control_kind::switch_control)
                                .set(core::prop_id::is_toggled, true)
                                .automation_id("sw"),
                            ui::blueprint(core::control_kind::check_box)
                                .set(core::prop_id::is_checked, true)
                                .automation_id("chk"),
                            ui::blueprint(core::control_kind::radio_button)
                                .set(core::prop_id::content_text, std::string("Choice A"))
                                .set(core::prop_id::is_checked, true)
                                .automation_id("rb"),
                            ui::blueprint(core::control_kind::slider)
                                .set(core::prop_id::minimum, 10.0)
                                .set(core::prop_id::maximum, 50.0)
                                .set(core::prop_id::value, 25.0)
                                .automation_id("sld"),
                            ui::blueprint(core::control_kind::stepper)
                                .set(core::prop_id::minimum, 0.0)
                                .set(core::prop_id::maximum, 10.0)
                                .set(core::prop_id::increment, 2.0)
                                .set(core::prop_id::value, 4.0)
                                .automation_id("stp"),
                            ui::blueprint(core::control_kind::progress_bar)
                                .set(core::prop_id::progress, 0.6)
                                .automation_id("pb"),
                            ui::blueprint(core::control_kind::activity_indicator)
                                .set(core::prop_id::is_running, true)
                                .automation_id("ai"),
                        }),
                });
        application.mount_screen(screen, {390.0, 844.0});

        auto* const sw_node = application.root()->find_by_automation_id("sw");
        auto* const chk_node = application.root()->find_by_automation_id("chk");
        auto* const rb_node = application.root()->find_by_automation_id("rb");
        auto* const sld_node = application.root()->find_by_automation_id("sld");
        auto* const stp_node = application.root()->find_by_automation_id("stp");
        auto* const pb_node = application.root()->find_by_automation_id("pb");
        auto* const ai_node = application.root()->find_by_automation_id("ai");
        ASSERT_NE(sw_node, nullptr);
        ASSERT_NE(chk_node, nullptr);
        ASSERT_NE(rb_node, nullptr);
        ASSERT_NE(sld_node, nullptr);
        ASSERT_NE(stp_node, nullptr);
        ASSERT_NE(pb_node, nullptr);
        ASSERT_NE(ai_node, nullptr);

        UIView* const sw_raw = (__bridge UIView*)sw_node->peer()->native_widget_handle();
        UIView* const sld_raw = (__bridge UIView*)sld_node->peer()->native_widget_handle();
        UIView* const stp_raw = (__bridge UIView*)stp_node->peer()->native_widget_handle();
        UIView* const pb_raw = (__bridge UIView*)pb_node->peer()->native_widget_handle();
        UIView* const ai_raw = (__bridge UIView*)ai_node->peer()->native_widget_handle();
        UIControl* const chk_ctrl = (__bridge UIControl*)chk_node->peer()->native_widget_handle();
        UIControl* const rb_ctrl = (__bridge UIControl*)rb_node->peer()->native_widget_handle();

        UIView* const stp_inner =
            [stp_raw isKindOfClass:[UIStepper class]] ? stp_raw : stp_raw.subviews.firstObject;
        ASSERT_TRUE([sw_raw isKindOfClass:[UISwitch class]]);
        ASSERT_TRUE([sld_raw isKindOfClass:[UISlider class]]);
        ASSERT_TRUE([stp_inner isKindOfClass:[UIStepper class]]);
        ASSERT_TRUE([pb_raw isKindOfClass:[UIProgressView class]]);
        ASSERT_TRUE([ai_raw isKindOfClass:[UIActivityIndicatorView class]]);
        ASSERT_TRUE([chk_ctrl isKindOfClass:[UIControl class]]);
        ASSERT_TRUE([rb_ctrl isKindOfClass:[UIControl class]]);

        UISwitch* const ui_sw = static_cast<UISwitch*>(sw_raw);
        UISlider* const ui_sld = static_cast<UISlider*>(sld_raw);
        UIStepper* const ui_stp = static_cast<UIStepper*>(stp_inner);
        UIProgressView* const ui_pb = static_cast<UIProgressView*>(pb_raw);
        UIActivityIndicatorView* const ui_ai = static_cast<UIActivityIndicatorView*>(ai_raw);

        EXPECT_TRUE(ui_sw.on);
        EXPECT_FLOAT_EQ(ui_sld.minimumValue, 10.0F);
        EXPECT_FLOAT_EQ(ui_sld.maximumValue, 50.0F);
        EXPECT_FLOAT_EQ(ui_sld.value, 25.0F);
        EXPECT_NE([ui_sld thumbImageForState:UIControlStateNormal], nil);
        EXPECT_DOUBLE_EQ(ui_stp.stepValue, 2.0);
        EXPECT_DOUBLE_EQ(ui_stp.value, 4.0);
        EXPECT_NEAR(ui_pb.progress, 0.6, 0.01);
        EXPECT_TRUE(ui_ai.isAnimating);

        // Mutate live properties -> flush -> verify real UIKit state updates
        sw_node->set_prop(core::prop_id::is_toggled, false);
        sld_node->set_prop(core::prop_id::value, 45.0);
        pb_node->set_prop(core::prop_id::progress, 0.25);
        ai_node->set_prop(core::prop_id::is_running, false);
        application.layout_and_flush({390.0, 844.0});

        EXPECT_FALSE(ui_sw.on);
        EXPECT_FLOAT_EQ(ui_sld.value, 45.0F);
        EXPECT_NEAR(ui_pb.progress, 0.25, 0.01);
        EXPECT_FALSE(ui_ai.isAnimating);
    }

    TEST(AppleUiKitTests, TextInputFormattedSpansAndPasswordModeApplyToUiKit)
    {
        hosting::app application;
        core::formatted_text_spans spans{
            core::text_span{.text = "Bold ", .font_attrs = core::font_attributes::bold},
            core::text_span{.text = "Red", .text_color = gfx::colors::red},
        };
        const auto screen = ui::content_page("Text Page")
                                .children({
                                    ui::vstack(8.0).children({
                                        ui::label()
                                            .set(core::prop_id::formatted_text, spans)
                                            .automation_id("fmt"),
                                        ui::entry("Secret")
                                            .set(core::prop_id::is_password, true)
                                            .text("pw123")
                                            .automation_id("pw"),
                                        ui::blueprint(core::control_kind::editor)
                                            .text("Multi\nline")
                                            .automation_id("ed"),
                                        ui::blueprint(core::control_kind::search_bar)
                                            .placeholder("Find...")
                                            .text("query")
                                            .automation_id("sb"),
                                    }),
                                });
        application.mount_screen(screen, {390.0, 844.0});

        UILabel* const fmt_lbl =
            (__bridge UILabel*)application.root()->find_by_automation_id("fmt")->peer()->native_widget_handle();
        UITextField* const pw_tf =
            (__bridge UITextField*)application.root()->find_by_automation_id("pw")->peer()->native_widget_handle();
        UITextView* const ed_tv =
            (__bridge UITextView*)application.root()->find_by_automation_id("ed")->peer()->native_widget_handle();
        UISearchBar* const sb =
            (__bridge UISearchBar*)application.root()->find_by_automation_id("sb")->peer()->native_widget_handle();

        ASSERT_TRUE([fmt_lbl isKindOfClass:[UILabel class]]);
        ASSERT_TRUE([pw_tf isKindOfClass:[UITextField class]]);
        ASSERT_TRUE([ed_tv isKindOfClass:[UITextView class]]);
        ASSERT_TRUE([sb isKindOfClass:[UISearchBar class]]);

        EXPECT_STREQ([[fmt_lbl.attributedText string] UTF8String], "Bold Red");
        EXPECT_TRUE(pw_tf.secureTextEntry);
        EXPECT_STREQ([pw_tf.text UTF8String], "pw123");
        EXPECT_STREQ([ed_tv.text UTF8String], "Multi\nline");
        EXPECT_STREQ([sb.text UTF8String], "query");
        EXPECT_STREQ([sb.placeholder UTF8String], "Find...");
    }

    TEST(AppleUiKitTests, ShapesClipMasksBordersAndTransformsRenderToCalayer)
    {
        auto clip_spec = std::make_shared<core::geometry_spec>();
        clip_spec->kind = core::geometry_kind::ellipse;
        clip_spec->center = {50.0, 50.0};
        clip_spec->radius_x = 40.0;
        clip_spec->radius_y = 40.0;

        hosting::app application;
        const auto screen =
            ui::content_page("Shapes")
                .children({
                    ui::vstack(8.0).children({
                        ui::blueprint(core::control_kind::border)
                            .width(120.0)
                            .height(60.0)
                            .set(core::prop_id::corner_radius, gfx::corner_radius{12.0})
                            .set(core::prop_id::stroke_thickness, 3.0)
                            .set(core::prop_id::opacity, 0.75)
                            .set(core::prop_id::rotation, 45.0)
                            .set(core::prop_id::clip, core::geometry_ref{clip_spec})
                            .automation_id("brd"),
                        ui::blueprint(core::control_kind::ellipse).width(80.0).height(80.0).automation_id("ell"),
                        ui::blueprint(core::control_kind::path_shape)
                            .set(core::prop_id::path_data, std::string("M0 0 L40 0 L20 40 Z"))
                            .width(40.0)
                            .height(40.0)
                            .automation_id("pth"),
                    }),
                });
        application.mount_screen(screen, {390.0, 844.0});

        auto* const brd_node = application.root()->find_by_automation_id("brd");
        UIView* const brd_view = (__bridge UIView*)brd_node->peer()->native_widget_handle();
        UIView* const ell_view =
            (__bridge UIView*)application.root()->find_by_automation_id("ell")->peer()->native_widget_handle();
        UIView* const pth_view =
            (__bridge UIView*)application.root()->find_by_automation_id("pth")->peer()->native_widget_handle();

        ASSERT_NE(brd_view, nullptr);
        ASSERT_NE(ell_view, nullptr);
        ASSERT_NE(pth_view, nullptr);
        EXPECT_NEAR(brd_view.alpha, 0.75, 0.01);
        EXPECT_FALSE(CGAffineTransformIsIdentity(brd_view.transform));
        EXPECT_NE(brd_view.layer.mask, nil);
        EXPECT_GT(ell_view.frame.size.width, 79.0);
        EXPECT_GT(pth_view.frame.size.height, 39.0);

        // Clearing clip removes mask layer cleanly.
        brd_node->set_prop(core::prop_id::clip, core::geometry_ref{});
        application.layout_and_flush({390.0, 844.0});
        EXPECT_EQ(brd_view.layer.mask, nil);
    }

    TEST(AppleUiKitTests, CollectionCarouselTableEmptyViewAndWebViewUrlSafety)
    {
        hosting::app application;
        const auto screen =
            ui::content_page("Collections & Containers")
                .children({
                    ui::vstack(8.0).children({
                        ui::blueprint(core::control_kind::collection_view)
                            .height(160.0)
                            .set(core::prop_id::empty_view_text, std::string("Nothing here"))
                            .automation_id("cv"),
                        ui::blueprint(core::control_kind::carousel_view).height(100.0).automation_id("car"),
                        ui::blueprint(core::control_kind::table_view)
                            .height(120.0)
                            .automation_id("tv")
                            .children({
                                ui::blueprint(core::control_kind::table_section)
                                    .title("Group 1")
                                    .children({
                                        ui::blueprint(core::control_kind::text_cell).text("Row A"),
                                        ui::blueprint(core::control_kind::switch_cell)
                                            .set(core::prop_id::is_on, true),
                                    }),
                            }),
                        ui::blueprint(core::control_kind::indicator_view)
                            .set(core::prop_id::count_prop, 4)
                            .set(core::prop_id::position, 2)
                            .automation_id("ind"),
                        ui::blueprint(core::control_kind::web_view)
                            .width(200.0)
                            .height(80.0)
                            .automation_id("wv"),
                        ui::blueprint(core::control_kind::hybrid_web_view)
                            .width(200.0)
                            .height(80.0)
                            .automation_id("hwv"),
                    }),
                });
        application.mount_screen(screen, {390.0, 844.0});

        auto* const cv_node = application.root()->find_by_automation_id("cv");
        ASSERT_NE(cv_node, nullptr);
        cv_node->rebuild_collection_items();
        application.layout_and_flush({390.0, 844.0});

        auto count_label_subviews = [](UIScrollView* sv) -> NSUInteger {
            NSUInteger n = 0;
            for (UIView* sub in sv.subviews)
            {
                if ([sub isKindOfClass:[UILabel class]])
                {
                    ++n;
                }
            }
            return n;
        };

        UIScrollView* const cv_sv = (__bridge UIScrollView*)cv_node->peer()->native_widget_handle();
        ASSERT_TRUE([cv_sv isKindOfClass:[UIScrollView class]]);
        EXPECT_EQ(count_label_subviews(cv_sv), 1U); // EmptyView child (ignoring UIScrollView internal scrollbars)

        // Now populate real items via DataTemplate and verify live subview swap on UIKit.
        auto& cs = cv_node->ensure_collection();
        cs.has_structured_items = true;
        cs.items = {
            ui::collection_item_data{.text = "Item 1", .fields = {}, .children = {}},
            ui::collection_item_data{.text = "Item 2", .fields = {}, .children = {}},
            ui::collection_item_data{.text = "Item 3", .fields = {}, .children = {}},
        };
        cs.item_template = [](ui::ui_context* ctx, const ui::collection_item_data& it) {
            return ui::label(it.text).materialize(ctx);
        };
        cv_node->rebuild_collection_items();
        application.layout_and_flush({390.0, 844.0});

        EXPECT_EQ(count_label_subviews(cv_sv), 3U);
        ASSERT_TRUE([cv_sv.subviews.firstObject isKindOfClass:[UILabel class]]);
        EXPECT_STREQ([static_cast<UILabel*>(cv_sv.subviews.firstObject).text UTF8String], "Item 1");

        // TableView mounts real section/cell subviews cleanly.
        UIScrollView* const tv_sv =
            (__bridge UIScrollView*)application.root()->find_by_automation_id("tv")->peer()->native_widget_handle();
        ASSERT_TRUE([tv_sv isKindOfClass:[UIScrollView class]]);
        EXPECT_GE(tv_sv.subviews.count, 1U);

        // WebView rejects javascript: URL schemes without crashing and accepts https:// cleanly.
        auto* const wv_node = application.root()->find_by_automation_id("wv");
        ASSERT_NE(wv_node, nullptr);
        auto* const wv = (__bridge WKWebView*)wv_node->peer()->native_widget_handle();
        ASSERT_TRUE([wv isKindOfClass:[WKWebView class]]);
        EXPECT_NE(wv.navigationDelegate, nil);

        wv_node->set_prop(core::prop_id::source,
                          core::image_source_spec{.source = "javascript:alert(1)"});
        application.layout_and_flush({390.0, 844.0});
        EXPECT_EQ(wv.URL, nil);

        wv_node->set_prop(core::prop_id::source,
                          core::image_source_spec{.source = "https://example.com/"});
        application.layout_and_flush({390.0, 844.0});
        EXPECT_NE(wv_node->peer()->native_widget_handle(), nullptr);

        // HybridWebView enforces local origin confinement and ignores external source URLs.
        auto* const hwv_node = application.root()->find_by_automation_id("hwv");
        ASSERT_NE(hwv_node, nullptr);
        auto* const hwv = (__bridge WKWebView*)hwv_node->peer()->native_widget_handle();
        ASSERT_TRUE([hwv isKindOfClass:[WKWebView class]]);
        EXPECT_NE(hwv.navigationDelegate, nil);
        hwv_node->set_prop(core::prop_id::source,
                           core::image_source_spec{.source = "https://example.com/"});
        application.layout_and_flush({390.0, 844.0});
        EXPECT_EQ(hwv.URL, nil);

        cv_node->unmount_native();
    }
} // namespace natui::tests
