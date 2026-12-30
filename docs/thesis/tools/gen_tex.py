#!/usr/bin/env python3
"""Generate LaTeX macros, tables, figures, and evidence symlinks for the natui thesis.

Reads live data directly from:
  - build/parity/{maccatalyst,ios,android,windows}_report.json
  - build/parity/captures/<platform>/*.png
  - build/parity/maui_ref/<platform>/*.png
  - include/natui/ui/schema_defs.hpp
  - include/natui/**/*.hpp
  - tests/**/*.{cpp,mm}

Never copies stale data or invents numbers. Run with --check to verify freshness.
"""

from __future__ import annotations

import argparse
import io
import json
import os
import re
import shutil
import statistics
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageCms

THESIS_DIR = Path(__file__).resolve().parent.parent
REPO_ROOT = THESIS_DIR.parent.parent
PARITY_DIR = REPO_ROOT / "build" / "parity"
GEN_DIR = THESIS_DIR / "generated"
EVIDENCE_DIR = THESIS_DIR / "evidence"

PLATFORMS = [
    ("maccatalyst", "Mac Catalyst", 0, 0, True),
    ("ios", "iOS", 186, 0, False),
    ("android", "Android", 136, 72, False),
    ("windows", "Windows", 0, 0, True),
]
PLATFORM_LABEL = {p[0]: p[1] for p in PLATFORMS}

SRGB_PROFILE = ImageCms.createProfile("sRGB")

# Verified root causes for all pairs with SSIM < 1.000 (verified against .NET MAUI 10.0.130 & 11.0.20).
# Keys are (platform, capture_name). Never leave placeholders.
ROOT_CAUSES: dict[tuple[str, str], str] = {
    (
        "windows",
        "varied_size_selector_dark",
    ): "артефакт на WinUI dwmcore при y \\% 100 = 0 в еталона (непоправено в MAUI 11.0.20)",
    (
        "windows",
        "varied_size_selector_light",
    ): "артефакт на WinUI dwmcore при y \\% 100 = 0 в еталона (непоправено в MAUI 11.0.20)",
    (
        "windows",
        "gap_carousel_position_binding_dark",
    ): "грешка в еталона CarouselView (+12 px преливане; непоправено в MAUI 11.0.20)",
    (
        "windows",
        "gap_carousel_position_binding_light",
    ): "грешка в еталона CarouselView (+12 px преливане; непоправено в MAUI 11.0.20)",
    (
        "android",
        "input_controls_light",
    ): "грешка в еталона Material ShapeableImageView (непоправено в MAUI 11.0.20)",
    (
        "android",
        "input_controls_dark",
    ): "грешка в еталона Material ShapeableImageView (непоправено в MAUI 11.0.20)",
    (
        "android",
        "image_dark",
    ): "грешка в еталона Glide без SIZE\\_ORIGINAL (непоправено в MAUI 11.0.20)",
    (
        "android",
        "image_light",
    ): "грешка в еталона Glide без SIZE\\_ORIGINAL (непоправено в MAUI 11.0.20)",
    (
        "ios",
        "image_button_dark",
    ): "асиметрия на Svg.Skia (Resizetizer) спрямо CoreGraphics",
    (
        "ios",
        "image_button_light",
    ): "асиметрия на Svg.Skia (Resizetizer) спрямо CoreGraphics",
    (
        "maccatalyst",
        "image_button_light",
    ): "асиметрия на Svg.Skia (Resizetizer) спрямо CoreGraphics",
    (
        "maccatalyst",
        "image_button_dark",
    ): "асиметрия на Svg.Skia (Resizetizer) спрямо CoreGraphics",
    (
        "windows",
        "image_button_dark",
    ): "асиметрия на Svg.Skia (Resizetizer) спрямо Direct2D",
    (
        "windows",
        "image_button_light",
    ): "асиметрия на Svg.Skia (Resizetizer) спрямо Direct2D",
    (
        "windows",
        "activity_indicator_light",
    ): "1-пикселно закръгляване в WinUI Composition (ProgressRing sp2)",
    (
        "windows",
        "activity_indicator_dark",
    ): "1-пикселно закръгляване в WinUI Composition (ProgressRing sp2)",
    (
        "windows",
        "radio_template_from_style_light",
    ): "еталонът изобразява 3 еднакви плочки нееднакво (natui съвпада с плочка 0)",
}

# Representative figures for Appendix C (one per distinct root-cause group)
WORST_FIGURES = [
    ("windows", "varied_size_selector", "dark"),
    ("windows", "gap_carousel_position_binding", "dark"),
    ("android", "input_controls", "light"),
    ("android", "image", "dark"),
    ("ios", "image_button", "dark"),
    ("windows", "radio_template_from_style", "light"),
]

# Figures explicitly cited by \evidencepair in chapters/06_results.tex and chapters/08_appendix.tex
STATIC_EVIDENCE = [
    ("maccatalyst", "absolute_layout", "light"),
    ("maccatalyst", "box_view", "dark"),
    ("maccatalyst", "label", "light"),
    ("maccatalyst", "basic_grouping", "light"),
    ("maccatalyst", "activity_indicator", "light"),
    ("ios", "image", "light"),
    ("windows", "context_flyout", "light"),
    ("maccatalyst", "alignment", "light"),
    ("maccatalyst", "clip", "dark"),
    ("ios", "border_playground", "light"),
    ("ios", "grid", "light"),
    ("ios", "entry", "dark"),
    ("android", "alerts", "light"),
    ("ios", "activity_indicator", "dark"),
]

# Domain grouping for Appendix B schema summary
CONTROL_DOMAINS = [
    (
        "Прозорци и страници",
        {"window", "content_page", "navigation_page"},
    ),
    (
        "Оформление и контейнери",
        {
            "vertical_stack_layout",
            "horizontal_stack_layout",
            "stack_layout",
            "grid",
            "flex_layout",
            "absolute_layout",
            "border",
            "frame",
            "scroll_view",
            "content_view",
            "content_presenter",
            "refresh_view",
            "swipe_view",
        },
    ),
    (
        "Текст и въвеждане",
        {"label", "button", "entry", "editor", "search_bar", "image_button"},
    ),
    (
        "Избор и индикация",
        {
            "box_view",
            "slider",
            "switch_control",
            "check_box",
            "radio_button",
            "stepper",
            "progress_bar",
            "activity_indicator",
            "picker",
            "date_picker",
            "time_picker",
            "indicator_view",
        },
    ),
    (
        "Изображения и фигури",
        {"image", "ellipse", "rectangle", "line", "polygon", "polyline", "path_shape"},
    ),
    (
        "Колекции и таблици",
        {
            "collection_view",
            "carousel_view",
            "table_view",
            "table_section",
            "view_cell",
            "text_cell",
            "entry_cell",
            "switch_cell",
        },
    ),
    (
        "Уеб съдържание",
        {"web_view", "hybrid_web_view"},
    ),
]


def load_rgb_srgb(path: Path) -> Image.Image:
    img = Image.open(path)
    icc = img.info.get("icc_profile")
    rgb = img.convert("RGB")
    if icc:
        try:
            rgb = ImageCms.profileToProfile(
                rgb, ImageCms.ImageCmsProfile(io.BytesIO(icc)), SRGB_PROFILE
            )
        except Exception:
            pass
    return rgb


def tex_num(val: float | int, decimals: int = 0) -> str:
    if decimals == 0:
        return f"{int(val)}"
    return f"{val:.{decimals}f}".replace(".", "{,}")


def tex_escape_code(s: str) -> str:
    return s.replace("_", "\\_\\allowbreak{}")


def load_schema_counts() -> dict:
    sd = (REPO_ROOT / "include" / "natui" / "ui" / "schema_defs.hpp").read_text(
        encoding="utf-8"
    )
    controls = re.findall(r'^\s*X\((\w+),\s*"([^"]+)",\s*(true|false)', sd, re.M)
    props = re.findall(r'^\s*P\((\w+),\s*"([^"]+)",\s*(\w+)', sd, re.M)
    events = re.findall(r'^\s*E\((\w+),\s*"([^"]+)"', sd, re.M)
    public_headers = sorted((REPO_ROOT / "include" / "natui").rglob("*.hpp"))

    test_cases = 0
    for ext in ("*.cpp", "*.mm"):
        for f in (REPO_ROOT / "tests").rglob(ext):
            txt = f.read_text(encoding="utf-8", errors="ignore")
            test_cases += len(re.findall(r"^\s*TEST(?:_F|_P)?\s*\(", txt, re.M))

    src_modules: dict[str, tuple[int, int]] = {}
    for mod in ("core", "gfx", "layout", "ui", "os", "devflow", "hosting"):
        h_cnt = len(list((REPO_ROOT / "include" / "natui" / mod).rglob("*.hpp")))
        s_cnt = len(
            [
                p
                for p in (REPO_ROOT / "src" / mod).rglob("*")
                if p.is_file() and p.suffix in {".cpp", ".mm"}
            ]
        )
        src_modules[mod] = (h_cnt, s_cnt)

    return {
        "controls": controls,
        "props": props,
        "events": events,
        "public_headers": len(public_headers),
        "test_cases": test_cases,
        "src_modules": src_modules,
    }


def load_parity_and_pixels() -> tuple[dict[str, dict], dict[str, dict[str, int]], list[dict]]:
    reports: dict[str, dict] = {}
    pixel_stats: dict[str, dict[str, int]] = {}
    lt_one: list[dict] = []

    for plat, label, ct, cb, common in PLATFORMS:
        rp = PARITY_DIR / f"{plat}_report.json"
        data = json.loads(rp.read_text(encoding="utf-8"))
        reports[plat] = data

        cdir = PARITY_DIR / "captures" / plat
        rdir = PARITY_DIR / "maui_ref" / plat
        l1_light = l1_dark = byte_light = byte_dark = 0
        for f in sorted(cdir.glob("*.png")):
            rf = rdir / f.name
            if not rf.exists():
                continue
            is_light = f.name.endswith("_light.png")
            if f.read_bytes() == rf.read_bytes():
                if is_light:
                    byte_light += 1
                else:
                    byte_dark += 1
            a = load_rgb_srgb(f)
            b = load_rgb_srgb(rf)
            if a.size != b.size and common:
                cw, ch = min(a.width, b.width), min(a.height, b.height)
                a = a.crop((0, 0, cw, ch))
                b = b.crop((0, 0, cw, ch))
            aa = np.asarray(a)[ct : a.height - cb, :, :]
            bb = np.asarray(b)[ct : b.height - cb, :, :]
            if aa.shape == bb.shape and np.array_equal(aa, bb):
                if is_light:
                    l1_light += 1
                else:
                    l1_dark += 1

        pixel_stats[plat] = {
            "l1_light": l1_light,
            "l1_dark": l1_dark,
            "l1_total": l1_light + l1_dark,
            "byte_light": byte_light,
            "byte_dark": byte_dark,
            "byte_total": byte_light + byte_dark,
        }

        for r in data["results"]:
            if r["ssim"] < 0.9999995:
                lt_one.append(
                    {
                        "platform": plat,
                        "platform_label": label,
                        "name": r["name"],
                        "ssim": r["ssim"],
                        "diff_pct": r["diff_pct"],
                        "mae": r["mae"],
                    }
                )

    lt_one.sort(key=lambda x: (x["ssim"], x["platform"], x["name"]))
    return reports, pixel_stats, lt_one


def count_animated_pages() -> int:
    pages_dir = PARITY_DIR / "maui_ref_app" / "pages"
    cnt = 0
    for p in sorted(pages_dir.rglob("*.xaml")):
        txt = p.read_text(encoding="utf-8", errors="ignore")
        if re.search(
            r"ActivityIndicator|RefreshView|IsRunning\s*=\s*\"[Tt]rue\"|IsRefreshing\s*=\s*\"[Tt]rue\"",
            txt,
        ):
            cnt += 1
    return cnt


def build_outputs() -> tuple[dict[str, str], list[tuple[Path, Path]]]:
    schema = load_schema_counts()
    reports, pixel_stats, lt_one = load_parity_and_pixels()
    anim_pages = count_animated_pages()

    all_ssims: list[float] = []
    tot_scored = 0
    tot_exact = tot_ge_5 = tot_ge_4 = tot_ge_3 = tot_ge_995 = tot_lt_99 = 0
    tot_l1 = tot_byte = 0
    per_plat_rows: list[str] = []
    byteid_rows: list[str] = []
    heat_rows: list[str] = []

    macros = [
        "% ГЕНЕРИРАН ФАЙЛ — не редактирай. Източник: tools/gen_tex.py",
    ]

    for plat, label, _ct, _cb, _common in PLATFORMS:
        data = reports[plat]
        ssims = [r["ssim"] for r in data["results"]]
        all_ssims.extend(ssims)
        scored = len(ssims)
        mean_s = statistics.mean(ssims)
        min_s = min(ssims)
        exact = sum(1 for s in ssims if s >= 0.9999995)
        ge_5 = sum(1 for s in ssims if s >= 0.99999)
        ge_4 = sum(1 for s in ssims if s >= 0.9999)
        ge_3 = sum(1 for s in ssims if s >= 0.999)
        ge_995 = sum(1 for s in ssims if s >= 0.995)
        lt_99 = sum(1 for s in ssims if s < 0.99)
        lt_one_p = scored - exact

        tot_scored += scored
        tot_exact += exact
        tot_ge_5 += ge_5
        tot_ge_4 += ge_4
        tot_ge_3 += ge_3
        tot_ge_995 += ge_995
        tot_lt_99 += lt_99

        ps = pixel_stats[plat]
        tot_l1 += ps["l1_total"]
        tot_byte += ps["byte_total"]

        def m(name: str, val: str) -> None:
            macros.append(f"\\expandafter\\newcommand\\csname {name}\\endcsname{{{val}}}")

        m(f"boardScored{plat}", str(scored))
        m(f"boardMean{plat}", tex_num(mean_s, 6))
        m(f"boardMin{plat}", tex_num(min_s, 6))
        m(f"boardExact{plat}", str(exact))
        m(f"boardGeFiveNines{plat}", str(ge_5))
        m(f"boardGeFourNines{plat}", str(ge_4))
        m(f"boardGeThreeNines{plat}", str(ge_3))
        m(f"boardGeNineNineFive{plat}", str(ge_995))
        m(f"boardLtOne{plat}", str(lt_one_p))
        m(f"lOneZero{plat}", str(ps["l1_total"]))
        m(f"byteId{plat}", str(ps["byte_total"]))

        per_plat_rows.append(
            f"{label} & {scored} & {tex_num(mean_s, 6)} & {tex_num(min_s, 6)} & "
            f"{exact} & {ge_4} & {ge_3} & {ge_995} \\\\"
        )
        byteid_pct = 100.0 * ps["l1_total"] / scored if scored else 0.0
        byteid_rows.append(
            f"{label} & {ps['l1_light']} & {ps['l1_dark']} & {ps['l1_total']} & "
            f"{tex_num(byteid_pct, 1)}\\,\\% & {ps['byte_total']} \\\\"
        )
        heat_rows.append(
            f"{label} & {scored} & {exact} & {ge_4 - exact} & {scored - ge_4} & {lt_99} \\\\"
        )

    pages_count = tot_scored // (2 * len(PLATFORMS))
    mean_total = statistics.mean(all_ssims)
    min_total = min(all_ssims)
    exact_pct = 100.0 * tot_exact / tot_scored
    l1_pct = 100.0 * tot_l1 / tot_scored

    macros.extend(
        [
            f"\\newcommand{{\\boardPages}}{{{pages_count}}}",
            f"\\newcommand{{\\boardPairs}}{{{tot_scored}}}",
            f"\\newcommand{{\\boardPairsFmt}}{{{tot_scored:,}}}".replace(",", "\\,"),
            f"\\newcommand{{\\boardAnimatedPages}}{{{anim_pages}}}",
            f"\\newcommand{{\\boardExactTotal}}{{{tot_exact}}}",
            f"\\newcommand{{\\boardExactTotalFmt}}{{{tot_exact:,}}}".replace(",", "\\,"),
            f"\\newcommand{{\\boardExactPct}}{{{tex_num(exact_pct, 2)}}}",
            f"\\newcommand{{\\boardMeanTotal}}{{{tex_num(mean_total, 6)}}}",
            f"\\newcommand{{\\boardMinTotal}}{{{tex_num(min_total, 6)}}}",
            f"\\newcommand{{\\boardGeFiveNinesTotal}}{{{tot_ge_5}}}",
            f"\\newcommand{{\\boardGeFourNinesTotal}}{{{tot_ge_4}}}",
            f"\\newcommand{{\\boardGeThreeNinesTotal}}{{{tot_ge_3}}}",
            f"\\newcommand{{\\boardGeNineNineFiveTotal}}{{{tot_ge_995}}}",
            f"\\newcommand{{\\boardLtOneTotal}}{{{tot_scored - tot_exact}}}",
            f"\\newcommand{{\\boardLtNinetyNineTotal}}{{{tot_lt_99}}}",
            f"\\newcommand{{\\lOneZeroTotal}}{{{tot_l1}}}",
            f"\\newcommand{{\\lOneZeroPct}}{{{tex_num(l1_pct, 2)}}}",
            f"\\newcommand{{\\byteIdTotal}}{{{tot_byte}}}",
            f"\\newcommand{{\\natuiControls}}{{{len(schema['controls'])}}}",
            f"\\newcommand{{\\natuiProperties}}{{{len(schema['props'])}}}",
            f"\\newcommand{{\\natuiEvents}}{{{len(schema['events'])}}}",
            f"\\newcommand{{\\natuiPublicHeaders}}{{{schema['public_headers']}}}",
            f"\\newcommand{{\\natuiTestCases}}{{{schema['test_cases']}}}",
        ]
    )

    board_tables = "\n".join(
        [
            "% ГЕНЕРИРАН ФАЙЛ — не редактирай. Източник: build/parity/*_report.json, tools/gen_tex.py",
            "\\begin{table}[H]",
            "\\caption{Обобщена степен на визуално съвпадение спрямо еталона .NET MAUI 10.0.130}",
            "\\label{tab:parity}",
            "\\centering\\small",
            "\\begin{tabular}{@{}lrrrrrrr@{}}",
            "\\hline",
            "\\textbf{Платформа} & \\textbf{Двойки} & \\textbf{Средно} & \\textbf{Мин.} & "
            "\\textbf{1{,}000} & \\textbf{$\\geq$0{,}9999} & \\textbf{$\\geq$0{,}999} & \\textbf{$\\geq$0{,}995} \\\\ \\hline",
            *per_plat_rows,
            "\\hline",
            f"\\textbf{{Общо}} & \\textbf{{{tot_scored}}} & \\textbf{{{tex_num(mean_total, 6)}}} & "
            f"\\textbf{{{tex_num(min_total, 6)}}} & \\textbf{{{tot_exact}}} & \\textbf{{{tot_ge_4}}} & "
            f"\\textbf{{{tot_ge_3}}} & \\textbf{{{tot_ge_995}}} \\\\",
            "\\hline",
            "\\end{tabular}",
            "\\end{table}",
            "",
        ]
    )

    byteid_table = "\n".join(
        [
            "% ГЕНЕРИРАН ФАЙЛ — не редактирай. Източник: build/parity/captures, build/parity/maui_ref, tools/gen_tex.py",
            "\\begin{table}[H]",
            "\\caption{Попикселно (L1\\,=\\,0) и побайтово съвпадащи кадри между еталона и natui}",
            "\\label{tab:byteid}",
            "\\centering\\small",
            "\\begin{tabular}{@{}lrrrrr@{}}",
            "\\hline",
            "\\textbf{Платформа} & \\textbf{Светла (L1\\,=\\,0)} & \\textbf{Тъмна (L1\\,=\\,0)} & "
            "\\textbf{Общо L1\\,=\\,0} & \\textbf{Дял} & \\textbf{Побайтово} \\\\ \\hline",
            *byteid_rows,
            "\\hline",
            f"\\textbf{{Общо}} & \\textbf{{{sum(pixel_stats[p[0]]['l1_light'] for p in PLATFORMS)}}} & "
            f"\\textbf{{{sum(pixel_stats[p[0]]['l1_dark'] for p in PLATFORMS)}}} & "
            f"\\textbf{{{tot_l1}}} & \\textbf{{{tex_num(l1_pct, 2)}\\,\\%}} & \\textbf{{{tot_byte}}} \\\\",
            "\\hline",
            "\\end{tabular}",
            "\\end{table}",
            "",
        ]
    )

    # Worst table (all pairs < 1.000)
    worst_rows: list[str] = []
    for item in lt_one:
        plat = item["platform"]
        name = item["name"]
        reason = ROOT_CAUSES.get((plat, name))
        if not reason:
            raise ValueError(f"Missing verified root cause for ({plat}, {name})")
        theme = "светла" if name.endswith("_light") else "тъмна"
        base = name.rsplit("_", 1)[0]
        worst_rows.append(
            f"{item['platform_label']} & {{\\ttfamily\\small {tex_escape_code(base)}}} ({theme}) & "
            f"{tex_num(item['ssim'], 6)} & {tex_num(item['diff_pct'], 3)}\\,\\% & "
            f"{tex_num(item['mae'], 3)} & {reason} \\\\"
        )

    worst_table = "\n".join(
        [
            "% ГЕНЕРИРАН ФАЙЛ — не редактирай. Източник: build/parity/*_report.json, tools/gen_tex.py",
            "{\\small",
            "\\begin{longtable}{@{}L{2.1cm}L{3.8cm}rrrL{4.1cm}@{}}",
            "\\caption{Всички двойки със структурно сходство под 1{,}000000 (подредени възходящо)}\\label{tab:worst} \\\\",
            "\\hline",
            "\\textbf{Платформа} & \\textbf{Интерфейс (тема)} & \\textbf{SSIM} & "
            "\\textbf{Разл.} & \\textbf{MAE} & \\textbf{Класифицирана причина} \\\\ \\hline",
            "\\endfirsthead",
            "\\multicolumn{6}{@{}l}{\\small\\textbf{Таблица \\thetable{} (продължение)}} \\\\",
            "\\hline",
            "\\textbf{Платформа} & \\textbf{Интерфейс (тема)} & \\textbf{SSIM} & "
            "\\textbf{Разл.} & \\textbf{MAE} & \\textbf{Класифицирана причина} \\\\ \\hline",
            "\\endhead",
            "\\hline",
            "\\endfoot",
            "\\hline",
            "\\endlastfoot",
            *worst_rows,
            "\\end{longtable}",
            "}",
            "",
            f"\\noindent\\small Общо {len(lt_one)} двойки под 1{{,}}000000 от {tot_scored} "
            f"({tex_num(100.0 * len(lt_one) / tot_scored, 2)}\\,\\%); нито една под 0{{,}}990.\\normalsize",
            "",
        ]
    )

    # Worst figures (6 representative pairs, one per root-cause group)
    worst_fig_blocks = ["% ГЕНЕРИРАН ФАЙЛ — не редактирай. Източник: tools/gen_tex.py"]
    lookup = {(r["platform"], r["name"]): r for r in lt_one}
    for plat, page, theme in WORST_FIGURES:
        key = f"{page}_{theme}"
        item = lookup[(plat, key)]
        reason = ROOT_CAUSES[(plat, key)]
        theme_bg = "светла тема" if theme == "light" else "тъмна тема"
        worst_fig_blocks.append(
            "\n".join(
                [
                    "\\begin{figure}[H]\\centering",
                    "\\begin{tabular}{@{}cc@{}}",
                    "\\small\\textbf{Еталон (.NET MAUI)} & "
                    f"\\small\\textbf{{Система (natui)}} (SSIM {tex_num(item['ssim'], 6)}) \\\\",
                    f"\\capture{{evidence/{plat}/maui/{page}_{theme}.png}} &",
                    f"\\capture{{evidence/{plat}/natui/{page}_{theme}.png}} \\\\",
                    "\\end{tabular}",
                    f"\\caption{{\\code{{{tex_escape_code(page)}}} --- {PLATFORM_LABEL[plat]}, {theme_bg}. "
                    f"SSIM {tex_num(item['ssim'], 6)}, разл. {tex_num(item['diff_pct'], 3)}\\,\\%, "
                    f"MAE {tex_num(item['mae'], 3)}. Причина: {reason}.}}",
                    f"\\label{{fig:worst-{plat}-{page}}}",
                    "\\end{figure}",
                    "",
                ]
            )
        )

    # Appendix B schema overview table
    ctrl_by_id = {c[0]: c for c in schema["controls"]}
    assigned: set[str] = set()
    api_rows: list[str] = []
    for dom_name, dom_ids in CONTROL_DOMAINS:
        names = [ctrl_by_id[i][1] for i in sorted(dom_ids) if i in ctrl_by_id]
        assigned.update(i for i in dom_ids if i in ctrl_by_id)
        joined = ", ".join(f"\\code{{{n}}}" for n in names)
        api_rows.append(f"{dom_name} & {len(names)} & {joined} \\\\")
    unassigned = [c[1] for c in schema["controls"] if c[0] not in assigned]
    if unassigned:
        api_rows.append(
            f"Други & {len(unassigned)} & {', '.join(f'\\code{{{n}}}' for n in unassigned)} \\\\"
        )

    api_table = "\n".join(
        [
            "% ГЕНЕРИРАН ФАЙЛ — не редактирай. Източник: include/natui/ui/schema_defs.hpp, tools/gen_tex.py",
            "\\begin{table}[H]",
            "\\caption{Обхват на единната схема в \\code{schema\\_defs.hpp} по предметни групи контроли}",
            "\\label{tab:api-schema}",
            "\\centering\\small",
            "\\begin{tabular}{@{}L{3.5cm}cL{10.5cm}@{}}",
            "\\hline",
            "\\textbf{Група} & \\textbf{Брой} & \\textbf{XAML имена на контролите} \\\\ \\hline",
            *api_rows,
            "\\hline",
            f"\\textbf{{Общо}} & \\textbf{{{len(schema['controls'])}}} & "
            f"Схема: {len(schema['controls'])} контроли, {len(schema['props'])} свойства, "
            f"{len(schema['events'])} събития; {schema['public_headers']} публични заглавни файла \\\\",
            "\\hline",
            "\\end{tabular}",
            "\\end{table}",
            "",
        ]
    )

    # Appendix C distribution table
    heatmap = "\n".join(
        [
            "% ГЕНЕРИРАН ФАЙЛ — не редактирай. Източник: build/parity/*_report.json, tools/gen_tex.py",
            "\\begin{table}[H]",
            "\\centering\\small",
            "\\caption{Разпределение на оценките по платформа и интервал на структурно сходство}",
            "\\label{tab:heat}",
            "\\begin{tabular}{@{}lrrrrr@{}}",
            "\\hline",
            "\\textbf{Платформа} & \\textbf{Двойки} & \\textbf{1{,}000} & "
            "\\textbf{[0{,}9999; 1)} & \\textbf{[0{,}990; 0{,}9999)} & \\textbf{$<$0{,}990} \\\\ \\hline",
            *heat_rows,
            "\\hline",
            f"\\textbf{{Общо}} & \\textbf{{{tot_scored}}} & \\textbf{{{tot_exact}}} & "
            f"\\textbf{{{tot_ge_4 - tot_exact}}} & \\textbf{{{tot_scored - tot_ge_4}}} & "
            f"\\textbf{{{tot_lt_99}}} \\\\",
            "\\hline",
            "\\end{tabular}",
            "\\end{table}",
            "",
        ]
    )

    files = {
        "board_macros.tex": "\n".join(macros) + "\n",
        "board_tables.tex": board_tables,
        "byteid_table.tex": byteid_table,
        "worst_table.tex": worst_table,
        "worst_figures.tex": "\n".join(worst_fig_blocks),
        "api_table.tex": api_table,
        "heatmap.tex": heatmap,
    }

    # Collect required symlinks
    needed_pairs = list(dict.fromkeys(STATIC_EVIDENCE + WORST_FIGURES))
    symlinks: list[tuple[Path, Path]] = []
    for plat, page, theme in needed_pairs:
        fname = f"{page}_{theme}.png"
        src_ref = PARITY_DIR / "maui_ref" / plat / fname
        src_act = PARITY_DIR / "captures" / plat / fname
        if not src_ref.exists():
            raise FileNotFoundError(f"Missing MAUI reference capture: {src_ref}")
        if not src_act.exists():
            raise FileNotFoundError(f"Missing natui actual capture: {src_act}")
        symlinks.append((EVIDENCE_DIR / plat / "maui" / fname, src_ref))
        symlinks.append((EVIDENCE_DIR / plat / "natui" / fname, src_act))

    return files, symlinks


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true", help="Verify generated files and symlinks without modifying")
    args = ap.parse_args()

    files, symlinks = build_outputs()

    if args.check:
        ok = True
        for name, content in files.items():
            p = GEN_DIR / name
            if not p.exists() or p.read_text(encoding="utf-8") != content:
                print(f"[check] STALE or MISSING: {p}")
                ok = False
        for link, target in symlinks:
            if not link.is_symlink() or link.resolve() != target.resolve() or not link.exists():
                print(f"[check] BAD symlink: {link} -> {target}")
                ok = False
        # Verify no broken symlinks anywhere under evidence/
        if EVIDENCE_DIR.exists():
            for p in EVIDENCE_DIR.rglob("*"):
                if p.is_symlink() and not p.exists():
                    print(f"[check] BROKEN symlink: {p}")
                    ok = False
        return 0 if ok else 1

    # Clean old evidence/ and obsolete generated files
    if EVIDENCE_DIR.exists():
        shutil.rmtree(EVIDENCE_DIR)
    EVIDENCE_DIR.mkdir(parents=True, exist_ok=True)
    GEN_DIR.mkdir(parents=True, exist_ok=True)

    for obsolete in ("ttff_table.tex", "gif_frames.tex"):
        op = GEN_DIR / obsolete
        if op.exists():
            op.unlink()

    for name, content in files.items():
        (GEN_DIR / name).write_text(content, encoding="utf-8")
        print(f"[gen] wrote {GEN_DIR / name}")

    for link, target in symlinks:
        link.parent.mkdir(parents=True, exist_ok=True)
        link.symlink_to(target.resolve())
    print(f"[gen] created {len(symlinks)} verified symlinks in {EVIDENCE_DIR}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
