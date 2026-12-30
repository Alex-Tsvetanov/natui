#pragma once

#include <functional>
#include <memory>
#include <string_view>

#include "natui/core/dispatcher.hpp"
#include "natui/core/frame_clock.hpp"
#include "natui/gfx/geometry.hpp"
#include "natui/ui/native_peer.hpp"

namespace natui::ui
{
    class node;
}

namespace natui::hosting
{
    struct platform_runtime
    {
        std::string_view backend_name;
        bool grouped_grid_omits_text_header_footer{false};
        double default_collection_item_font_size{14.0};
        double default_collection_item_min_height{0.0};
        double default_collection_header_font_size{0.0};
        double default_empty_view_font_size{17.0};
        gfx::thickness title_bar_content_margin{0.0, 0.0, 0.0, 0.0};
        double collection_item_pixel_scale{0.0};
        double collection_grid_col_pixel_scale{0.0};
        double measure_pixel_scale{0.0};
        gfx::thickness collection_group_header_inset;
        double collection_group_header_min_height{0.0};
        double collection_empty_group_header_height{0.0};
        double collection_ungrouped_items_top_inset{0.0};
        double collection_default_header_min_height{0.0};
        bool collection_header_height_ceil{false};
        bool collection_pin_footer_to_bottom{false};
        bool collection_horizontal_grid_uniform_first_width{false};
        double collection_horizontal_grid_min_row_height{0.0};
        bool collection_grid_items_keep_desired_height{false};
        bool collection_grid_group_footer_as_item{false};
        bool collection_grid_untemplated_flexible_row_width{false};
        double named_font_large{22.0};
        double activity_indicator_min_size{0.0};
        double check_box_min_width{0.0};
        std::unique_ptr<core::dispatcher> dispatcher;
        std::unique_ptr<core::frame_clock> frame_clock;
        std::unique_ptr<ui::native_peer_factory> peer_factory;
        std::function<int(const std::function<void()>& on_ready)> run_loop;
        std::function<void()> request_quit;
        std::function<bool(ui::node& root, gfx::size viewport, double top_inset, double scale, bool dark_theme,
                           std::string_view png_path, double ui_scale, double bottom_inset)>
            capture_png;
    };

    /// Instantiated by the single active OS backend in src/platform/.
    [[nodiscard]] std::unique_ptr<platform_runtime> create_platform_runtime();
} // namespace natui::hosting
