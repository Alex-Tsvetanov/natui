#include "natui/hosting/app.hpp"

#include <utility>

#include "natui/layout/layout_engine.hpp"

namespace natui::hosting
{
    app::app() : runtime_(create_platform_runtime())
    {
        context_.disp = runtime_->dispatcher.get();
        context_.peer_factory = runtime_->peer_factory.get();
        context_.grouped_grid_omits_text_header_footer = runtime_->grouped_grid_omits_text_header_footer;
        context_.default_collection_item_font_size = runtime_->default_collection_item_font_size;
        context_.default_collection_item_min_height = runtime_->default_collection_item_min_height;
        context_.default_collection_header_font_size = runtime_->default_collection_header_font_size;
        context_.default_empty_view_font_size = runtime_->default_empty_view_font_size;
        context_.title_bar_content_margin = runtime_->title_bar_content_margin;
        context_.collection_item_pixel_scale = runtime_->collection_item_pixel_scale;
        context_.collection_grid_col_pixel_scale = runtime_->collection_grid_col_pixel_scale;
        context_.measure_pixel_scale = runtime_->measure_pixel_scale;
        context_.collection_group_header_inset = runtime_->collection_group_header_inset;
        context_.collection_group_header_min_height = runtime_->collection_group_header_min_height;
        context_.collection_empty_group_header_height = runtime_->collection_empty_group_header_height;
        context_.collection_ungrouped_items_top_inset = runtime_->collection_ungrouped_items_top_inset;
        context_.collection_default_header_min_height = runtime_->collection_default_header_min_height;
        context_.collection_header_height_ceil = runtime_->collection_header_height_ceil;
        context_.collection_pin_footer_to_bottom = runtime_->collection_pin_footer_to_bottom;
        context_.collection_horizontal_grid_uniform_first_width = runtime_->collection_horizontal_grid_uniform_first_width;
        context_.collection_horizontal_grid_min_row_height = runtime_->collection_horizontal_grid_min_row_height;
        context_.collection_grid_items_keep_desired_height = runtime_->collection_grid_items_keep_desired_height;
        context_.collection_grid_group_footer_as_item = runtime_->collection_grid_group_footer_as_item;
        context_.collection_grid_untemplated_flexible_row_width =
            runtime_->collection_grid_untemplated_flexible_row_width;
        context_.named_font_large = runtime_->named_font_large;
        context_.activity_indicator_min_size = runtime_->activity_indicator_min_size;
        context_.check_box_min_width = runtime_->check_box_min_width;
    }

    app::~app()
    {
        if (root_)
        {
            root_->unmount_native();
            root_.reset();
        }
        context_.peer_factory = nullptr;
        context_.disp = nullptr;
        if (runtime_ && runtime_->frame_clock)
        {
            runtime_->frame_clock->stop();
        }
    }

    std::string_view app::backend_name() const noexcept
    {
        return runtime_ ? runtime_->backend_name : std::string_view{};
    }

    core::dispatcher& app::dispatcher() noexcept
    {
        return *runtime_->dispatcher;
    }

    core::frame_clock& app::frame_clock() noexcept
    {
        return *runtime_->frame_clock;
    }

    void app::mount_root(std::unique_ptr<ui::node> root_node, gfx::size viewport)
    {
        if (root_)
        {
            root_->unmount_native();
            root_.reset();
        }
        root_ = std::move(root_node);
        if (root_)
        {
            root_->attach_context(context_);
            if (runtime_->peer_factory != nullptr)
            {
                root_->mount_native(*runtime_->peer_factory);
            }
            layout_and_flush(viewport);
        }
    }

    void app::mount_screen(const ui::blueprint& screen, gfx::size viewport)
    {
        if (!root_)
        {
            mount_root(screen.materialize(&context_), viewport);
            return;
        }
        root_ = ui::reconcile(std::move(root_), screen, &context_);
        if (root_ && root_->peer() == nullptr && runtime_->peer_factory != nullptr)
        {
            root_->mount_native(*runtime_->peer_factory);
        }
        layout_and_flush(viewport);
    }

    void app::layout_and_flush(gfx::size viewport)
    {
        last_viewport_ = viewport;
        if (root_)
        {
            layout::layout_subtree(*root_, {0.0, 0.0, viewport.width, viewport.height});
            root_->flush_native();
        }
    }

    bool app::capture_png(gfx::size viewport, double top_inset, double scale, std::string_view png_path,
                          double ui_scale, double bottom_inset)
    {
        if (!root_ || !runtime_ || !runtime_->capture_png)
        {
            return false;
        }
        return runtime_->capture_png(*root_, viewport, top_inset, scale, context_.dark_theme, png_path, ui_scale,
                                     bottom_inset);
    }

    int app::run(const std::function<void(app&)>& on_started)
    {
        if (runtime_ && runtime_->run_loop)
        {
            return runtime_->run_loop([this, &on_started]() {
                if (on_started)
                {
                    on_started(*this);
                }
            });
        }
        if (on_started)
        {
            on_started(*this);
        }
        return 0;
    }

    void app::quit()
    {
        if (runtime_ && runtime_->request_quit)
        {
            runtime_->request_quit();
        }
    }
} // namespace natui::hosting
