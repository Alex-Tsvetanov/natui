#!/usr/bin/env python3
"""Generate a concise current-state parity dashboard at build/parity/PARITY_CAPTURES.md."""

from __future__ import annotations

import json
import statistics
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PARITY_DIR = ROOT / "build" / "parity"
OUT_MD = PARITY_DIR / "PARITY_CAPTURES.md"

PLATFORMS = [
    ("maccatalyst", "Mac Catalyst"),
    ("ios", "iOS Simulator"),
    ("android", "Android"),
    ("windows", "Windows"),
]

CAUSES: dict[tuple[str, str], str] = {
    ("maccatalyst", "header_footer_grid_horizontal_dark"): "Upstream MAUI HorizontalGrid header/footer bug",
    ("maccatalyst", "header_footer_grid_horizontal_light"): "Upstream MAUI HorizontalGrid header/footer bug",
    ("ios", "header_footer_grid_horizontal_dark"): "Upstream MAUI HorizontalGrid header/footer bug",
    ("ios", "header_footer_grid_horizontal_light"): "Upstream MAUI HorizontalGrid header/footer bug",
    ("android", "context_flyout_dark"): "Upstream MAUI WebView collapsed to 0 px",
    ("android", "context_flyout_light"): "Upstream MAUI WebView collapsed to 0 px",
    ("android", "hybrid_web_view_light"): "Missing HybridSamplePage asset (Chromium error page)",
    ("android", "hybrid_web_view_dark"): "Missing HybridSamplePage asset (Chromium error page)",
    ("windows", "grouping_no_templates_dark"): "Upstream MAUI literal ItemTemplateContext bug",
    ("windows", "grouping_no_templates_light"): "Upstream MAUI literal ItemTemplateContext bug",
    ("windows", "activity_indicator_light"): "WinUI ProgressRing Lottie blank in REF (5 active in XAML)",
    ("windows", "activity_indicator_dark"): "WinUI ProgressRing Lottie blank in REF (5 active in XAML)",
}


def main() -> None:
    rows: list[str] = []
    lt990_rows: list[str] = []
    all_vals: list[float] = []
    totals = {"pairs": 0, "eq1": 0, "ge99999": 0, "ge9999": 0, "ge999": 0, "ge995": 0}

    for key, label in PLATFORMS:
        report_path = PARITY_DIR / f"{key}_report.json"
        data = json.loads(report_path.read_text(encoding="utf-8"))["results"]
        vals = [float(r["ssim"]) for r in data]
        all_vals.extend(vals)
        s = {
            "pairs": len(vals),
            "mean": statistics.mean(vals),
            "min": min(vals),
            "eq1": sum(1 for v in vals if v >= 1.0 - 1e-12),
            "ge99999": sum(1 for v in vals if v >= 0.99999),
            "ge9999": sum(1 for v in vals if v >= 0.9999),
            "ge999": sum(1 for v in vals if v >= 0.999),
            "ge995": sum(1 for v in vals if v >= 0.995),
        }
        for k in totals:
            totals[k] += s[k]
        rows.append(
            f"| **{label}** | {s['pairs']} | {s['mean']:.6f} | {s['min']:.6f} | "
            f"{s['eq1']} | {s['ge99999']} | {s['ge9999']} | {s['ge999']} | {s['ge995']} | "
            f"[report]({key}_report.md) | [visual]({key}_visual.md) |"
        )
        for r in sorted((r for r in data if float(r["ssim"]) < 0.990), key=lambda x: float(x["ssim"])):
            name = r["name"]
            cause = CAUSES.get((key, name), "Unclassified")
            lt990_rows.append(f"| {label} | `{name}` | {float(r['ssim']):.4f} | {cause} |")

    overall_mean = statistics.mean(all_vals) if all_vals else 0.0
    overall_min = min(all_vals) if all_vals else 0.0
    pct = (totals["eq1"] / totals["pairs"] * 100.0) if totals["pairs"] else 0.0
    total_row = (
        f"| **Total** | **{totals['pairs']:,}** | **{overall_mean:.6f}** | **{overall_min:.6f}** | "
        f"**{totals['eq1']:,}** ({pct:.2f}%) | **{totals['ge99999']:,}** | **{totals['ge9999']:,}** | "
        f"**{totals['ge999']:,}** | **{totals['ge995']:,}** | — | — |"
    )

    lines = [
        "# natui Cross-Platform Visual Parity",
        "",
        "Current `natui` captures vs `.NET MAUI` references (`195` pages × Light/Dark × 4 platforms = `1,560` pairs).",
        "",
        "## Scoreboard",
        "",
        "| Platform | Scored | Mean SSIM | Min SSIM | 1.000 | >= 0.99999 | >= 0.9999 | >= 0.999 | >= 0.995 | Report | Visual |",
        "|---|---:|---:|---:|---:|---:|---:|---:|---:|---|---|",
        *rows,
        total_row,
        "",
    ]

    if lt990_rows:
        lines.extend([
            f"## Remaining `< 0.990` Pairs ({len(lt990_rows)})",
            "",
            "| Platform | Pair | SSIM | Cause |",
            "|---|---|---:|---|",
            *lt990_rows,
            "",
        ])

    lines.extend([
        "## Capture Settings",
        "",
        "- **Mac Catalyst**: `1024×768`, `--scale 2`, `--top-inset 31.5 --bottom-inset 0 --ui-scale 0.77`, scored `--crop-top 0 --crop-bottom 0 --crop-common`.",
        "- **iOS Simulator**: `402×874`, `--scale 3`, `--top-inset 62 --bottom-inset 34 --ui-scale 1`, scored `--crop-top 186 --crop-bottom 0`.",
        "- **Android**: `maui-test` emulator (`NATUI_PARITY_ASSETS=/data/local/tmp/natui-assets`), scored `--crop-top 136 --crop-bottom 72`.",
        "- **Windows**: `1024×799`, `--scale 1`, scored `--crop-top 0 --crop-bottom 0 --crop-common`.",
        "",
    ])

    OUT_MD.write_text("\n".join(lines), encoding="utf-8")
    print(
        f"Wrote {OUT_MD} ({len(lines) - 1} lines): total={totals['pairs']} mean={overall_mean:.6f} "
        f"min={overall_min:.6f} 1.000={totals['eq1']} >=0.99999={totals['ge99999']} "
        f">=0.9999={totals['ge9999']} >=0.999={totals['ge999']} >=0.995={totals['ge995']}"
    )


if __name__ == "__main__":
    main()
