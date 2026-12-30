#pragma once

// Single-source-of-truth schema definitions for natui controls, properties, and events.
// Consumed by:
//   1. .rodata metadata tables (natui::core::schema)
//   2. C++ fluent API & node storage (natui::ui)
//   3. Compile-time integer prop_id dispatch in platform backends
//   4. Build-time AOT XAML compiler (natui-xamlc)

// X(cpp_id, xaml_name, is_container, content_prop_or_empty)
#define NATUI_SCHEMA_CONTROLS(X)                                                                                       \
    X(window, "Window", true, "Content")                                                                               \
    X(content_page, "ContentPage", true, "Content")                                                                    \
    X(navigation_page, "NavigationPage", true, "")                                                                     \
    X(label, "Label", false, "Text")                                                                                   \
    X(button, "Button", false, "Text")                                                                                 \
    X(entry, "Entry", false, "Text")                                                                                   \
    X(vertical_stack_layout, "VerticalStackLayout", true, "Children")                                                  \
    X(horizontal_stack_layout, "HorizontalStackLayout", true, "Children")                                              \
    X(grid, "Grid", true, "Children")                                                                                  \
    X(border, "Border", true, "Content")                                                                               \
    X(scroll_view, "ScrollView", true, "Content")                                                                      \
    X(flex_layout, "FlexLayout", true, "Children")                                                                     \
    X(absolute_layout, "AbsoluteLayout", true, "Children")                                                             \
    X(stack_layout, "StackLayout", true, "Children")                                                                   \
    X(frame, "Frame", true, "Content")                                                                                 \
    X(content_view, "ContentView", true, "Content")                                                                    \
    X(content_presenter, "ContentPresenter", false, "")                                                                \
    X(box_view, "BoxView", false, "")                                                                                  \
    X(slider, "Slider", false, "")                                                                                     \
    X(switch_control, "Switch", false, "")                                                                             \
    X(check_box, "CheckBox", false, "")                                                                                \
    X(radio_button, "RadioButton", true, "Content")                                                                    \
    X(stepper, "Stepper", false, "")                                                                                   \
    X(progress_bar, "ProgressBar", false, "")                                                                          \
    X(activity_indicator, "ActivityIndicator", false, "")                                                              \
    X(editor, "Editor", false, "Text")                                                                                 \
    X(search_bar, "SearchBar", false, "Text")                                                                          \
    X(picker, "Picker", false, "")                                                                                     \
    X(date_picker, "DatePicker", false, "")                                                                            \
    X(time_picker, "TimePicker", false, "")                                                                            \
    X(image, "Image", false, "")                                                                                       \
    X(image_button, "ImageButton", false, "")                                                                          \
    X(refresh_view, "RefreshView", true, "Content")                                                                    \
    X(swipe_view, "SwipeView", true, "Content")                                                                        \
    X(ellipse, "Ellipse", false, "")                                                                                   \
    X(rectangle, "Rectangle", false, "")                                                                               \
    X(line, "Line", false, "")                                                                                         \
    X(polygon, "Polygon", false, "")                                                                                   \
    X(polyline, "Polyline", false, "")                                                                                 \
    X(path_shape, "Path", false, "")                                                                                   \
    X(indicator_view, "IndicatorView", false, "")                                                                      \
    X(web_view, "WebView", false, "")                                                                                  \
    X(hybrid_web_view, "HybridWebView", false, "")                                                                     \
    X(table_view, "TableView", true, "Root")                                                                           \
    X(table_section, "TableSection", true, "")                                                                         \
    X(view_cell, "ViewCell", true, "View")                                                                             \
    X(text_cell, "TextCell", false, "")                                                                                \
    X(entry_cell, "EntryCell", false, "")                                                                              \
    X(switch_cell, "SwitchCell", false, "")                                                                            \
    X(collection_view, "CollectionView", true, "")                                                                     \
    X(carousel_view, "CarouselView", true, "")

// P(cpp_id, xaml_name, val_kind, cpp_type, default_expr, flags)
#define NATUI_SCHEMA_PROPERTIES(P)                                                                                     \
    P(is_visible, "IsVisible", boolean, bool, true, k_flag_affects_measure | k_flag_affects_arrange)                   \
    P(is_enabled, "IsEnabled", boolean, bool, true, k_flag_affects_paint)                                              \
    P(opacity, "Opacity", floating, double, 1.0, k_flag_affects_paint)                                                 \
    P(background_color, "BackgroundColor", color, natui::gfx::color, (natui::gfx::color{0.0F, 0.0F, 0.0F, 0.0F}),      \
      k_flag_affects_paint)                                                                                            \
    P(background, "Background", paint, natui::gfx::paint, natui::gfx::paint{}, k_flag_affects_paint)                   \
    P(width_request, "WidthRequest", floating, double, -1.0, k_flag_affects_measure)                                   \
    P(height_request, "HeightRequest", floating, double, -1.0, k_flag_affects_measure)                                 \
    P(minimum_width_request, "MinimumWidthRequest", floating, double, -1.0, k_flag_affects_measure)                    \
    P(minimum_height_request, "MinimumHeightRequest", floating, double, -1.0, k_flag_affects_measure)                  \
    P(maximum_width_request, "MaximumWidthRequest", floating, double, -1.0,                                            \
      k_flag_affects_measure | k_flag_affects_arrange)                                                                 \
    P(maximum_height_request, "MaximumHeightRequest", floating, double, -1.0,                                          \
      k_flag_affects_measure | k_flag_affects_arrange)                                                                 \
    P(margin, "Margin", thickness, natui::gfx::thickness, natui::gfx::thickness{0.0},                                  \
      k_flag_affects_measure | k_flag_affects_arrange)                                                                 \
    P(padding, "Padding", thickness, natui::gfx::thickness, natui::gfx::thickness{0.0},                                \
      k_flag_affects_measure | k_flag_affects_arrange)                                                                 \
    P(horizontal_options, "HorizontalOptions", layout_options, natui::core::layout_options,                            \
      natui::core::layout_options::fill(), k_flag_affects_arrange)                                                     \
    P(vertical_options, "VerticalOptions", layout_options, natui::core::layout_options,                                \
      natui::core::layout_options::fill(), k_flag_affects_arrange)                                                     \
    P(automation_id, "AutomationId", text, std::string, std::string{}, k_flag_none)                                    \
    P(style, "Style", style_ref, natui::core::style_handle, natui::core::style_handle{},                               \
      k_flag_affects_measure | k_flag_affects_paint)                                                                   \
    P(title, "Title", text, std::string, std::string{}, k_flag_affects_paint)                                          \
    P(text, "Text", text, std::string, std::string{}, k_flag_affects_measure | k_flag_affects_paint)                   \
    P(text_color, "TextColor", color, natui::gfx::color, (natui::gfx::color{0.0F, 0.0F, 0.0F, 0.0F}),                  \
      k_flag_affects_paint)                                                                                            \
    P(font_size, "FontSize", floating, double, 14.0, k_flag_affects_measure | k_flag_affects_paint)                    \
    P(font_attributes, "FontAttributes", font_attributes, natui::core::font_attributes,                                \
      natui::core::font_attributes::none, k_flag_affects_measure | k_flag_affects_paint)                               \
    P(font_family, "FontFamily", text, std::string, std::string{}, k_flag_affects_measure | k_flag_affects_paint)      \
    P(horizontal_text_alignment, "HorizontalTextAlignment", text_alignment, natui::core::text_alignment,               \
      natui::core::text_alignment::start, k_flag_affects_paint)                                                        \
    P(vertical_text_alignment, "VerticalTextAlignment", text_alignment, natui::core::text_alignment,                   \
      natui::core::text_alignment::center, k_flag_affects_paint)                                                       \
    P(placeholder, "Placeholder", text, std::string, std::string{}, k_flag_affects_measure | k_flag_affects_paint)     \
    P(placeholder_color, "PlaceholderColor", color, natui::gfx::color, (natui::gfx::color{0.5F, 0.5F, 0.5F, 1.0F}),    \
      k_flag_affects_paint)                                                                                            \
    P(is_password, "IsPassword", boolean, bool, false, k_flag_affects_paint)                                           \
    P(keyboard, "Keyboard", keyboard, natui::core::keyboard_kind, natui::core::keyboard_kind::default_kb, k_flag_none) \
    P(command, "Command", command, natui::core::command_ptr, natui::core::command_ptr{}, k_flag_none)                  \
    P(command_parameter, "CommandParameter", text, std::string, std::string{}, k_flag_none)                            \
    P(corner_radius, "CornerRadius", corner_radius, natui::gfx::corner_radius, natui::gfx::corner_radius{0.0},         \
      k_flag_affects_paint)                                                                                            \
    P(border_color, "BorderColor", color, natui::gfx::color, (natui::gfx::color{0.0F, 0.0F, 0.0F, 0.0F}),              \
      k_flag_affects_paint)                                                                                            \
    P(border_width, "BorderWidth", floating, double, 0.0, k_flag_affects_measure | k_flag_affects_paint)               \
    P(spacing, "Spacing", floating, double, 0.0, k_flag_affects_measure | k_flag_affects_arrange)                      \
    P(row_definitions, "RowDefinitions", grid_definitions, natui::core::grid_length_list,                              \
      natui::core::grid_length_list{}, k_flag_affects_measure | k_flag_affects_arrange)                                \
    P(column_definitions, "ColumnDefinitions", grid_definitions, natui::core::grid_length_list,                        \
      natui::core::grid_length_list{}, k_flag_affects_measure | k_flag_affects_arrange)                                \
    P(row_spacing, "RowSpacing", floating, double, 0.0, k_flag_affects_measure | k_flag_affects_arrange)               \
    P(column_spacing, "ColumnSpacing", floating, double, 0.0, k_flag_affects_measure | k_flag_affects_arrange)         \
    P(grid_row, "Grid.Row", integer, std::int32_t, 0, k_flag_affects_measure | k_flag_affects_arrange)                 \
    P(grid_column, "Grid.Column", integer, std::int32_t, 0, k_flag_affects_measure | k_flag_affects_arrange)           \
    P(grid_row_span, "Grid.RowSpan", integer, std::int32_t, 1, k_flag_affects_measure | k_flag_affects_arrange)        \
    P(grid_column_span, "Grid.ColumnSpan", integer, std::int32_t, 1, k_flag_affects_measure | k_flag_affects_arrange)  \
    P(stroke_thickness, "StrokeThickness", floating, double, 1.0, k_flag_affects_measure | k_flag_affects_paint)       \
    P(stroke, "Stroke", paint, natui::gfx::paint, natui::gfx::paint{}, k_flag_affects_measure | k_flag_affects_paint)  \
    P(stroke_dash_array, "StrokeDashArray", double_list, natui::core::double_list, natui::core::double_list{},         \
      k_flag_affects_paint)                                                                                            \
    P(color, "Color", color, natui::gfx::color, (natui::gfx::color{0.0F, 0.0F, 0.0F, 0.0F}), k_flag_affects_paint)     \
    P(shadow, "Shadow", shadow, natui::core::shadow_spec, natui::core::shadow_spec{}, k_flag_affects_paint)            \
    P(has_shadow, "HasShadow", boolean, bool, true, k_flag_affects_paint)                                              \
    P(orientation, "Orientation", layout_orientation, natui::core::layout_orientation,                                 \
      natui::core::layout_orientation::vertical, k_flag_affects_measure | k_flag_affects_arrange)                      \
    P(flex_direction_prop, "Direction", flex_direction, natui::core::flex_direction,                                   \
      natui::core::flex_direction::row, k_flag_affects_measure | k_flag_affects_arrange)                               \
    P(flex_grow, "FlexLayout.Grow", floating, double, 0.0, k_flag_affects_measure | k_flag_affects_arrange)            \
    P(flex_shrink, "FlexLayout.Shrink", floating, double, 1.0, k_flag_affects_measure | k_flag_affects_arrange)        \
    P(flex_basis_prop, "FlexLayout.Basis", flex_basis, natui::core::flex_basis,                                        \
      natui::core::flex_basis::auto_basis(), k_flag_affects_measure | k_flag_affects_arrange)                          \
    P(flex_order, "FlexLayout.Order", integer, std::int32_t, 0, k_flag_affects_measure | k_flag_affects_arrange)       \
    P(absolute_bounds, "AbsoluteLayout.LayoutBounds", rect, natui::gfx::rect,                                          \
      (natui::gfx::rect{0.0, 0.0, -1.0, -1.0}), k_flag_affects_measure | k_flag_affects_arrange)                       \
    P(absolute_flags, "AbsoluteLayout.LayoutFlags", absolute_flags, natui::core::absolute_layout_flags,                \
      natui::core::absolute_layout_flags::none(), k_flag_affects_measure | k_flag_affects_arrange)                     \
    P(character_spacing, "CharacterSpacing", floating, double, 0.0, k_flag_affects_measure | k_flag_affects_paint)     \
    P(line_break_mode_prop, "LineBreakMode", line_break_mode, natui::core::line_break_mode,                            \
      natui::core::line_break_mode::word_wrap, k_flag_affects_measure | k_flag_affects_paint)                          \
    P(max_lines, "MaxLines", integer, std::int32_t, -1, k_flag_affects_measure | k_flag_affects_paint)                 \
    P(text_decorations_prop, "TextDecorations", text_decorations, natui::core::text_decorations,                       \
      natui::core::text_decorations::none, k_flag_affects_paint)                                                       \
    P(formatted_text, "FormattedText", formatted_text, natui::core::formatted_text_spans,                              \
      natui::core::formatted_text_spans{}, k_flag_affects_measure | k_flag_affects_paint)                              \
    P(z_index, "ZIndex", integer, std::int32_t, 0, k_flag_affects_paint)                                               \
    P(input_transparent, "InputTransparent", boolean, bool, false, k_flag_none)                                        \
    P(rotation, "Rotation", floating, double, 0.0, k_flag_affects_paint)                                               \
    P(scale, "Scale", floating, double, 1.0, k_flag_affects_paint)                                                     \
    P(is_read_only, "IsReadOnly", boolean, bool, false, k_flag_none)                                                   \
    P(can_go_back, "CanGoBack", boolean, bool, false, k_flag_read_only)                                                \
    P(minimum, "Minimum", floating, double, 0.0, k_flag_affects_paint)                                                 \
    P(maximum, "Maximum", floating, double, 1.0, k_flag_affects_paint)                                                 \
    P(value, "Value", floating, double, 0.0, k_flag_affects_paint)                                                     \
    P(increment, "Increment", floating, double, 1.0, k_flag_none)                                                      \
    P(progress, "Progress", floating, double, 0.0, k_flag_affects_paint)                                               \
    P(progress_color, "ProgressColor", color, natui::gfx::color, (natui::gfx::color{0.0F, 0.0F, 0.0F, 0.0F}),          \
      k_flag_affects_paint)                                                                                            \
    P(minimum_track_color, "MinimumTrackColor", color, natui::gfx::color, (natui::gfx::color{0.0F, 0.0F, 0.0F, 0.0F}), \
      k_flag_affects_paint)                                                                                            \
    P(maximum_track_color, "MaximumTrackColor", color, natui::gfx::color, (natui::gfx::color{0.0F, 0.0F, 0.0F, 0.0F}), \
      k_flag_affects_paint)                                                                                            \
    P(thumb_color, "ThumbColor", color, natui::gfx::color, (natui::gfx::color{0.0F, 0.0F, 0.0F, 0.0F}),                \
      k_flag_affects_paint)                                                                                            \
    P(on_color, "OnColor", color, natui::gfx::color, (natui::gfx::color{0.0F, 0.0F, 0.0F, 0.0F}),                      \
      k_flag_affects_paint)                                                                                            \
    P(cancel_button_color, "CancelButtonColor", color, natui::gfx::color, (natui::gfx::color{0.0F, 0.0F, 0.0F, 0.0F}), \
      k_flag_affects_paint)                                                                                            \
    P(title_color, "TitleColor", color, natui::gfx::color, (natui::gfx::color{0.0F, 0.0F, 0.0F, 0.0F}),                \
      k_flag_affects_paint)                                                                                            \
    P(refresh_color, "RefreshColor", color, natui::gfx::color, (natui::gfx::color{0.0F, 0.0F, 0.0F, 0.0F}),            \
      k_flag_affects_paint)                                                                                            \
    P(is_toggled, "IsToggled", boolean, bool, false, k_flag_affects_paint)                                             \
    P(is_checked, "IsChecked", boolean, bool, false, k_flag_affects_paint)                                             \
    P(is_running, "IsRunning", boolean, bool, false, k_flag_affects_paint)                                             \
    P(is_refreshing, "IsRefreshing", boolean, bool, false, k_flag_affects_paint)                                       \
    P(font_auto_scaling_enabled, "FontAutoScalingEnabled", boolean, bool, true, k_flag_none)                           \
    P(selected_index, "SelectedIndex", integer, std::int32_t, -1, k_flag_affects_measure | k_flag_affects_paint)       \
    P(cursor_position, "CursorPosition", integer, std::int32_t, 0, k_flag_none)                                        \
    P(content_text, "Content", text, std::string, std::string{}, k_flag_affects_measure | k_flag_affects_paint)        \
    P(group_name, "GroupName", text, std::string, std::string{}, k_flag_none)                                          \
    P(date_text, "Date", text, std::string, std::string{}, k_flag_affects_measure | k_flag_affects_paint)              \
    P(minimum_date, "MinimumDate", text, std::string, std::string{}, k_flag_affects_paint)                             \
    P(maximum_date, "MaximumDate", text, std::string, std::string{}, k_flag_affects_paint)                             \
    P(time_text, "Time", text, std::string, std::string{}, k_flag_affects_measure | k_flag_affects_paint)              \
    P(format, "Format", text, std::string, std::string{}, k_flag_affects_measure | k_flag_affects_paint)               \
    P(source, "Source", image_source, natui::core::image_source_spec, natui::core::image_source_spec{},                \
      k_flag_affects_measure | k_flag_affects_paint)                                                                   \
    P(image_source_prop, "ImageSource", image_source, natui::core::image_source_spec,                                  \
      natui::core::image_source_spec{}, k_flag_affects_measure | k_flag_affects_paint)                                 \
    P(aspect, "Aspect", image_aspect, natui::core::image_aspect, natui::core::image_aspect::aspect_fit,                \
      k_flag_affects_paint)                                                                                            \
    P(auto_size, "AutoSize", editor_auto_size, natui::core::editor_auto_size, natui::core::editor_auto_size::disabled, \
      k_flag_affects_measure)                                                                                          \
    P(clear_button_visibility_prop, "ClearButtonVisibility", clear_button_visibility,                                  \
      natui::core::clear_button_visibility, natui::core::clear_button_visibility::never, k_flag_affects_paint)         \
    P(stroke_dash_offset, "StrokeDashOffset", floating, double, 0.0, k_flag_affects_paint)                             \
    P(items, "Items", string_list, natui::core::string_list, natui::core::string_list{},                               \
      k_flag_affects_measure | k_flag_affects_paint)                                                                   \
    P(items_source, "ItemsSource", string_list, natui::core::string_list, natui::core::string_list{},                  \
      k_flag_affects_measure | k_flag_affects_paint)                                                                   \
    P(left_swipe_items, "LeftItems", swipe_items, natui::core::swipe_item_list, natui::core::swipe_item_list{},        \
      k_flag_none)                                                                                                     \
    P(right_swipe_items, "RightItems", swipe_items, natui::core::swipe_item_list, natui::core::swipe_item_list{},      \
      k_flag_none)                                                                                                     \
    P(top_swipe_items, "TopItems", swipe_items, natui::core::swipe_item_list, natui::core::swipe_item_list{},          \
      k_flag_none)                                                                                                     \
    P(bottom_swipe_items, "BottomItems", swipe_items, natui::core::swipe_item_list, natui::core::swipe_item_list{},    \
      k_flag_none)                                                                                                     \
    P(fill, "Fill", paint, natui::gfx::paint, natui::gfx::paint{}, k_flag_affects_paint)                               \
    P(fill_rule_prop, "FillRule", fill_rule, natui::core::fill_rule, natui::core::fill_rule::even_odd,                 \
      k_flag_affects_paint)                                                                                            \
    P(stroke_line_join, "StrokeLineJoin", pen_line_join, natui::core::pen_line_join, natui::core::pen_line_join::miter,\
      k_flag_affects_paint)                                                                                            \
    P(stroke_line_cap, "StrokeLineCap", pen_line_cap, natui::core::pen_line_cap, natui::core::pen_line_cap::flat,      \
      k_flag_affects_paint)                                                                                            \
    P(stroke_shape, "StrokeShape", geometry, natui::core::geometry_ref, natui::core::geometry_ref{},                   \
      k_flag_affects_paint)                                                                                            \
    P(clip, "Clip", geometry, natui::core::geometry_ref, natui::core::geometry_ref{}, k_flag_affects_paint)            \
    P(radius_x, "RadiusX", floating, double, 0.0, k_flag_affects_paint)                                                \
    P(radius_y, "RadiusY", floating, double, 0.0, k_flag_affects_paint)                                                \
    P(x1, "X1", floating, double, 0.0, k_flag_affects_measure | k_flag_affects_paint)                                  \
    P(y1, "Y1", floating, double, 0.0, k_flag_affects_measure | k_flag_affects_paint)                                  \
    P(x2, "X2", floating, double, 0.0, k_flag_affects_measure | k_flag_affects_paint)                                  \
    P(y2, "Y2", floating, double, 0.0, k_flag_affects_measure | k_flag_affects_paint)                                  \
    P(points, "Points", point_list, natui::core::point_list, natui::core::point_list{},                                \
      k_flag_affects_measure | k_flag_affects_paint)                                                                   \
    P(path_data, "Data", text, std::string, std::string{}, k_flag_affects_measure | k_flag_affects_paint)              \
    P(shape_aspect, "ShapeAspect", stretch_mode, natui::core::stretch_mode, natui::core::stretch_mode::none,           \
      k_flag_affects_paint)                                                                                            \
    P(path_render_rotation, "RenderTransformAngle", floating, double, 0.0, k_flag_affects_paint)                       \
    P(count_prop, "Count", integer, std::int32_t, 0, k_flag_affects_measure | k_flag_affects_paint)                    \
    P(position, "Position", integer, std::int32_t, 0, k_flag_affects_paint)                                            \
    P(indicator_size, "IndicatorSize", floating, double, 6.0, k_flag_affects_measure | k_flag_affects_paint)           \
    P(maximum_visible, "MaximumVisible", integer, std::int32_t, 1000000, k_flag_affects_measure | k_flag_affects_paint)\
    P(hide_single, "HideSingle", boolean, bool, true, k_flag_affects_measure | k_flag_affects_paint)                   \
    P(indicator_color, "IndicatorColor", color, natui::gfx::color, (natui::gfx::color{0.0F, 0.0F, 0.0F, 0.0F}),        \
      k_flag_affects_paint)                                                                                            \
    P(selected_indicator_color, "SelectedIndicatorColor", color, natui::gfx::color,                                    \
      (natui::gfx::color{0.0F, 0.0F, 0.0F, 0.0F}), k_flag_affects_paint)                                               \
    P(indicators_shape, "IndicatorsShape", indicator_shape, natui::core::indicator_shape,                              \
      natui::core::indicator_shape::circle, k_flag_affects_paint)                                                      \
    P(hybrid_root, "HybridRoot", text, std::string, std::string{}, k_flag_none)                                        \
    P(detail, "Detail", text, std::string, std::string{}, k_flag_affects_measure | k_flag_affects_paint)               \
    P(cell_label, "Label", text, std::string, std::string{}, k_flag_affects_paint)                                     \
    P(has_uneven_rows, "HasUnevenRows", boolean, bool, false, k_flag_affects_measure)                                  \
    P(table_intent, "Intent", text, std::string, std::string{}, k_flag_none)                                           \
    P(is_on, "On", boolean, bool, false, k_flag_affects_paint)                                                         \
    P(items_layout, "ItemsLayout", items_layout, natui::core::items_layout_spec, natui::core::items_layout_spec{},     \
      k_flag_affects_measure | k_flag_affects_arrange)                                                                 \
    P(selection_mode_prop, "SelectionMode", selection_mode, natui::core::selection_mode,                               \
      natui::core::selection_mode::none, k_flag_affects_paint)                                                         \
    P(selected_item, "SelectedItem", text, std::string, std::string{}, k_flag_affects_paint)                           \
    P(selected_items, "SelectedItems", string_list, natui::core::string_list, natui::core::string_list{},              \
      k_flag_affects_paint)                                                                                            \
    P(is_grouped, "IsGrouped", boolean, bool, false, k_flag_affects_measure | k_flag_affects_arrange)                  \
    P(header_text, "Header", text, std::string, std::string{}, k_flag_affects_measure | k_flag_affects_paint)          \
    P(footer_text, "Footer", text, std::string, std::string{}, k_flag_affects_measure | k_flag_affects_paint)          \
    P(empty_view_text, "EmptyView", text, std::string, std::string{}, k_flag_affects_measure | k_flag_affects_paint)   \
    P(item_sizing_strategy_prop, "ItemSizingStrategy", item_sizing_strategy, natui::core::item_sizing_strategy,        \
      natui::core::item_sizing_strategy::measure_all_items, k_flag_affects_measure)                                    \
    P(items_updating_scroll_mode_prop, "ItemsUpdatingScrollMode", items_updating_scroll_mode,                          \
      natui::core::items_updating_scroll_mode, natui::core::items_updating_scroll_mode::keep_items_in_view,            \
      k_flag_none)                                                                                                     \
    P(child_role, "ChildRole", collection_child_role, natui::core::collection_child_role,                              \
      natui::core::collection_child_role::item, k_flag_affects_measure | k_flag_affects_arrange)                       \
    P(is_selected, "IsSelected", boolean, bool, false, k_flag_affects_paint)                                           \
    P(is_title_bar, "IsTitleBar", boolean, bool, false, k_flag_affects_measure | k_flag_affects_arrange)

// E(cpp_id, xaml_name)
#define NATUI_SCHEMA_EVENTS(E)                                                                                         \
    E(clicked, "Clicked")                                                                                              \
    E(text_changed, "TextChanged")                                                                                     \
    E(completed, "Completed")                                                                                          \
    E(loaded, "Loaded")                                                                                                \
    E(unloaded, "Unloaded")                                                                                            \
    E(size_changed, "SizeChanged")                                                                                     \
    E(value_changed, "ValueChanged")                                                                                   \
    E(toggled, "Toggled")                                                                                              \
    E(checked_changed, "CheckedChanged")                                                                               \
    E(selected_index_changed, "SelectedIndexChanged")                                                                  \
    E(search_button_pressed, "SearchButtonPressed")                                                                    \
    E(refreshing, "Refreshing")
