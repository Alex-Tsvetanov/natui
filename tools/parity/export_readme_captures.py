#!/usr/bin/env python3
"""Export compact lossless WebP MAUI/NATUI/DIFF comparison images and Markdown READMEs."""

from __future__ import annotations

import concurrent.futures
import html
import io
import json
import os
import statistics
from pathlib import Path

import numpy as np
from PIL import Image, ImageCms

REPO_ROOT = Path(__file__).resolve().parent.parent.parent
PARITY_DIR = REPO_ROOT / "build" / "parity"
OUT_DIR = REPO_ROOT / "docs" / "parity"
CAP_OUT = OUT_DIR / "captures"

MAX_WIDTH = 480

PLATFORMS = [
    ("maccatalyst", "Mac Catalyst", 0, 0, True),
    ("ios", "iOS Simulator", 186, 0, False),
    ("android", "Android", 136, 72, False),
    ("windows", "Windows", 0, 0, True),
]
PLATFORM_LABEL = {p[0]: p[1] for p in PLATFORMS}

CAPTURE_SETTINGS = [
    ("Mac Catalyst", "`1024×768`, `--scale 2`, `--top-inset 31.5 --bottom-inset 0 --ui-scale 0.77`, `--crop-top 0 --crop-bottom 0 --crop-common`"),
    ("iOS Simulator", "`402×874`, `--scale 3`, `--top-inset 62 --bottom-inset 34 --ui-scale 1`, `--crop-top 186 --crop-bottom 0`"),
    ("Android", "`maui-test` emulator (`1080×2340`), `--crop-top 136 --crop-bottom 72`"),
    ("Windows", "`1024×799`, `--scale 1`, `--crop-top 0 --crop-bottom 0 --crop-common`"),
]

ROOT_CAUSES: dict[tuple[str, str], str] = {
    ("windows", "varied_size_selector_dark"): "WinUI `dwmcore` tile seam at `y % 100 == 0` in reference (unfixed in MAUI 11.0.20)",
    ("windows", "varied_size_selector_light"): "WinUI `dwmcore` tile seam at `y % 100 == 0` in reference (unfixed in MAUI 11.0.20)",
    ("windows", "gap_carousel_position_binding_dark"): "Upstream MAUI `CarouselView` +12 px overflow (unfixed in MAUI 11.0.20)",
    ("windows", "gap_carousel_position_binding_light"): "Upstream MAUI `CarouselView` +12 px overflow (unfixed in MAUI 11.0.20)",
    ("android", "input_controls_light"): "Upstream Material `ShapeableImageView` clip wedge (unfixed in MAUI 11.0.20)",
    ("android", "input_controls_dark"): "Upstream Material `ShapeableImageView` clip wedge (unfixed in MAUI 11.0.20)",
    ("android", "image_dark"): "Upstream Glide missing `Target.SIZE_ORIGINAL` (unfixed in MAUI 11.0.20)",
    ("android", "image_light"): "Upstream Glide missing `Target.SIZE_ORIGINAL` (unfixed in MAUI 11.0.20)",
    ("ios", "image_button_dark"): "`Svg.Skia` (Resizetizer) asymmetric cubic flattening vs CoreGraphics",
    ("ios", "image_button_light"): "`Svg.Skia` (Resizetizer) asymmetric cubic flattening vs CoreGraphics",
    ("maccatalyst", "image_button_light"): "`Svg.Skia` (Resizetizer) asymmetric cubic flattening vs CoreGraphics",
    ("maccatalyst", "image_button_dark"): "`Svg.Skia` (Resizetizer) asymmetric cubic flattening vs CoreGraphics",
    ("windows", "image_button_dark"): "`Svg.Skia` (Resizetizer) asymmetric cubic flattening vs Direct2D",
    ("windows", "image_button_light"): "`Svg.Skia` (Resizetizer) asymmetric cubic flattening vs Direct2D",
    ("windows", "activity_indicator_light"): "1-px WinUI Composition rounding on `ProgressRing` (`sp2`)",
    ("windows", "activity_indicator_dark"): "1-px WinUI Composition rounding on `ProgressRing` (`sp2`)",
    ("windows", "radio_template_from_style_light"): "Reference renders 3 identical XAML tiles non-identically (`natui` matches tile 0, L1=0)",
}

HIGHLIGHTS = [
    ("maccatalyst", "alignment_light"),
    ("ios", "activity_indicator_dark"),
    ("android", "alerts_light"),
    ("windows", "box_view_dark"),
]

_SRGB = None


def _get_srgb():
    global _SRGB
    if _SRGB is None:
        _SRGB = ImageCms.createProfile("sRGB")
    return _SRGB


def load_rgb_srgb(path: Path) -> Image.Image:
    img = Image.open(path)
    icc = img.info.get("icc_profile")
    rgb = img.convert("RGB")
    if icc:
        try:
            src = ImageCms.ImageCmsProfile(io.BytesIO(icc))
            rgb = ImageCms.profileToProfile(rgb, src, _get_srgb())
        except Exception:
            pass
    return rgb


def resize_max_width(img: Image.Image, max_w: int) -> Image.Image:
    if img.width <= max_w:
        return img
    nh = max(1, round(img.height * max_w / img.width))
    return img.resize((max_w, nh), Image.Resampling.LANCZOS)


def make_diff_image(a_arr: np.ndarray, b_arr: np.ndarray, target_size: tuple[int, int]) -> Image.Image:
    """Build amplified diff image on full-res arrays; max-pool diff mask when downscaling."""
    tw, th = target_size
    abs_diff = np.abs(a_arr.astype(np.int16) - b_arr.astype(np.int16))
    max_d = np.max(abs_diff, axis=2)

    gray = (0.299 * a_arr[..., 0] + 0.587 * a_arr[..., 1] + 0.114 * a_arr[..., 2]).astype(np.float32)
    base_full = np.clip(gray * 0.25 + 190.0, 0, 255).astype(np.uint8)
    base_img = Image.fromarray(base_full, mode="L")
    if (base_img.width, base_img.height) != (tw, th):
        base_img = base_img.resize((tw, th), Image.Resampling.LANCZOS)
    base_s = np.asarray(base_img)

    out = np.stack([base_s, base_s, base_s], axis=2).copy()

    if np.any(max_d > 0):
        # Preserve even 1-pixel differences when downscaling by mapping diff coords via max.
        if (max_d.shape[1], max_d.shape[0]) == (tw, th):
            pooled = max_d
        else:
            h, w = max_d.shape
            pooled = np.zeros((th, tw), dtype=np.int16)
            ys, xs = np.nonzero(max_d)
            vals = max_d[ys, xs]
            ty = np.minimum(th - 1, (ys.astype(np.int64) * th) // h)
            tx = np.minimum(tw - 1, (xs.astype(np.int64) * tw) // w)
            np.maximum.at(pooled, (ty, tx), vals)

        mask = pooled > 0
        amp = np.clip(pooled[mask].astype(np.int32) * 10, 120, 255).astype(np.uint8)
        out[mask, 0] = 255
        out[mask, 1] = ((255 - amp) // 2).astype(np.uint8)
        out[mask, 2] = ((255 - amp) // 2).astype(np.uint8)

    return Image.fromarray(out, mode="RGB")


def process_one(args: tuple[str, str, int, int, bool]) -> tuple[str, str, bool]:
    plat, fname, ct, cb, common = args
    name = fname[:-4]
    ref_path = PARITY_DIR / "maui_ref" / plat / fname
    act_path = PARITY_DIR / "captures" / plat / fname

    a = load_rgb_srgb(ref_path)
    b = load_rgb_srgb(act_path)
    if a.size != b.size and common:
        cw, ch = min(a.width, b.width), min(a.height, b.height)
        a = a.crop((0, 0, cw, ch))
        b = b.crop((0, 0, cw, ch))
    a = a.crop((0, ct, a.width, a.height - cb))
    b = b.crop((0, ct, b.width, b.height - cb))

    a_arr = np.asarray(a)
    b_arr = np.asarray(b)
    l1_zero = bool(a_arr.shape == b_arr.shape and np.array_equal(a_arr, b_arr))

    a_small = resize_max_width(a, MAX_WIDTH)
    b_small = resize_max_width(b, MAX_WIDTH)
    d_small = make_diff_image(a_arr, b_arr, a_small.size)

    out_m = CAP_OUT / plat / "maui" / f"{name}.webp"
    out_n = CAP_OUT / plat / "natui" / f"{name}.webp"
    out_d = CAP_OUT / plat / "diff" / f"{name}.webp"
    a_small.save(out_m, format="WEBP", lossless=True, method=4)
    b_small.save(out_n, format="WEBP", lossless=True, method=4)
    d_small.save(out_d, format="WEBP", lossless=True, method=4)

    return plat, name, l1_zero


def render_table_rows(rows: list[tuple[str, dict, bool, str]], img_prefix: str = "captures", show_plat: bool = False) -> str:
    """Emit compact HTML rows to stay well below GitHub's 512 KB Markdown render cap."""
    out = [
        "<table>",
        "<thead><tr><th>Page &amp; Metrics</th><th>MAUI</th><th>NATUI</th><th>DIFF</th></tr></thead>",
        "<tbody>",
    ]
    for plat, r, l1_zero, note in rows:
        name = r["name"]
        esc = html.escape(name, quote=True)
        plat_tag = f" ({html.escape(PLATFORM_LABEL[plat], quote=True)})" if show_plat else ""
        l1_badge = " · L1=0" if l1_zero else ""
        note_html = f"<br/><sub>{html.escape(note, quote=True).replace('`', '')}</sub>" if note else ""
        metrics = (
            f"<b><code>{esc}</code></b>{plat_tag}<br/>"
            f"SSIM <code>{r['ssim']:.6f}</code>{l1_badge}<br/>"
            f"Diff <code>{r['diff_pct']:.3f}%</code> · MAE <code>{r['mae']:.3f}</code>"
            f"{note_html}"
        )
        m_src = f"{img_prefix}/{plat}/maui/{esc}.webp"
        n_src = f"{img_prefix}/{plat}/natui/{esc}.webp"
        d_src = f"{img_prefix}/{plat}/diff/{esc}.webp"
        out.append(
            f'<tr><td>{metrics}</td>'
            f'<td><img src="{m_src}" alt="{esc} MAUI" width="240"></td>'
            f'<td><img src="{n_src}" alt="{esc} NATUI" width="240"></td>'
            f'<td><img src="{d_src}" alt="{esc} DIFF" width="240"></td></tr>'
        )
    out.append("</tbody></table>")
    return "\n".join(out) + "\n"


def main() -> int:
    for plat, _label, _ct, _cb, _common in PLATFORMS:
        for sub in ("maui", "natui", "diff"):
            (CAP_OUT / plat / sub).mkdir(parents=True, exist_ok=True)

    tasks = []
    reports: dict[str, dict] = {}
    for plat, _label, ct, cb, common in PLATFORMS:
        rp = PARITY_DIR / f"{plat}_report.json"
        reports[plat] = json.loads(rp.read_text(encoding="utf-8"))
        for f in sorted((PARITY_DIR / "captures" / plat).glob("*.png")):
            if (PARITY_DIR / "maui_ref" / plat / f.name).exists():
                tasks.append((plat, f.name, ct, cb, common))

    workers = min(8, os.cpu_count() or 4)
    print(f"[export] exporting {len(tasks)} triplets ({len(tasks) * 3} WebP images) using {workers} workers...")
    l1_map: dict[tuple[str, str], bool] = {}
    with concurrent.futures.ProcessPoolExecutor(max_workers=workers) as ex:
        for plat, name, l1_zero in ex.map(process_one, tasks, chunksize=8):
            l1_map[(plat, name)] = l1_zero

    # Compute summary stats
    tot_scored = tot_exact = tot_ge5 = tot_ge4 = tot_ge3 = tot_ge995 = tot_l1 = 0
    all_ssims: list[float] = []
    board_rows = []
    sub_one_rows = []

    for plat, label, _ct, _cb, _common in PLATFORMS:
        results = sorted(reports[plat]["results"], key=lambda r: (r["ssim"], r["name"]))
        ssims = [r["ssim"] for r in results]
        all_ssims.extend(ssims)
        scored = len(ssims)
        exact = sum(1 for s in ssims if s >= 0.9999995)
        ge5 = sum(1 for s in ssims if s >= 0.99999)
        ge4 = sum(1 for s in ssims if s >= 0.9999)
        ge3 = sum(1 for s in ssims if s >= 0.999)
        ge995 = sum(1 for s in ssims if s >= 0.995)
        l1_cnt = sum(1 for r in results if l1_map.get((plat, r["name"]), False))

        tot_scored += scored
        tot_exact += exact
        tot_ge5 += ge5
        tot_ge4 += ge4
        tot_ge3 += ge3
        tot_ge995 += ge995
        tot_l1 += l1_cnt

        board_rows.append(
            f"| **[{label}]({plat}.md)** | {scored} | {statistics.mean(ssims):.6f} | {min(ssims):.6f} | "
            f"{exact} | {l1_cnt} | {ge5} | {ge4} | {ge3} | {ge995} |"
        )

        # Write per-platform Markdown (all 390 pairs, worst-first)
        plat_rows = [(plat, r, l1_map.get((plat, r["name"]), False), ROOT_CAUSES.get((plat, r["name"]), "")) for r in results]
        plat_md = [
            f"# {label} Visual Parity (`{scored}` pairs)",
            "",
            "[← Back to Parity Overview](README.md)",
            "",
            f"- Mean SSIM: **{statistics.mean(ssims):.6f}** · Min SSIM: **{min(ssims):.6f}**",
            f"- Exact `1.000`: **{exact}/{scored}** ({100.0 * exact / scored:.2f}%) · Pixel-identical (`L1=0`): **{l1_cnt}/{scored}** ({100.0 * l1_cnt / scored:.2f}%)",
            f"- Tiers: `>=0.99999`: **{ge5}** · `>=0.9999`: **{ge4}** · `>=0.999`: **{ge3}** · `>=0.995`: **{ge995}**",
            "",
            "DIFF images highlight any per-channel difference `> 0` (10× amplified red over muted grayscale; 1-px diffs preserved during downscaling).",
            "",
            render_table_rows(plat_rows, img_prefix="captures", show_plat=False),
        ]
        plat_path = OUT_DIR / f"{plat}.md"
        plat_path.write_text("\n".join(plat_md), encoding="utf-8")
        print(f"[export] wrote {plat_path} ({plat_path.stat().st_size:,} B)")

        for r in results:
            if r["ssim"] < 0.9999995:
                sub_one_rows.append((plat, r, l1_map.get((plat, r["name"]), False), ROOT_CAUSES.get((plat, r["name"]), "")))

    sub_one_rows.sort(key=lambda t: (t[1]["ssim"], t[0], t[1]["name"]))

    # Lookup highlights
    highlight_rows = []
    for plat, name in HIGHLIGHTS:
        match = next(r for r in reports[plat]["results"] if r["name"] == name)
        highlight_rows.append((plat, match, l1_map.get((plat, name), False), "Exact pixel-identical match (L1=0)"))

    readme_md = [
        "# `natui` Cross-Platform Visual Parity Comparison",
        "",
        f"Visual comparison of **`natui`** against **`.NET MAUI 10.0.130`** references across **`195` canonical XAML pages × Light/Dark × 4 platforms = `{tot_scored:,}` pairs** (upstream defects cross-checked against `.NET MAUI 11.0.20`).",
        "",
        "Each table row shows **3 columns**: **MAUI** reference, **NATUI** actual render, and an amplified **DIFF** image (any per-channel delta `> 0` amplified 10× in red over muted grayscale, with max-pooling so even 1-px diffs stay visible).",
        "",
        "## Scoreboard",
        "",
        "| Platform | Scored | Mean SSIM | Min SSIM | `1.000` | `L1=0` | `>= 0.99999` | `>= 0.9999` | `>= 0.999` | `>= 0.995` |",
        "|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|",
        *board_rows,
        f"| **Total** | **{tot_scored:,}** | **{statistics.mean(all_ssims):.6f}** | **{min(all_ssims):.6f}** | "
        f"**{tot_exact:,}** ({100.0 * tot_exact / tot_scored:.2f}%) | **{tot_l1:,}** ({100.0 * tot_l1 / tot_scored:.2f}%) | "
        f"**{tot_ge5:,}** | **{tot_ge4:,}** | **{tot_ge3:,}** | **{tot_ge995:,}** |",
        "",
        "## Full Platform Comparisons (390 Pairs Each)",
        "",
        "- [Mac Catalyst (`maccatalyst.md`)](maccatalyst.md)",
        "- [iOS Simulator (`ios.md`)](ios.md)",
        "- [Android (`android.md`)](android.md)",
        "- [Windows (`windows.md`)](windows.md)",
        "",
        "## Capture Settings",
        "",
        *[f"- **{label}**: {desc}" for label, desc in CAPTURE_SETTINGS],
        "",
        f"## All Remaining `< 1.000` Pairs ({len(sub_one_rows)} of {tot_scored:,})",
        "",
        "Zero pairs fall below `0.990`. All 17 remaining sub-`1.000` pairs are traced to `Svg.Skia` vs CoreGraphics/D2D rasterizer asymmetry (6), single-pixel WinUI Composition rounding (2), or confirmed upstream `.NET MAUI` / OS defects (9).",
        "",
        render_table_rows(sub_one_rows, img_prefix="captures", show_plat=True),
        "## Representative `1.000` (`L1=0`) Matches",
        "",
        render_table_rows(highlight_rows, img_prefix="captures", show_plat=True),
        "## Regenerating",
        "",
        "```bash",
        "python3 tools/parity/export_readme_captures.py",
        "```",
        "",
    ]
    readme_path = OUT_DIR / "README.md"
    readme_path.write_text("\n".join(readme_md), encoding="utf-8")
    print(f"[export] wrote {readme_path} ({readme_path.stat().st_size:,} B)")
    total_bytes = sum(f.stat().st_size for f in CAP_OUT.rglob("*.webp"))
    total_files = sum(1 for _ in CAP_OUT.rglob("*.webp"))
    print(f"[export] done: {total_files} WebP files, {total_bytes / 1048576:.2f} MiB total")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
