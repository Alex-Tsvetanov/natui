#!/usr/bin/env python3
"""Generate AOT C++ parity page sources and registry from canonical MAUI XAML pages."""

import argparse
import os
import subprocess
import sys
import xml.etree.ElementTree as ET

WAVE01_KEYS = [
    "absolute_layout",
    "alerts",
    "alignment",
    "app_theme_binding",
    "application_control",
    "behaviors",
    "border",
    "border_alignment",
    "border_styles",
    "borderless",
    "box_view",
    "chrome",
    "containers",
    "content_view",
    "custom_layout",
    "device",
    "dispatcher",
    "effects",
    "flex_layout",
    "focus",
    "fonts",
    "formatted_text",
    "frame",
    "gap_event_attribute",
    "gradient",
    "grid",
    "grid_definitions",
    "grid_layout",
    "horizontal_stack",
    "horizontal_stack_layout",
    "ios_entry",
    "ios_first_responder",
    "ios_safe_area",
    "label",
    "menu_bar",
    "modal",
    "navigation_gallery",
    "pan_gesture_events",
    "pointer_gesture",
    "relative_layout",
    "scroll_view",
    "stack_layout",
    "styles",
    "tabbed_flyout",
    "templated_view",
    "toolbar",
    "triggers",
    "vertical_stack",
    "vertical_stack_layout",
    "visual_states",
]

WAVE02_KEYS = [
    "activity_indicator",
    "animation",
    "border_clip_playground",
    "border_layout",
    "border_playground",
    "border_stroke",
    "button",
    "check_box",
    "clipping",
    "controls_stack",
    "editor",
    "entry",
    "gap_picker_items_source",
    "image",
    "image_button",
    "input_controls",
    "input_transparent",
    "invalidate_shadow_host",
    "ios_blur_effect",
    "ios_date_picker",
    "ios_picker",
    "ios_scroll_view",
    "ios_search_bar",
    "ios_slider_update_on_tap",
    "ios_time_picker",
    "layout_is_enabled",
    "picker",
    "pickers",
    "progress_bar",
    "radio_button_border",
    "radio_button_content",
    "radio_button_group",
    "radio_button_group_binding",
    "radio_button_group_gallery",
    "radio_content_properties",
    "refresh_view",
    "scattered_radio_button",
    "search_bar",
    "semantics",
    "shadow_playground",
    "slider",
    "stepper",
    "switch",
    "title_bar",
    "transformations",
    "value_controls",
    "z_index",
    "basic_swipe",
    "custom_size_swipe",
    "custom_swipe_item_view",
    "gap_swipe_view_items",
    "ios_swipe_transition",
    "swipe_item_position",
    "swipe_item_size",
    "swipe_refresh",
    "swipe_threshold",
    "swipe_view_margin",
    "swipe_view_shadow",
]

WAVE03_KEYS = [
    "auto_size_shapes",
    "border_resize_content",
    "clip",
    "clip_corner_radius",
    "clip_gallery",
    "clip_views",
    "composition_gallery",
    "context_flyout",
    "date_picker",
    "drag_drop",
    "ellipse_gallery",
    "gap_menu_bar",
    "gap_menu_flyout",
    "gap_on_platform_converter",
    "gap_path_data",
    "gap_path_figure_element",
    "gap_title_bar",
    "gap_toolbar",
    "gestures",
    "hit_testing",
    "hybrid_web_view",
    "indicator",
    "invalidate_brush",
    "ios_pan_gesture",
    "line_gallery",
    "line_join_gallery",
    "path_aspect_gallery",
    "path_gallery",
    "path_transform_string",
    "polygon_gallery",
    "polyline_gallery",
    "radio_template_from_style",
    "rectangle_gallery",
    "shape_app_theme",
    "shapes",
    "swipe_gesture",
    "table_view",
    "time_picker",
    "transform_playground",
    "update_path_data",
    "web_view",
]

WAVE04_KEYS = [
    "adaptive_collection",
    "basic_grouping",
    "carousel_page",
    "carousel_view",
    "chat_example",
    "collectionview",
    "cv_visual_states",
    "data_template_selector",
    "empty_view",
    "empty_view_load_simulate",
    "empty_view_null",
    "empty_view_rtl",
    "empty_view_selector",
    "empty_view_swap",
    "empty_view_template",
    "empty_view_view",
    "filter_collection",
    "filter_selection",
    "footer_only_string",
    "gap_carousel_position_binding",
    "gap_grid_items_layout_element",
    "gap_items_updating_scroll_mode",
    "grid_grouping",
    "grouping_no_templates",
    "grouping_plus_selection",
    "header_footer",
    "header_footer_grid",
    "header_footer_grid_horizontal",
    "header_footer_template",
    "header_footer_view",
    "items",
    "items_updating_scroll_mode",
    "measure_first_strategy",
    "multiple_bound_selection",
    "nested_collection",
    "preselected_item",
    "preselected_items",
    "scroll_mode_test",
    "scroll_to_group",
    "selection_command_param",
    "selection_synchronization",
    "single_bound_selection",
    "some_empty_groups",
    "staggered_layout",
    "switch_grouping",
    "varied_size_selector",
]


def parse_app_colors(colors_xaml_path: str) -> list[tuple[str, str, str]]:
    """Return list of (kind, key, value) from App Resources Colors.xaml."""
    if not os.path.exists(colors_xaml_path):
        return []
    tree = ET.parse(colors_xaml_path)
    root = tree.getroot()
    entries: list[tuple[str, str, str]] = []
    for child in root:
        tag = child.tag.split("}")[-1]
        key = None
        for ak, av in child.attrib.items():
            if ak.split("}")[-1] == "Key":
                key = av
                break
        if not key:
            continue
        if tag == "Color":
            val = (child.text or "").strip()
            entries.append(("color", key, val))
        elif tag == "SolidColorBrush":
            val = (child.attrib.get("Color") or "").strip()
            entries.append(("brush", key, val))
    return entries


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--xamlc", default="build/headless/tools/xamlc/natui-xamlc")
    ap.add_argument("--pages-dir", default=".reference/maui-reference/pages")
    ap.add_argument("--colors-xaml", default=".reference/maui-reference/app/Resources/Styles/Colors.xaml")
    ap.add_argument("--out-dir", default="build/parity_gen")
    ap.add_argument(
        "--wave",
        choices=["1", "2", "3", "4"],
        default="4",
        help="Wave 1 (50), Wave 2 (108), Wave 3 (149), or Wave 4 (195)",
    )
    ap.add_argument("--pages", default="", help="Comma-separated subset of keys (default: selected wave)")
    args = ap.parse_args()

    if args.wave == "1":
        default_keys = list(WAVE01_KEYS)
    elif args.wave == "2":
        default_keys = list(WAVE01_KEYS + WAVE02_KEYS)
    elif args.wave == "3":
        default_keys = list(WAVE01_KEYS + WAVE02_KEYS + WAVE03_KEYS)
    else:
        default_keys = list(WAVE01_KEYS + WAVE02_KEYS + WAVE03_KEYS + WAVE04_KEYS)
    keys = [k.strip() for k in args.pages.split(",") if k.strip()] if args.pages else default_keys
    os.makedirs(args.out_dir, exist_ok=True)

    compiled_keys: list[str] = []
    cpp_files: list[str] = []
    for key in keys:
        xaml_path = os.path.join(args.pages_dir, f"{key}.xaml")
        if not os.path.exists(xaml_path):
            print(f"[parity] missing {xaml_path}", file=sys.stderr)
            return 1
        out_hpp = os.path.join(args.out_dir, f"{key}.xaml.hpp")
        out_cpp = os.path.join(args.out_dir, f"{key}.xaml.cpp")
        res = subprocess.run(
            [
                args.xamlc,
                "--input",
                xaml_path,
                "--out-hpp",
                out_hpp,
                "--out-cpp",
                out_cpp,
                "--namespace",
                "natui::parity",
                "--class",
                f"Page_{key}",
            ],
            capture_output=True,
            text=True,
        )
        if res.returncode != 0:
            print(f"[parity] natui-xamlc failed for {key}: {res.stderr.strip()}", file=sys.stderr)
            return 1
        compiled_keys.append(key)
        cpp_files.append(os.path.abspath(out_cpp))

    # Write parity_registry.hpp
    reg_hpp = os.path.join(args.out_dir, "parity_registry.hpp")
    with open(reg_hpp, "w", encoding="utf-8") as f:
        f.write(
            "// Auto-generated by tools/parity/gen_parity_registry.py\n"
            "#pragma once\n\n"
            "#include <memory>\n"
            "#include <string_view>\n"
            "#include <vector>\n\n"
            '#include "natui/core/resource_dictionary.hpp"\n'
            '#include "natui/ui/node.hpp"\n\n'
            "namespace natui::parity\n"
            "{\n"
            "    struct page_entry\n"
            "    {\n"
            "        std::string_view key;\n"
            "        std::unique_ptr<ui::node> (*create)(ui::ui_context&);\n"
            "    };\n\n"
            "    [[nodiscard]] const std::vector<page_entry>& all_pages();\n"
            "    void load_app_colors(core::resource_dictionary& res);\n"
            "} // namespace natui::parity\n"
        )

    # Write parity_registry.cpp
    app_colors = parse_app_colors(args.colors_xaml)
    reg_cpp = os.path.join(args.out_dir, "parity_registry.cpp")
    with open(reg_cpp, "w", encoding="utf-8") as f:
        f.write('// Auto-generated by tools/parity/gen_parity_registry.py\n#include "parity_registry.hpp"\n\n')
        f.write('#include "natui/core/prop_value.hpp"\n#include "natui/gfx/color.hpp"\n#include "natui/gfx/paint.hpp"\n\n')
        for k in compiled_keys:
            f.write(f'#include "{k}.xaml.hpp"\n')
        f.write("\nnamespace natui::parity\n{\n")
        f.write("    const std::vector<page_entry>& all_pages()\n    {\n")
        f.write("        static const std::vector<page_entry> k_pages = {\n")
        for k in compiled_keys:
            f.write(
                f'            {{"{k}", +[](ui::ui_context& ctx) -> std::unique_ptr<ui::node> {{\n'
                f"                Page_{k} page;\n"
                f"                page.initialize_component(&ctx);\n"
                f"                return std::move(page.root);\n"
                f"            }}}},\n"
            )
        f.write("        };\n        return k_pages;\n    }\n\n")
        f.write("    void load_app_colors(core::resource_dictionary& res)\n    {\n")
        for kind, key, val in app_colors:
            if kind == "color":
                f.write(
                    f'        if (const auto c = gfx::color::try_parse("{val}")) '
                    f'{{ res.set("{key}", core::prop_value{{*c}}); }}\n'
                )
            elif kind == "brush" and val.startswith("{StaticResource ") and val.endswith("}"):
                ref = val[len("{StaticResource ") : -1].strip()
                f.write(
                    f'        {{ core::prop_value tmp; if (res.try_get("{ref}", tmp)) '
                    f'{{ if (const auto* c = std::get_if<gfx::color>(&tmp)) '
                    f'{{ res.set("{key}", core::prop_value{{gfx::paint{{gfx::solid_paint{{*c}}}}}}); }} }} }}\n'
                )
            elif kind == "brush" and val:
                f.write(
                    f'        if (const auto c = gfx::color::try_parse("{val}")) '
                    f'{{ res.set("{key}", core::prop_value{{gfx::paint{{gfx::solid_paint{{*c}}}}}}); }}\n'
                )
        f.write("    }\n} // namespace natui::parity\n")

    # Write relocatable sources.cmake (portable across host + Lima/VM mounts)
    cmake_list = os.path.join(args.out_dir, "sources.cmake")
    with open(cmake_list, "w", encoding="utf-8") as f:
        f.write("set(NATUI_PARITY_GENERATED_SRCS\n")
        f.write(f'    "${{CMAKE_CURRENT_LIST_DIR}}/{os.path.basename(reg_cpp)}"\n')
        for p in cpp_files:
            f.write(f'    "${{CMAKE_CURRENT_LIST_DIR}}/{os.path.basename(p)}"\n')
        f.write(")\n")

    print(f"[parity] generated {len(compiled_keys)} pages into {args.out_dir}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
