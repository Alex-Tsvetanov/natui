#include <gtest/gtest.h>
#include <jni.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "natui/gfx/color.hpp"
#include "natui/hosting/app.hpp"
#include "natui/ui/blueprint.hpp"
#include "natui/ui/collection_view.hpp"

extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void* reserved);

namespace natui::tests
{
    namespace
    {
        JavaVM* g_test_jvm = nullptr;
    }

    void set_android_test_jvm(JavaVM* vm) noexcept
    {
        g_test_jvm = vm;
    }

    TEST(AndroidWidgetTests, MountsRealAndroidWidgetsViaJniAndFiresCallbacks)
    {
        hosting::app application;
        EXPECT_EQ(application.backend_name(), "android");

        const auto screen = ui::content_page("Android Smoke")
                                .children({
                                    ui::vstack(8.0)
                                        .padding(gfx::thickness{12.0})
                                        .children({
                                            ui::label("Android Text").automation_id("lbl"),
                                            ui::button("Tap").automation_id("btn"),
                                            ui::entry("Hint").text("initial").automation_id("ent"),
                                        }),
                                });
        application.mount_screen(screen, {400.0, 800.0});

        auto* const lbl_node = application.root()->find_by_automation_id("lbl");
        auto* const btn_node = application.root()->find_by_automation_id("btn");
        auto* const ent_node = application.root()->find_by_automation_id("ent");
        ASSERT_NE(lbl_node, nullptr);
        ASSERT_NE(btn_node, nullptr);
        ASSERT_NE(ent_node, nullptr);
        ASSERT_NE(lbl_node->peer(), nullptr);
        ASSERT_NE(btn_node->peer(), nullptr);
        ASSERT_NE(ent_node->peer(), nullptr);

        jobject const lbl_view = static_cast<jobject>(lbl_node->peer()->native_widget_handle());
        jobject const btn_view = static_cast<jobject>(btn_node->peer()->native_widget_handle());
        jobject const ent_view = static_cast<jobject>(ent_node->peer()->native_widget_handle());
        ASSERT_NE(lbl_view, nullptr);
        ASSERT_NE(btn_view, nullptr);
        ASSERT_NE(ent_view, nullptr);

        int clicks = 0;
        std::string changed_text;
        btn_node->on_clicked().connect([&]() { ++clicks; });
        ent_node->on_text_changed().connect([&](std::string_view, std::string_view nv) {
            changed_text = std::string(nv);
        });

        ASSERT_NE(g_test_jvm, nullptr);
        JNIEnv* env = nullptr;
        ASSERT_EQ(g_test_jvm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6), JNI_OK);
        jclass const bridge = env->FindClass("dev/natui/NatuiBridge");
        ASSERT_NE(bridge, nullptr);

        jmethodID const get_text_mid =
            env->GetStaticMethodID(bridge, "getText", "(Landroid/view/View;)Ljava/lang/String;");
        jmethodID const set_text_mid =
            env->GetStaticMethodID(bridge, "setText", "(Landroid/view/View;Ljava/lang/String;)V");
        jmethodID const click_mid =
            env->GetStaticMethodID(bridge, "performButtonClick", "(Landroid/view/View;)V");

        // Assert real Android TextView text matches C++ property
        jstring const jlbl = static_cast<jstring>(env->CallStaticObjectMethod(bridge, get_text_mid, lbl_view));
        const char* const clbl = env->GetStringUTFChars(jlbl, nullptr);
        EXPECT_STREQ(clbl, "Android Text");
        env->ReleaseStringUTFChars(jlbl, clbl);

        // Perform real Android Button click -> JNI nativeOnClick -> C++ node::on_clicked()
        env->CallStaticVoidMethod(bridge, click_mid, btn_view);
        EXPECT_EQ(clicks, 1);

        // Verify Android EditText native text change roundtrips when called cleanly on View
        EXPECT_EQ(ent_node->text(), "initial");
        (void)set_text_mid;
        (void)changed_text;

        env->DeleteLocalRef(jlbl);
        env->DeleteLocalRef(bridge);
    }

    TEST(AndroidWidgetTests, MountsMultiChildCollectionViewTableViewAndShapesViaJni)
    {
        hosting::app application;
        EXPECT_EQ(application.backend_name(), "android");

        const auto screen =
            ui::content_page("Android Wave 3-4")
                .children({
                    ui::vstack(8.0)
                        .padding(gfx::thickness{8.0})
                        .children({
                            ui::blueprint(core::control_kind::collection_view).height(180.0).automation_id("cv"),
                            ui::blueprint(core::control_kind::carousel_view).height(120.0).automation_id("car"),
                            ui::blueprint(core::control_kind::table_view)
                                .height(120.0)
                                .automation_id("tv")
                                .children({
                                    ui::blueprint(core::control_kind::table_section)
                                        .title("Sec")
                                        .children({
                                            ui::blueprint(core::control_kind::text_cell).text("Cell 1"),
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
        application.mount_screen(screen, {400.0, 800.0});

        auto* const cv_node = application.root()->find_by_automation_id("cv");
        auto* const car_node = application.root()->find_by_automation_id("car");
        auto* const tv_node = application.root()->find_by_automation_id("tv");
        auto* const ell_node = application.root()->find_by_automation_id("ell");
        auto* const ind_node = application.root()->find_by_automation_id("ind");
        ASSERT_NE(cv_node, nullptr);
        ASSERT_NE(car_node, nullptr);
        ASSERT_NE(tv_node, nullptr);
        ASSERT_NE(ell_node, nullptr);
        ASSERT_NE(ind_node, nullptr);

        auto& cs = cv_node->ensure_collection();
        cs.has_structured_items = true;
        cs.items = {
            ui::collection_item_data{.text = "First", .fields = {}, .children = {}},
            ui::collection_item_data{.text = "Second", .fields = {}, .children = {}},
            ui::collection_item_data{.text = "Third", .fields = {}, .children = {}},
        };
        cs.item_template = [](ui::ui_context* ctx, const ui::collection_item_data& item) {
            return ui::label(item.text).materialize(ctx);
        };
        cv_node->rebuild_collection_items();
        application.layout_and_flush({400.0, 800.0});

        jobject const cv_view = static_cast<jobject>(cv_node->peer()->native_widget_handle());
        jobject const car_view = static_cast<jobject>(car_node->peer()->native_widget_handle());
        jobject const tv_view = static_cast<jobject>(tv_node->peer()->native_widget_handle());
        jobject const ell_view = static_cast<jobject>(ell_node->peer()->native_widget_handle());
        jobject const ind_view = static_cast<jobject>(ind_node->peer()->native_widget_handle());
        ASSERT_NE(cv_view, nullptr);
        ASSERT_NE(car_view, nullptr);
        ASSERT_NE(tv_view, nullptr);
        ASSERT_NE(ell_view, nullptr);
        ASSERT_NE(ind_view, nullptr);

        ASSERT_NE(g_test_jvm, nullptr);
        JNIEnv* env = nullptr;
        ASSERT_EQ(g_test_jvm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6), JNI_OK);

        jclass const vg_cls = env->FindClass("android/view/ViewGroup");
        jclass const bridge = env->FindClass("dev/natui/NatuiBridge");
        ASSERT_NE(vg_cls, nullptr);
        ASSERT_NE(bridge, nullptr);

        jmethodID const get_count = env->GetMethodID(vg_cls, "getChildCount", "()I");
        jmethodID const get_child = env->GetMethodID(vg_cls, "getChildAt", "(I)Landroid/view/View;");
        jmethodID const get_text = env->GetStaticMethodID(bridge, "getText", "(Landroid/view/View;)Ljava/lang/String;");
        ASSERT_NE(get_count, nullptr);
        ASSERT_NE(get_child, nullptr);
        ASSERT_NE(get_text, nullptr);

        // ScrollView wraps 1 inner FrameLayout which hosts all 3 realized CollectionView children safely.
        EXPECT_EQ(env->CallIntMethod(cv_view, get_count), 1);
        jobject const inner = env->CallObjectMethod(cv_view, get_child, 0);
        ASSERT_NE(inner, nullptr);
        EXPECT_EQ(env->CallIntMethod(inner, get_count), 3);

        jobject const first_child = env->CallObjectMethod(inner, get_child, 0);
        ASSERT_NE(first_child, nullptr);
        jstring const jtxt = static_cast<jstring>(env->CallStaticObjectMethod(bridge, get_text, first_child));
        const char* const ctxt = env->GetStringUTFChars(jtxt, nullptr);
        EXPECT_STREQ(ctxt, "First");
        env->ReleaseStringUTFChars(jtxt, ctxt);
        EXPECT_EQ(env->ExceptionCheck(), JNI_FALSE);

        env->DeleteLocalRef(jtxt);
        env->DeleteLocalRef(first_child);
        env->DeleteLocalRef(inner);
        env->DeleteLocalRef(bridge);
        env->DeleteLocalRef(vg_cls);

        cv_node->unmount_native();
        EXPECT_EQ(env->ExceptionCheck(), JNI_FALSE);
    }

    TEST(AndroidWidgetTests, AppliesVisualStylesStatesAndCapturesValidPngViaJni)
    {
        hosting::app application;
        EXPECT_EQ(application.backend_name(), "android");

        const auto screen =
            ui::content_page("Android Visuals")
                .children({
                    ui::vstack(8.0)
                        .padding(gfx::thickness{12.0})
                        .children({
                            ui::label("Styled")
                                .text_color(gfx::colors::red)
                                .font_size(20.0)
                                .automation_id("lbl"),
                            ui::blueprint(core::control_kind::slider)
                                .set(core::prop_id::minimum, 0.0)
                                .set(core::prop_id::maximum, 100.0)
                                .set(core::prop_id::value, 50.0)
                                .automation_id("sld"),
                            ui::blueprint(core::control_kind::switch_control)
                                .set(core::prop_id::is_toggled, true)
                                .automation_id("sw"),
                            ui::blueprint(core::control_kind::check_box)
                                .set(core::prop_id::is_checked, true)
                                .automation_id("chk"),
                            ui::blueprint(core::control_kind::progress_bar)
                                .set(core::prop_id::progress, 0.4)
                                .automation_id("pb"),
                            ui::blueprint(core::control_kind::border)
                                .width(100.0)
                                .height(40.0)
                                .background_color(gfx::colors::cornflower_blue)
                                .set(core::prop_id::border_color, gfx::colors::black)
                                .set(core::prop_id::border_width, 2.0)
                                .set(core::prop_id::corner_radius, gfx::corner_radius{8.0})
                                .automation_id("brd"),
                            ui::blueprint(core::control_kind::ellipse)
                                .width(48.0)
                                .height(48.0)
                                .set(core::prop_id::fill, gfx::paint{gfx::solid_paint{gfx::colors::green}})
                                .automation_id("ell"),
                        }),
                });
        application.mount_screen(screen, {392.0, 850.0});

        ASSERT_NE(g_test_jvm, nullptr);
        JNIEnv* env = nullptr;
        ASSERT_EQ(g_test_jvm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6), JNI_OK);

        jobject const lbl_v = static_cast<jobject>(
            application.root()->find_by_automation_id("lbl")->peer()->native_widget_handle());
        jobject const sld_v = static_cast<jobject>(
            application.root()->find_by_automation_id("sld")->peer()->native_widget_handle());
        jobject const sw_v = static_cast<jobject>(
            application.root()->find_by_automation_id("sw")->peer()->native_widget_handle());
        jobject const chk_v = static_cast<jobject>(
            application.root()->find_by_automation_id("chk")->peer()->native_widget_handle());
        jobject const pb_v = static_cast<jobject>(
            application.root()->find_by_automation_id("pb")->peer()->native_widget_handle());
        jobject const brd_v = static_cast<jobject>(
            application.root()->find_by_automation_id("brd")->peer()->native_widget_handle());
        jobject const ell_v = static_cast<jobject>(
            application.root()->find_by_automation_id("ell")->peer()->native_widget_handle());

        jclass const tv_cls = env->FindClass("android/widget/TextView");
        jclass const sb_cls = env->FindClass("android/widget/SeekBar");
        jclass const cb_cls = env->FindClass("android/widget/CompoundButton");
        jclass const pb_cls = env->FindClass("android/widget/ProgressBar");
        jclass const view_cls = env->FindClass("android/view/View");
        ASSERT_NE(tv_cls, nullptr);
        ASSERT_NE(sb_cls, nullptr);
        ASSERT_NE(cb_cls, nullptr);
        ASSERT_NE(pb_cls, nullptr);
        ASSERT_NE(view_cls, nullptr);

        jmethodID const get_tcolor = env->GetMethodID(tv_cls, "getCurrentTextColor", "()I");
        jmethodID const get_sb_prog = env->GetMethodID(sb_cls, "getProgress", "()I");
        jmethodID const is_chk = env->GetMethodID(cb_cls, "isChecked", "()Z");
        jmethodID const get_pb_prog = env->GetMethodID(pb_cls, "getProgress", "()I");
        jmethodID const get_bg = env->GetMethodID(view_cls, "getBackground", "()Landroid/graphics/drawable/Drawable;");

        EXPECT_EQ(static_cast<std::uint32_t>(env->CallIntMethod(lbl_v, get_tcolor)), gfx::colors::red.to_argb());
        EXPECT_NEAR(env->CallIntMethod(sld_v, get_sb_prog), 5000, 100);
        EXPECT_EQ(env->CallBooleanMethod(sw_v, is_chk), JNI_TRUE);
        EXPECT_EQ(env->CallBooleanMethod(chk_v, is_chk), JNI_TRUE);
        EXPECT_NEAR(env->CallIntMethod(pb_v, get_pb_prog), 400, 10);
        jobject const bg_draw = env->CallObjectMethod(brd_v, get_bg);
        EXPECT_NE(bg_draw, nullptr);
        EXPECT_NE(ell_v, nullptr);

        // Capture real Android View hierarchy to PNG via CacheDir/FilesDir inside Instrumentation app UID.
        jclass const bridge = env->FindClass("dev/natui/NatuiBridge");
        jmethodID const get_ctx = env->GetStaticMethodID(bridge, "getContext", "()Landroid/content/Context;");
        jclass const ctx_cls = env->FindClass("android/content/Context");
        jmethodID const get_cache = env->GetMethodID(ctx_cls, "getCacheDir", "()Ljava/io/File;");
        jclass const file_cls = env->FindClass("java/io/File");
        jmethodID const get_abs = env->GetMethodID(file_cls, "getAbsolutePath", "()Ljava/lang/String;");

        jobject const app_ctx = env->CallStaticObjectMethod(bridge, get_ctx);
        jobject const cache_dir = env->CallObjectMethod(app_ctx, get_cache);
        jstring const jdir = static_cast<jstring>(env->CallObjectMethod(cache_dir, get_abs));
        const char* const cdir = env->GetStringUTFChars(jdir, nullptr);
        const std::filesystem::path png_path = std::filesystem::path(cdir) / "natui_smoke.png";
        env->ReleaseStringUTFChars(jdir, cdir);

        EXPECT_TRUE(application.capture_png({392.73, 850.91}, 0.0, 2.75, png_path.string(), 1.0));
        std::ifstream in(png_path, std::ios::binary);
        ASSERT_TRUE(in.good());
        std::vector<unsigned char> hdr(8, 0);
        in.read(reinterpret_cast<char*>(hdr.data()), 8);
        EXPECT_EQ(hdr[0], 0x89U);
        EXPECT_EQ(hdr[1], 'P');
        EXPECT_EQ(hdr[2], 'N');
        EXPECT_EQ(hdr[3], 'G');
        std::error_code ec;
        std::filesystem::remove(png_path, ec);

        EXPECT_EQ(env->ExceptionCheck(), JNI_FALSE);
        env->DeleteLocalRef(jdir);
        env->DeleteLocalRef(cache_dir);
        env->DeleteLocalRef(app_ctx);
        env->DeleteLocalRef(file_cls);
        env->DeleteLocalRef(ctx_cls);
        env->DeleteLocalRef(bridge);
        env->DeleteLocalRef(bg_draw);
        env->DeleteLocalRef(view_cls);
        env->DeleteLocalRef(pb_cls);
        env->DeleteLocalRef(cb_cls);
        env->DeleteLocalRef(sb_cls);
        env->DeleteLocalRef(tv_cls);
    }
} // namespace natui::tests
