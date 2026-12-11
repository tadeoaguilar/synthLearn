#!/usr/bin/env python3
"""Plot a filter's frequency response (CSV from render_filter) as an SVG (no third-party packages).

Usage:  python3 tools/plot_response.py response.csv [output.svg]
        default output: <input>.svg -> open in a browser

The CSV has columns hz, measured_db, theory_db (render_filter response ...).
Blue: measured (FFT of the impulse response). Dashed orange: theory.
The x axis is logarithmic: every octave gets the same width, as the ear hears it.
Lesson: docs/lessons/07-filters.md
"""
import csv
import math
import sys
from pathlib import Path

WIDTH, HEIGHT, MARGIN = 1000, 450, 55
TOP_DB, FLOOR_DB = 30.0, -60.0
LOW_HZ = 20.0


def main() -> int:
    if len(sys.argv) < 2:
        print(__doc__)
        return 1
    src = Path(sys.argv[1])
    dst = Path(sys.argv[2]) if len(sys.argv) > 2 else src.with_suffix(".svg")

    lines = src.read_text().splitlines()
    title = lines[0].lstrip("# ") if lines and lines[0].startswith("#") else src.name
    rows = list(csv.DictReader(line for line in lines if not line.startswith("#")))
    hz = [float(r["hz"]) for r in rows]
    measured = [float(r["measured_db"]) for r in rows]
    theory = [float(r["theory_db"]) for r in rows]
    high_hz = hz[-1]

    plot_w, plot_h = WIDTH - 2 * MARGIN, HEIGHT - 2 * MARGIN
    def x(f): return MARGIN + plot_w * math.log(f / LOW_HZ) / math.log(high_hz / LOW_HZ)
    def y(level): return MARGIN + plot_h * (TOP_DB - max(FLOOR_DB, min(TOP_DB, level))) / (TOP_DB - FLOOR_DB)

    grid = []
    for level in range(int(TOP_DB), int(FLOOR_DB) - 1, -10):
        colour = "#999" if level == 0 else "#ddd"
        grid.append(f'<line x1="{MARGIN}" y1="{y(level):.1f}" x2="{WIDTH - MARGIN}" y2="{y(level):.1f}" stroke="{colour}"/>'
                    f'<text x="{MARGIN - 8}" y="{y(level) + 4:.1f}" text-anchor="end">{level}</text>')
    for f, label in [(20, "20"), (50, "50"), (100, "100"), (200, "200"), (500, "500"), (1000, "1k"),
                     (2000, "2k"), (5000, "5k"), (10000, "10k"), (20000, "20k")]:
        if f <= high_hz:
            grid.append(f'<line x1="{x(f):.1f}" y1="{MARGIN}" x2="{x(f):.1f}" y2="{HEIGHT - MARGIN}" stroke="#eee"/>'
                        f'<text x="{x(f):.1f}" y="{HEIGHT - 35}" text-anchor="middle">{label}</text>')

    def polyline(values, style):
        points = " ".join(f"{x(f):.1f},{y(v):.1f}" for f, v in zip(hz, values) if f >= LOW_HZ)
        return f'<polyline points="{points}" fill="none" {style}/>'

    svg = f"""<svg xmlns="http://www.w3.org/2000/svg" width="{WIDTH}" height="{HEIGHT}"
     font-family="sans-serif" font-size="12">
  <rect width="100%" height="100%" fill="white"/>
  {''.join(grid)}
  <text x="{WIDTH / 2}" y="25" text-anchor="middle">{title}</text>
  <text x="{WIDTH / 2}" y="{HEIGHT - 12}" text-anchor="middle">frequency (Hz, log scale). blue: measured, dashed orange: theory</text>
  <text x="15" y="{HEIGHT / 2}" transform="rotate(-90 15 {HEIGHT / 2})" text-anchor="middle">gain (dB)</text>
  {polyline(measured, 'stroke="#2a6fdb" stroke-width="2"')}
  {polyline(theory, 'stroke="#f08a24" stroke-width="1.5" stroke-dasharray="5 4"')}
</svg>
"""
    dst.write_text(svg)
    print(f"wrote {dst}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
