#include "natui/hosting/backend.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

#include "natui/core/schema.hpp"
#include "natui/gfx/path.hpp"
#include "natui/ui/node.hpp"

namespace natui::hosting
{
    namespace
    {
        class headless_peer final : public ui::native_peer
        {
        public:
            explicit headless_peer(core::control_kind kind) : kind_(kind) {}

            void mount(ui::node& owner, core::node_handle handle) override
            {
                mounted_ = true;
                handle_ = handle;
                text_ = owner.text();
            }

            void unmount() noexcept override
            {
                mounted_ = false;
                children_.clear();
                window_content_ = nullptr;
                handle_ = {};
            }

            void flush_properties(ui::node& owner, const core::prop_dirty_mask& dirty_mask) override
            {
                if (dirty_mask.test(core::prop_id::text) || dirty_mask.test(core::prop_id::formatted_text))
                {
                    text_ = owner.text();
                    if (text_.empty())
                    {
                        const auto& spans = owner.get<core::formatted_text_spans>(core::prop_id::formatted_text);
                        for (const auto& sp : spans)
                        {
                            text_.append(sp.text);
                        }
                    }
                }
                if (dirty_mask.test(core::prop_id::font_size))
                {
                    font_size_ = owner.get<double>(core::prop_id::font_size);
                }
                if (dirty_mask.test(core::prop_id::count_prop))
                {
                    count_ = owner.get<std::int32_t>(core::prop_id::count_prop);
                }
                if (dirty_mask.test(core::prop_id::maximum_visible))
                {
                    max_visible_ = owner.get<std::int32_t>(core::prop_id::maximum_visible);
                }
                if (dirty_mask.test(core::prop_id::hide_single))
                {
                    hide_single_ = owner.get<bool>(core::prop_id::hide_single);
                }
                if (dirty_mask.test(core::prop_id::indicator_size))
                {
                    indicator_size_ = owner.get<double>(core::prop_id::indicator_size);
                }
                if (dirty_mask.test(core::prop_id::detail))
                {
                    has_detail_ = !owner.get<std::string>(core::prop_id::detail).empty();
                }
                if (dirty_mask.test(core::prop_id::stroke_thickness) || dirty_mask.test(core::prop_id::x1) ||
                    dirty_mask.test(core::prop_id::y1) || dirty_mask.test(core::prop_id::x2) ||
                    dirty_mask.test(core::prop_id::y2) || dirty_mask.test(core::prop_id::points) ||
                    dirty_mask.test(core::prop_id::path_data))
                {
                    const double st = std::max(0.0, owner.get<double>(core::prop_id::stroke_thickness));
                    if (kind_ == core::control_kind::line)
                    {
                        shape_size_ = {
                            std::max({0.0, owner.get<double>(core::prop_id::x1), owner.get<double>(core::prop_id::x2)}) +
                                st * 0.5,
                            std::max({0.0, owner.get<double>(core::prop_id::y1), owner.get<double>(core::prop_id::y2)}) +
                                st * 0.5};
                    }
                    else if (kind_ == core::control_kind::polygon || kind_ == core::control_kind::polyline)
                    {
                        const auto& pts = owner.get<core::point_list>(core::prop_id::points);
                        double mx = 0.0;
                        double my = 0.0;
                        for (const auto& pt : pts)
                        {
                            mx = std::max(mx, pt.x);
                            my = std::max(my, pt.y);
                        }
                        shape_size_ = {pts.empty() ? 0.0 : (mx + st * 0.5), pts.empty() ? 0.0 : (my + st * 0.5)};
                    }
                    else if (kind_ == core::control_kind::path_shape)
                    {
                        if (const auto p = gfx::path::try_parse_svg(owner.get<std::string>(core::prop_id::path_data)))
                        {
                            const gfx::rect b = p->bounds();
                            shape_size_ = {std::max(0.0, b.x + b.width) + st * 0.5,
                                           std::max(0.0, b.y + b.height) + st * 0.5};
                        }
                    }
                }
            }

            [[nodiscard]] gfx::size measure(double width_constraint, double height_constraint) override
            {
                (void)width_constraint;
                (void)height_constraint;
                switch (kind_)
                {
                    case core::control_kind::box_view:
                    case core::control_kind::image:
                    case core::control_kind::image_button:
                        return {40.0, 40.0};
                    case core::control_kind::ellipse:
                    case core::control_kind::rectangle:
                        return {0.0, 0.0};
                    case core::control_kind::line:
                    case core::control_kind::polygon:
                    case core::control_kind::polyline:
                    case core::control_kind::path_shape:
                        return shape_size_;
                    case core::control_kind::indicator_view:
                    {
                        const auto vis = (count_ <= 0 || (hide_single_ && count_ == 1))
                                             ? 0
                                             : std::min(count_, max_visible_);
                        if (vis == 0)
                        {
                            return {0.0, 0.0};
                        }
                        const double sz = std::max(1.0, indicator_size_);
                        return {static_cast<double>(vis) * (sz + 6.0), sz + 8.0};
                    }
                    case core::control_kind::web_view:
                    case core::control_kind::hybrid_web_view:
                        return {300.0, 200.0};
                    case core::control_kind::text_cell:
                        return {200.0, has_detail_ ? 54.0 : 44.0};
                    case core::control_kind::entry_cell:
                    case core::control_kind::switch_cell:
                        return {200.0, 44.0};
                    case core::control_kind::slider:
                        return {160.0, 28.0};
                    case core::control_kind::switch_control:
                        return {51.0, 31.0};
                    case core::control_kind::check_box:
                        return {22.0, 22.0};
                    case core::control_kind::radio_button:
                        return {100.0, 26.0};
                    case core::control_kind::stepper:
                        return {94.0, 32.0};
                    case core::control_kind::progress_bar:
                        return {160.0, 4.0};
                    case core::control_kind::activity_indicator:
                        return {20.0, 20.0};
                    case core::control_kind::picker:
                    case core::control_kind::date_picker:
                    case core::control_kind::time_picker:
                        return {120.0, 34.0};
                    default:
                        break;
                }
                const double char_w = std::max(1.0, font_size_) * 0.55;
                double w = static_cast<double>(text_.size()) * char_w;
                double h = std::max(1.0, font_size_) * 1.4;
                if (kind_ == core::control_kind::button)
                {
                    w += 24.0;
                    h = std::max(h + 16.0, 40.0);
                }
                else if (kind_ == core::control_kind::entry || kind_ == core::control_kind::editor)
                {
                    w = std::max(w + 16.0, 120.0);
                    h = std::max(h + 14.0, 38.0);
                }
                else if (kind_ == core::control_kind::search_bar)
                {
                    w = std::max(w + 48.0, 140.0);
                    h = 38.0;
                }
                return {w, h};
            }

            void arrange(gfx::rect bounds) override
            {
                arranged_ = bounds;
            }

            void insert_child_peer(std::size_t index, native_peer& child) override
            {
                index = std::min(index, children_.size());
                children_.insert(children_.begin() + static_cast<std::ptrdiff_t>(index), &child);
            }

            void remove_child_peer(native_peer& child) override
            {
                std::erase(children_, &child);
            }

            void set_window_content_peer(native_peer* content) override
            {
                window_content_ = content;
            }

        private:
            core::control_kind kind_;
            bool mounted_{false};
            core::node_handle handle_{};
            std::string text_;
            double font_size_{14.0};
            std::int32_t count_{0};
            std::int32_t max_visible_{1000000};
            bool hide_single_{true};
            double indicator_size_{6.0};
            bool has_detail_{false};
            gfx::size shape_size_{};
            gfx::rect arranged_{};
            std::vector<native_peer*> children_;
            native_peer* window_content_{nullptr};
        };

        class headless_peer_factory final : public ui::native_peer_factory
        {
        public:
            [[nodiscard]] std::unique_ptr<ui::native_peer> create_peer(core::control_kind kind) override
            {
                return std::make_unique<headless_peer>(kind);
            }
        };
    } // namespace

    std::unique_ptr<platform_runtime> create_platform_runtime()
    {
        auto rt = std::make_unique<platform_runtime>();
        auto disp = std::make_unique<core::manual_dispatcher>();
        auto* disp_raw = disp.get();
        auto quit_flag = std::make_shared<std::atomic<bool>>(false);

        rt->backend_name = "headless";
        rt->dispatcher = std::move(disp);
        rt->frame_clock = std::make_unique<core::manual_frame_clock>();
        rt->peer_factory = std::make_unique<headless_peer_factory>();
        rt->request_quit = [quit_flag]() { quit_flag->store(true, std::memory_order_release); };
        rt->run_loop = [disp_raw, quit_flag](const std::function<void()>& on_ready) -> int {
            if (on_ready)
            {
                on_ready();
            }
            while (!quit_flag->load(std::memory_order_acquire))
            {
                disp_raw->drain();
                if (quit_flag->load(std::memory_order_acquire))
                {
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            disp_raw->drain();
            return 0;
        };
        return rt;
    }
} // namespace natui::hosting
