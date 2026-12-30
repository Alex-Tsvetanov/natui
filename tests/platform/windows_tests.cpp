#include <gtest/gtest.h>

#ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#    define NOMINMAX
#endif
#include <windows.h>
#include <commctrl.h>
#include <objbase.h>
#include <wincodec.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "natui/hosting/app.hpp"
#include "natui/ui/blueprint.hpp"
#include "natui/ui/collection_view.hpp"

namespace natui::tests
{
    namespace
    {
        [[nodiscard]] std::wstring read_hwnd_text(HWND hwnd)
        {
            const int len = GetWindowTextLengthW(hwnd);
            std::wstring out(static_cast<std::size_t>(std::max(0, len)) + 1U, L'\0');
            const int copied = GetWindowTextW(hwnd, out.data(), static_cast<int>(out.size()));
            if (copied >= 0)
            {
                out.resize(static_cast<std::size_t>(copied));
            }
            return out;
        }

        [[nodiscard]] std::wstring read_hwnd_class(HWND hwnd)
        {
            wchar_t cls[128]{};
            const int n = GetClassNameW(hwnd, cls, 128);
            return n > 0 ? std::wstring(cls, static_cast<std::size_t>(n)) : std::wstring{};
        }

        template <class T>
        struct test_com_ptr
        {
            T* ptr{nullptr};
            ~test_com_ptr()
            {
                if (ptr != nullptr)
                {
                    ptr->Release();
                }
            }
            T** put()
            {
                if (ptr != nullptr)
                {
                    ptr->Release();
                    ptr = nullptr;
                }
                return &ptr;
            }
        };

        [[nodiscard]] bool write_solid_png_via_wic(const std::filesystem::path& path, UINT w, UINT h)
        {
            const HRESULT hr_co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            const bool uninit = (hr_co == S_OK || hr_co == S_FALSE);

            bool ok = false;
            {
                test_com_ptr<IWICImagingFactory> wic;
                test_com_ptr<IWICStream> stream;
                test_com_ptr<IWICBitmapEncoder> encoder;
                test_com_ptr<IWICBitmapFrameEncode> frame;
                if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                               __uuidof(IWICImagingFactory), reinterpret_cast<void**>(wic.put()))) &&
                    SUCCEEDED(wic.ptr->CreateStream(stream.put())) &&
                    SUCCEEDED(stream.ptr->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
                    SUCCEEDED(wic.ptr->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.put())) &&
                    SUCCEEDED(encoder.ptr->Initialize(stream.ptr, WICBitmapEncoderNoCache)) &&
                    SUCCEEDED(encoder.ptr->CreateNewFrame(frame.put(), nullptr)) &&
                    SUCCEEDED(frame.ptr->Initialize(nullptr)) && SUCCEEDED(frame.ptr->SetSize(w, h)))
                {
                    WICPixelFormatGUID pf = GUID_WICPixelFormat32bppBGRA;
                    if (SUCCEEDED(frame.ptr->SetPixelFormat(&pf)))
                    {
                        std::vector<std::uint8_t> pixels(static_cast<std::size_t>(w) * h * 4U, 0U);
                        for (std::size_t i = 0; i < pixels.size(); i += 4U)
                        {
                            pixels[i + 0U] = 220U; // B
                            pixels[i + 1U] = 100U; // G
                            pixels[i + 2U] = 40U;  // R
                            pixels[i + 3U] = 255U; // A
                        }
                        if (SUCCEEDED(frame.ptr->WritePixels(h, w * 4U, static_cast<UINT>(pixels.size()),
                                                             pixels.data())) &&
                            SUCCEEDED(frame.ptr->Commit()) && SUCCEEDED(encoder.ptr->Commit()))
                        {
                            ok = true;
                        }
                    }
                }
            }

            if (uninit)
            {
                CoUninitialize();
            }
            return ok;
        }
    } // namespace

    TEST(WindowsPlatformTests, MountsRealWin32WindowsFiresCommandSignalsAndDisconnectsCleanly)
    {
        hosting::app application;
        EXPECT_EQ(application.backend_name(), "windows_winui3");

        const auto screen = ui::content_page("Win32 Smoke")
                                .children({
                                    ui::vstack(8.0)
                                        .padding(gfx::thickness{12.0})
                                        .children({
                                            ui::label("Hello Win32").automation_id("lbl"),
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

        HWND lbl_h = static_cast<HWND>(lbl_node->peer()->native_widget_handle());
        HWND btn_h = static_cast<HWND>(btn_node->peer()->native_widget_handle());
        HWND ent_h = static_cast<HWND>(ent_node->peer()->native_widget_handle());
        ASSERT_NE(lbl_h, nullptr);
        ASSERT_NE(btn_h, nullptr);
        ASSERT_NE(ent_h, nullptr);
        EXPECT_NE(IsWindow(lbl_h), FALSE);
        EXPECT_NE(IsWindow(btn_h), FALSE);
        EXPECT_NE(IsWindow(ent_h), FALSE);

        EXPECT_EQ(read_hwnd_text(lbl_h), L"Hello Win32");
        EXPECT_EQ(read_hwnd_text(btn_h), L"Press");
        EXPECT_EQ(read_hwnd_text(ent_h), L"seed");

        int clicks = 0;
        btn_node->on_clicked().connect([&]() { ++clicks; });
        HWND btn_parent = GetParent(btn_h);
        ASSERT_NE(btn_parent, nullptr);
        SendMessageW(btn_parent, WM_COMMAND, MAKEWPARAM(0, BN_CLICKED), reinterpret_cast<LPARAM>(btn_h));
        EXPECT_EQ(clicks, 1);

        // Two-phase unmount destroys native HWND and ensures stale commands never fire.
        btn_node->unmount_native();
        EXPECT_EQ(IsWindow(btn_h), FALSE);
        SendMessageW(btn_parent, WM_COMMAND, MAKEWPARAM(0, BN_CLICKED), reinterpret_cast<LPARAM>(btn_h));
        EXPECT_EQ(clicks, 1);
    }

    TEST(WindowsPlatformTests, MountsWave2To4Win32ControlsAndWebViewSecurityGuard)
    {
        hosting::app application;

        core::image_source_spec ok_url;
        ok_url.source = "https://example.com";
        core::image_source_spec bad_url;
        bad_url.source = "javascript:alert(1)";

        const auto screen =
            ui::content_page("Win32 Controls")
                .children({
                    ui::vstack(6.0)
                        .children({
                            ui::blueprint(core::control_kind::slider)
                                .set(core::prop_id::minimum, 0.0)
                                .set(core::prop_id::maximum, 1.0)
                                .set(core::prop_id::value, 0.5)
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
                            ui::blueprint(core::control_kind::stepper)
                                .set(core::prop_id::minimum, 1.0)
                                .set(core::prop_id::maximum, 10.0)
                                .set(core::prop_id::value, 5.0)
                                .automation_id("stp"),
                            ui::blueprint(core::control_kind::picker)
                                .set(core::prop_id::items, core::string_list{"One", "Two", "Three"})
                                .set(core::prop_id::selected_index, std::int32_t{1})
                                .automation_id("pck"),
                            ui::entry("Secret")
                                .automation_id("pwd")
                                .text("hunter2")
                                .set(core::prop_id::is_password, true)
                                .set(core::prop_id::is_read_only, true),
                            ui::blueprint(core::control_kind::collection_view).height(160.0).automation_id("cv"),
                            ui::blueprint(core::control_kind::ellipse).width(40.0).height(40.0).automation_id("ell"),
                            ui::blueprint(core::control_kind::indicator_view)
                                .set(core::prop_id::count_prop, 3)
                                .automation_id("ind"),
                            ui::blueprint(core::control_kind::web_view)
                                .set(core::prop_id::source, ok_url)
                                .automation_id("web_ok"),
                            ui::blueprint(core::control_kind::web_view)
                                .set(core::prop_id::source, bad_url)
                                .automation_id("web_bad"),
                        }),
                });
        application.mount_screen(screen, {640.0, 960.0});

        auto* const cv_node = application.root()->find_by_automation_id("cv");
        ASSERT_NE(cv_node, nullptr);
        auto& cs = cv_node->ensure_collection();
        cs.has_structured_items = true;
        cs.items = {
            ui::collection_item_data{"Alpha", {}, {}},
            ui::collection_item_data{"Beta", {}, {}},
            ui::collection_item_data{"Gamma", {}, {}},
        };
        cs.item_template = [](ui::ui_context* ctx, const ui::collection_item_data& item) {
            return ui::label(item.text).materialize(ctx);
        };
        cv_node->rebuild_collection_items();
        application.layout_and_flush({640.0, 960.0});

        HWND sld_h = static_cast<HWND>(application.root()->find_by_automation_id("sld")->peer()->native_widget_handle());
        HWND sw_h = static_cast<HWND>(application.root()->find_by_automation_id("sw")->peer()->native_widget_handle());
        HWND chk_h = static_cast<HWND>(application.root()->find_by_automation_id("chk")->peer()->native_widget_handle());
        HWND pb_h = static_cast<HWND>(application.root()->find_by_automation_id("pb")->peer()->native_widget_handle());
        HWND stp_h = static_cast<HWND>(application.root()->find_by_automation_id("stp")->peer()->native_widget_handle());
        HWND pck_h = static_cast<HWND>(application.root()->find_by_automation_id("pck")->peer()->native_widget_handle());
        HWND pwd_h = static_cast<HWND>(application.root()->find_by_automation_id("pwd")->peer()->native_widget_handle());
        HWND cv_h = static_cast<HWND>(cv_node->peer()->native_widget_handle());
        HWND ell_h = static_cast<HWND>(application.root()->find_by_automation_id("ell")->peer()->native_widget_handle());
        HWND ind_h = static_cast<HWND>(application.root()->find_by_automation_id("ind")->peer()->native_widget_handle());
        HWND web_ok_h =
            static_cast<HWND>(application.root()->find_by_automation_id("web_ok")->peer()->native_widget_handle());
        HWND web_bad_h =
            static_cast<HWND>(application.root()->find_by_automation_id("web_bad")->peer()->native_widget_handle());

        EXPECT_EQ(SendMessageW(sld_h, TBM_GETPOS, 0, 0), 50);
        EXPECT_EQ(SendMessageW(sw_h, BM_GETCHECK, 0, 0), BST_CHECKED);
        EXPECT_EQ(SendMessageW(chk_h, BM_GETCHECK, 0, 0), BST_CHECKED);
        EXPECT_EQ(SendMessageW(pb_h, PBM_GETPOS, 0, 0), 750);
        EXPECT_EQ(SendMessageW(stp_h, UDM_GETPOS32, 0, 0), 5);
        EXPECT_EQ(SendMessageW(pck_h, CB_GETCURSEL, 0, 0), 1);
        EXPECT_NE(SendMessageW(pwd_h, EM_GETPASSWORDCHAR, 0, 0), 0);
        EXPECT_NE(GetWindowLongPtrW(pwd_h, GWL_STYLE) & ES_READONLY, 0);

        int cv_children = 0;
        for (HWND ch = GetWindow(cv_h, GW_CHILD); ch != nullptr; ch = GetWindow(ch, GW_HWNDNEXT))
        {
            ++cv_children;
        }
        EXPECT_EQ(cv_children, 3);
        EXPECT_EQ(read_hwnd_class(ell_h), L"NatuiShapeWnd");
        EXPECT_EQ(read_hwnd_class(ind_h), L"NatuiShapeWnd");

        EXPECT_EQ(read_hwnd_text(web_ok_h), L"https://example.com");
        EXPECT_EQ(read_hwnd_text(web_bad_h), L"");

        cv_node->unmount_native();
    }

    TEST(WindowsPlatformTests, CapturesValidNonBlankPngViaDirect2DDirectWriteWic)
    {
        const std::filesystem::path tmp_dir = std::filesystem::temp_directory_path() / "natui_win32_visual_test";
        std::error_code ec;
        std::filesystem::remove_all(tmp_dir, ec);
        std::filesystem::create_directories(tmp_dir / "Images", ec);

        const std::filesystem::path sample_img = tmp_dir / "Images" / "sample.png";
        ASSERT_TRUE(write_solid_png_via_wic(sample_img, 16U, 16U));

        hosting::app application;
        application.context().asset_root = tmp_dir.string();

        core::formatted_text_spans spans;
        core::text_span s1;
        s1.text = "Hello ";
        s1.text_color = gfx::colors::red;
        s1.font_attrs = core::font_attributes::bold;
        spans.push_back(s1);
        core::text_span s2;
        s2.text = "Windows";
        s2.font_attrs = core::font_attributes::italic;
        spans.push_back(s2);

        core::image_source_spec img_spec;
        img_spec.source = "sample.png";

        const auto screen =
            ui::content_page("Windows Visual")
                .children({
                    ui::vstack(8.0)
                        .padding(gfx::thickness{12.0})
                        .children({
                            ui::blueprint(core::control_kind::border)
                                .background_color(gfx::color::from_rgba_u8(230, 240, 255, 255))
                                .set(core::prop_id::border_color, gfx::colors::blue)
                                .set(core::prop_id::border_width, 2.0)
                                .set(core::prop_id::corner_radius, gfx::corner_radius{8.0})
                                .children({
                                    ui::label("")
                                        .set(core::prop_id::formatted_text, spans)
                                        .set(core::prop_id::horizontal_text_alignment, core::text_alignment::center)
                                        .set(core::prop_id::text_decorations_prop, core::text_decorations::underline),
                                }),
                            ui::button("Action"),
                            ui::entry("Input").text("val"),
                            ui::blueprint(core::control_kind::slider)
                                .set(core::prop_id::minimum, 0.0)
                                .set(core::prop_id::maximum, 1.0)
                                .set(core::prop_id::value, 0.6),
                            ui::blueprint(core::control_kind::switch_control).set(core::prop_id::is_toggled, true),
                            ui::blueprint(core::control_kind::ellipse)
                                .width(40.0)
                                .height(24.0)
                                .set(core::prop_id::fill, gfx::paint{gfx::solid_paint{gfx::colors::orange}})
                                .set(core::prop_id::stroke, gfx::paint{gfx::solid_paint{gfx::colors::black}})
                                .set(core::prop_id::stroke_thickness, 2.0),
                            ui::blueprint(core::control_kind::path_shape)
                                .width(40.0)
                                .height(40.0)
                                .set(core::prop_id::path_data, std::string("M 0 0 L 40 40 L 0 40 Z"))
                                .set(core::prop_id::fill, gfx::paint{gfx::solid_paint{gfx::colors::green}}),
                            ui::blueprint(core::control_kind::indicator_view)
                                .width(80.0)
                                .height(20.0)
                                .set(core::prop_id::count_prop, std::int32_t{3})
                                .set(core::prop_id::position, std::int32_t{1}),
                            ui::blueprint(core::control_kind::image)
                                .width(32.0)
                                .height(32.0)
                                .set(core::prop_id::source, img_spec),
                        }),
                });
        application.mount_screen(screen, {400.0, 600.0});

        const std::filesystem::path out_png = tmp_dir / "capture.png";
        ASSERT_TRUE(application.capture_png({400.0, 600.0}, 0.0, 1.0, out_png.string()));
        ASSERT_TRUE(std::filesystem::exists(out_png));
        EXPECT_GT(std::filesystem::file_size(out_png), 200U);

        {
            std::ifstream ifs(out_png, std::ios::binary);
            std::uint8_t sig[8]{};
            ifs.read(reinterpret_cast<char*>(sig), 8);
            ASSERT_TRUE(ifs.good());
            const std::uint8_t expected[8]{0x89U, 'P', 'N', 'G', '\r', '\n', 0x1AU, '\n'};
            for (int i = 0; i < 8; ++i)
            {
                EXPECT_EQ(sig[i], expected[i]);
            }
        }

        const HRESULT hr_co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        const bool uninit = (hr_co == S_OK || hr_co == S_FALSE);
        {
            test_com_ptr<IWICImagingFactory> wic;
            test_com_ptr<IWICBitmapDecoder> dec;
            test_com_ptr<IWICBitmapFrameDecode> frame;
            test_com_ptr<IWICFormatConverter> conv;
            ASSERT_TRUE(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                                   __uuidof(IWICImagingFactory),
                                                   reinterpret_cast<void**>(wic.put()))));
            ASSERT_TRUE(SUCCEEDED(wic.ptr->CreateDecoderFromFilename(
                out_png.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, dec.put())));
            ASSERT_TRUE(SUCCEEDED(dec.ptr->GetFrame(0U, frame.put())));
            UINT pw = 0U;
            UINT ph = 0U;
            ASSERT_TRUE(SUCCEEDED(frame.ptr->GetSize(&pw, &ph)));
            EXPECT_EQ(pw, 400U);
            EXPECT_EQ(ph, 600U);
            ASSERT_TRUE(SUCCEEDED(wic.ptr->CreateFormatConverter(conv.put())));
            ASSERT_TRUE(SUCCEEDED(conv.ptr->Initialize(frame.ptr, GUID_WICPixelFormat32bppBGRA,
                                                       WICBitmapDitherTypeNone, nullptr, 0.0,
                                                       WICBitmapPaletteTypeCustom)));
            std::vector<std::uint8_t> pixels(static_cast<std::size_t>(pw) * ph * 4U, 255U);
            ASSERT_TRUE(SUCCEEDED(conv.ptr->CopyPixels(nullptr, pw * 4U, static_cast<UINT>(pixels.size()),
                                                       pixels.data())));
            bool has_nonwhite = false;
            for (std::size_t i = 0; i + 3U < pixels.size(); i += 4U)
            {
                if (pixels[i] != 255U || pixels[i + 1U] != 255U || pixels[i + 2U] != 255U)
                {
                    has_nonwhite = true;
                    break;
                }
            }
            EXPECT_TRUE(has_nonwhite);
        }
        if (uninit)
        {
            CoUninitialize();
        }
        std::filesystem::remove_all(tmp_dir, ec);
    }
} // namespace natui::tests
