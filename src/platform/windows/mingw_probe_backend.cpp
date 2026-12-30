#include "natui/hosting/backend.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#    define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <chrono>
#include <string>
#include <thread>

#include "natui/core/utf8.hpp"
#include "natui/ui/node.hpp"

namespace natui::hosting
{
    namespace
    {
        [[nodiscard]] bool utf8_to_wide_strict(std::string_view utf8, std::wstring& out)
        {
            out.clear();
            if (!core::is_valid_utf8(utf8) || core::contains_nul(utf8))
            {
                return false;
            }
            if (utf8.empty())
            {
                return true;
            }
            const int needed = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(),
                                                   static_cast<int>(utf8.size()), nullptr, 0);
            if (needed <= 0)
            {
                return false;
            }
            out.resize(static_cast<std::size_t>(needed));
            return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(),
                                       static_cast<int>(utf8.size()), out.data(), needed) == needed;
        }

        class mingw_probe_peer final : public ui::native_peer
        {
        public:
            explicit mingw_probe_peer(core::control_kind kind) : kind_(kind) {}

            void mount(ui::node& owner, core::node_handle handle) override
            {
                handle_ = handle;
                (void)utf8_to_wide_strict(owner.text(), wide_text_);
            }

            void unmount() noexcept override
            {
                handle_ = {};
            }

            void flush_properties(ui::node& owner, const core::prop_dirty_mask& dirty_mask) override
            {
                if (dirty_mask.test(core::prop_id::text))
                {
                    (void)utf8_to_wide_strict(owner.text(), wide_text_);
                }
            }

            [[nodiscard]] gfx::size measure(double width_constraint, double height_constraint) override
            {
                (void)width_constraint;
                (void)height_constraint;
                double w = static_cast<double>(wide_text_.size()) * 7.5;
                double h = 24.0;
                if (kind_ == core::control_kind::button)
                {
                    w += 24.0;
                    h = 40.0;
                }
                return {w, h};
            }

            void arrange(gfx::rect bounds) override
            {
                frame_ = bounds;
            }

            void insert_child_peer(std::size_t, native_peer&) override {}
            void remove_child_peer(native_peer&) override {}

        private:
            core::control_kind kind_;
            core::node_handle handle_{};
            std::wstring wide_text_;
            gfx::rect frame_{};
        };

        class mingw_probe_factory final : public ui::native_peer_factory
        {
        public:
            [[nodiscard]] std::unique_ptr<ui::native_peer> create_peer(core::control_kind kind) override
            {
                return std::make_unique<mingw_probe_peer>(kind);
            }
        };
    } // namespace

    std::unique_ptr<platform_runtime> create_platform_runtime()
    {
        auto rt = std::make_unique<platform_runtime>();
        auto disp = std::make_unique<core::manual_dispatcher>();
        auto* disp_raw = disp.get();
        auto quit_flag = std::make_shared<std::atomic<bool>>(false);

        rt->backend_name = "windows_mingw_probe";
        rt->dispatcher = std::move(disp);
        rt->frame_clock = std::make_unique<core::manual_frame_clock>();
        rt->peer_factory = std::make_unique<mingw_probe_factory>();
        rt->request_quit = [quit_flag]() { quit_flag->store(true, std::memory_order_release); };
        rt->run_loop = [disp_raw, quit_flag](const std::function<void()>& on_ready) -> int {
            if (on_ready)
            {
                on_ready();
            }
            MSG msg{};
            while (!quit_flag->load(std::memory_order_acquire))
            {
                while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE) != 0)
                {
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
                disp_raw->drain();
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            disp_raw->drain();
            return 0;
        };
        return rt;
    }
} // namespace natui::hosting
