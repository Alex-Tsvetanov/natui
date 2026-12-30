#!/usr/bin/env python3
"""Score rendered natui PNG captures against MAUI reference captures using SSIM + pixel diff%."""

import argparse
import html
import io
import json
import os
import statistics
import sys
import numpy as np
from PIL import Image, ImageCms

SRGB_PROFILE = ImageCms.createProfile("sRGB")


def load_rgb_srgb(path: str) -> Image.Image:
    """Open PNG and convert any embedded ICC profile (e.g. Display P3) to standard sRGB."""
    img = Image.open(path)
    icc = img.info.get("icc_profile")
    rgb = img.convert("RGB")
    if icc:
        try:
            src = ImageCms.ImageCmsProfile(io.BytesIO(icc))
            rgb = ImageCms.profileToProfile(rgb, src, SRGB_PROFILE)
        except Exception:
            pass
    return rgb


def compute_ssim_luma(img_a: np.ndarray, img_b: np.ndarray, win_size: int = 11) -> float:
    """Compute mean SSIM over luminance channel (Wang et al. 2004, uniform 11x11 box or Gaussian)."""
    a = img_a.astype(np.float64)
    b = img_b.astype(np.float64)
    if a.ndim == 3:
        a = 0.299 * a[..., 0] + 0.587 * a[..., 1] + 0.114 * a[..., 2]
    if b.ndim == 3:
        b = 0.299 * b[..., 0] + 0.587 * b[..., 1] + 0.114 * b[..., 2]

    # Downsample 2x once (2048x1472 -> 1024x736) for fast, stable 11x11 windowed SSIM
    h2 = (min(a.shape[0], b.shape[0]) // 2) * 2
    w2 = (min(a.shape[1], b.shape[1]) // 2) * 2
    a = a[:h2, :w2]
    b = b[:h2, :w2]
    a = 0.25 * (a[0::2, 0::2] + a[0::2, 1::2] + a[1::2, 0::2] + a[1::2, 1::2])
    b = 0.25 * (b[0::2, 0::2] + b[0::2, 1::2] + b[1::2, 0::2] + b[1::2, 1::2])

    # Integral image box filter of size win_size x win_size
    def box_blur(x: np.ndarray, k: int) -> np.ndarray:
        pad = k // 2
        xp = np.pad(x, ((pad + 1, pad), (pad + 1, pad)), mode="edge")
        cs = xp.cumsum(axis=0).cumsum(axis=1)
        h, w = x.shape
        return (cs[k : k + h, k : k + w] - cs[0:h, k : k + w] - cs[k : k + h, 0:w] + cs[0:h, 0:w]) / (k * k)

    mu_a = box_blur(a, win_size)
    mu_b = box_blur(b, win_size)
    mu_a2 = mu_a * mu_a
    mu_b2 = mu_b * mu_b
    mu_ab = mu_a * mu_b

    sig_a2 = np.maximum(0.0, box_blur(a * a, win_size) - mu_a2)
    sig_b2 = np.maximum(0.0, box_blur(b * b, win_size) - mu_b2)
    sig_ab = box_blur(a * b, win_size) - mu_ab

    c1 = (0.01 * 255.0) ** 2
    c2 = (0.03 * 255.0) ** 2
    num = (2.0 * mu_ab + c1) * (2.0 * sig_ab + c2)
    den = (mu_a2 + mu_b2 + c1) * (sig_a2 + sig_b2 + c2)
    ssim_map = num / den
    return float(np.mean(ssim_map))


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--platform", default="maccatalyst")
    ap.add_argument("--actual-dir", default="build/parity/captures")
    ap.add_argument("--ref-dir", default="")
    ap.add_argument("--crop-top", type=int, default=64, help="Ignore top N px (Mac Catalyst window chrome)")
    ap.add_argument("--crop-bottom", type=int, default=0, help="Ignore bottom N px (e.g. iOS home indicator)")
    ap.add_argument(
        "--crop-common",
        action="store_true",
        help="Crop differing image sizes to their common top-left box instead of resizing",
    )
    ap.add_argument("--threshold", type=int, default=12, help="Per-channel RGB tolerance for diff pct")
    ap.add_argument("--out-json", default="build/parity/wave01_report.json")
    ap.add_argument("--out-md", default="build/parity/wave01_report.md")
    ap.add_argument("--out-visual-md", default="", help="Optional side-by-side visual capture Markdown path")
    ap.add_argument("--visual-crop-dir", default="", help="Optional dir to save cropped ref/actual PNGs matching SSIM region")
    ap.add_argument("--img-width", type=int, default=320, help="Thumbnail width px in visual Markdown")
    args = ap.parse_args()

    ref_dir = args.ref_dir or f".reference/maui-reference/captures/{args.platform}"
    actual_files = sorted(f for f in os.listdir(args.actual_dir) if f.endswith(".png"))
    results = []
    pair_paths = {}
    cropped_pair_paths = {}
    missing_ref = []

    crop_ref_dir = ""
    crop_act_dir = ""
    if args.visual_crop_dir and args.out_visual_md:
        crop_ref_dir = os.path.join(args.visual_crop_dir, "ref")
        crop_act_dir = os.path.join(args.visual_crop_dir, "actual")
        os.makedirs(crop_ref_dir, exist_ok=True)
        os.makedirs(crop_act_dir, exist_ok=True)

    for fname in actual_files:
        act_path = os.path.join(args.actual_dir, fname)
        ref_path = os.path.join(ref_dir, fname)
        if not os.path.exists(ref_path):
            missing_ref.append(fname)
            continue

        act_img = load_rgb_srgb(act_path)
        ref_img = load_rgb_srgb(ref_path)
        if act_img.size != ref_img.size:
            if args.crop_common:
                cw = min(act_img.width, ref_img.width)
                ch = min(act_img.height, ref_img.height)
                act_img = act_img.crop((0, 0, cw, ch))
                ref_img = ref_img.crop((0, 0, cw, ch))
            else:
                act_img = act_img.resize(ref_img.size, Image.Resampling.BILINEAR)

        y0 = max(0, args.crop_top)
        y1_act = act_img.height - max(0, args.crop_bottom)
        y1_ref = ref_img.height - max(0, args.crop_bottom)
        act_arr = np.asarray(act_img)[y0:y1_act, :, :]
        ref_arr = np.asarray(ref_img)[y0:y1_ref, :, :]

        ssim = compute_ssim_luma(act_arr, ref_arr)
        max_ch_diff = np.max(np.abs(act_arr.astype(np.int16) - ref_arr.astype(np.int16)), axis=2)
        diff_pct = float(np.mean(max_ch_diff > args.threshold) * 100.0)
        mae = float(np.mean(np.abs(act_arr.astype(np.float32) - ref_arr.astype(np.float32))))

        name = fname[:-4]
        pair_paths[name] = (ref_path, act_path)
        if crop_ref_dir and crop_act_dir:
            crop_ref_path = os.path.join(crop_ref_dir, fname)
            crop_act_path = os.path.join(crop_act_dir, fname)
            ref_img.crop((0, y0, ref_img.width, y1_ref)).save(crop_ref_path, compress_level=1)
            act_img.crop((0, y0, act_img.width, y1_act)).save(crop_act_path, compress_level=1)
            cropped_pair_paths[name] = (crop_ref_path, crop_act_path)
        results.append(
            {
                "name": name,
                "ssim": round(ssim, 6),
                "diff_pct": round(diff_pct, 3),
                "mae": round(mae, 3),
            }
        )

    results.sort(key=lambda r: r["ssim"])
    ssims = [r["ssim"] for r in results]
    summary = {
        "platform": args.platform,
        "count": len(results),
        "missing_ref": missing_ref,
        "mean_ssim": round(statistics.mean(ssims), 6) if ssims else 0.0,
        "median_ssim": round(statistics.median(ssims), 6) if ssims else 0.0,
        "min_ssim": min(ssims) if ssims else 0.0,
        "max_ssim": max(ssims) if ssims else 0.0,
        "ge_098": sum(1 for s in ssims if s >= 0.98),
        "ge_095": sum(1 for s in ssims if s >= 0.95),
        "ge_090": sum(1 for s in ssims if s >= 0.90),
        "lt_090": sum(1 for s in ssims if s < 0.90),
        "results": results,
    }

    os.makedirs(os.path.dirname(args.out_json) or ".", exist_ok=True)
    with open(args.out_json, "w", encoding="utf-8") as f:
        json.dump(summary, f, indent=2)

    os.makedirs(os.path.dirname(args.out_md) or ".", exist_ok=True)
    with open(args.out_md, "w", encoding="utf-8") as f:
        f.write(f"# Parity Report ({args.platform})\n\n")
        f.write(
            f"- Scored pairs: **{summary['count']}** (missing reference: {len(missing_ref)})\n"
            f"- Mean SSIM: **{summary['mean_ssim']:.4f}** | Median SSIM: **{summary['median_ssim']:.4f}**\n"
            f"- Tiers: >=0.98: **{summary['ge_098']}**, >=0.95: **{summary['ge_095']}**, "
            f">=0.90: **{summary['ge_090']}**, <0.90: **{summary['lt_090']}**\n"
        )
        if args.out_visual_md:
            vis_rel = os.path.relpath(os.path.abspath(args.out_visual_md), os.path.dirname(os.path.abspath(args.out_md))).replace(os.sep, "/")
            f.write(f"- Visual side-by-side captures: [{os.path.basename(args.out_visual_md)}]({vis_rel})\n")
        f.write("\n## Worst-First Table\n\n| Page | SSIM | Diff % | MAE |\n|---|---:|---:|---:|\n")
        for r in results:
            f.write(f"| `{r['name']}` | {r['ssim']:.4f} | {r['diff_pct']:.2f}% | {r['mae']:.2f} |\n")

    if args.out_visual_md:
        vis_dir = os.path.dirname(os.path.abspath(args.out_visual_md))
        os.makedirs(vis_dir, exist_ok=True)

        def rel_posix(target: str) -> str:
            return os.path.relpath(os.path.abspath(target), vis_dir).replace(os.sep, "/")

        def write_visual_section(fh, title: str, rows: list) -> None:
            fh.write(f"## {title} ({len(rows)})\n\n")
            if not rows:
                fh.write("_None._\n\n")
                return
            fh.write(
                '<table style="width: 100%; table-layout: fixed; border-collapse: collapse;">\n'
                "  <colgroup>\n"
                '    <col style="width: 24%;" />\n'
                '    <col style="width: 38%;" />\n'
                '    <col style="width: 38%;" />\n'
                "  </colgroup>\n"
                "  <thead>\n"
                "    <tr>\n"
                '      <th align="left" width="24%">Page &amp; Metrics</th>\n'
                '      <th align="center" width="38%">MAUI Reference</th>\n'
                '      <th align="center" width="38%">natui Actual</th>\n'
                "    </tr>\n"
                "  </thead>\n"
                "  <tbody>\n"
            )
            img_style = (
                f"width: 100%; max-width: {args.img_width}px; height: auto; display: block; "
                "border: 1px solid rgba(128, 128, 128, 0.35); border-radius: 4px;"
            )
            for r in rows:
                name = r["name"]
                esc_name = html.escape(name, quote=True)
                raw_ref_rel = rel_posix(pair_paths[name][0])
                raw_act_rel = rel_posix(pair_paths[name][1])
                if name in cropped_pair_paths:
                    vis_ref_rel = rel_posix(cropped_pair_paths[name][0])
                    vis_act_rel = rel_posix(cropped_pair_paths[name][1])
                    links_html = (
                        f'<a href="{html.escape(vis_ref_rel, quote=True)}">cropped ref</a> &middot; '
                        f'<a href="{html.escape(vis_act_rel, quote=True)}">cropped actual</a><br/>'
                        f'<a href="{html.escape(raw_ref_rel, quote=True)}">raw ref</a> &middot; '
                        f'<a href="{html.escape(raw_act_rel, quote=True)}">raw actual</a>'
                    )
                else:
                    vis_ref_rel = raw_ref_rel
                    vis_act_rel = raw_act_rel
                    links_html = (
                        f'<a href="{html.escape(raw_ref_rel, quote=True)}">ref</a> &middot; '
                        f'<a href="{html.escape(raw_act_rel, quote=True)}">actual</a>'
                    )
                metrics_html = (
                    f"<strong><code>{esc_name}</code></strong><br/>"
                    f"SSIM: <code>{r['ssim']:.4f}</code><br/>"
                    f"Diff: <code>{r['diff_pct']:.2f}%</code><br/>"
                    f"MAE: <code>{r['mae']:.2f}</code><br/>"
                    f"{links_html}"
                )
                ref_img_tag = (
                    f'<img src="{html.escape(vis_ref_rel, quote=True)}" alt="{esc_name} ref" '
                    f'width="{args.img_width}" style="{img_style}" />'
                )
                act_img_tag = (
                    f'<img src="{html.escape(vis_act_rel, quote=True)}" alt="{esc_name} actual" '
                    f'width="{args.img_width}" style="{img_style}" />'
                )
                fh.write(
                    "    <tr>\n"
                    f'      <td valign="top" style="word-break: break-word; overflow-wrap: anywhere;">{metrics_html}</td>\n'
                    f'      <td align="center" valign="top">{ref_img_tag}</td>\n'
                    f'      <td align="center" valign="top">{act_img_tag}</td>\n'
                    "    </tr>\n"
                )
            fh.write("  </tbody>\n</table>\n\n")

        needs_attention = [r for r in results if r["ssim"] < 0.90]
        passing = [r for r in results if r["ssim"] >= 0.90]
        crop_desc = (
            f"OS chrome cropped (`top={args.crop_top}px`, `bottom={args.crop_bottom}px` — exact SSIM region; derived PNGs in `{args.visual_crop_dir}`)"
            if crop_ref_dir
            else f"Uncropped captures (`crop_top={args.crop_top}px`, `crop_bottom={args.crop_bottom}px` used for SSIM)"
        )
        with open(args.out_visual_md, "w", encoding="utf-8") as f:
            f.write(f"# Visual Parity Captures ({args.platform})\n\n")
            f.write(
                f"- Scored pairs: **{summary['count']}** (missing reference: {len(missing_ref)})\n"
                f"- Mean SSIM: **{summary['mean_ssim']:.4f}** | Median SSIM: **{summary['median_ssim']:.4f}**\n"
                f"- Tiers: >=0.98: **{summary['ge_098']}**, >=0.95: **{summary['ge_095']}**, "
                f">=0.90: **{summary['ge_090']}**, <0.90: **{summary['lt_090']}**\n"
                f"- Visual view: {crop_desc}\n"
                f"- Reference dir: `{ref_dir}`\n"
                f"- Actual dir: `{args.actual_dir}`\n\n"
            )
            write_visual_section(f, "Needs Attention (SSIM < 0.90)", needs_attention)
            write_visual_section(f, "Passing Captures (SSIM >= 0.90)", passing)

    print(
        f"[score] pairs={summary['count']} mean_ssim={summary['mean_ssim']:.4f} "
        f"median_ssim={summary['median_ssim']:.4f} >=0.98:{summary['ge_098']} "
        f">=0.95:{summary['ge_095']} >=0.90:{summary['ge_090']} <0.90:{summary['lt_090']}"
    )
    print("[score] worst 10:")
    for r in results[:10]:
        print(f"  {r['name']:36s} ssim={r['ssim']:.4f} diff={r['diff_pct']:.2f}% mae={r['mae']:.2f}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
