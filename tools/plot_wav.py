#!/usr/bin/env python3
"""Plot the start of a 16-bit PCM .wav file as an SVG (no third-party packages).

Usage:  python3 tools/plot_wav.py sine.wav [milliseconds] [output.svg]
        defaults: 10 ms, <input>.svg  -> open the SVG in any browser

Each dot is one sample; the line between dots is only a guide for the eye.
Lesson: docs/lessons/01-sine-to-wav.md
"""
import struct
import sys
import wave
from pathlib import Path

WIDTH, HEIGHT, MARGIN = 1000, 400, 50


def main() -> int:
    if len(sys.argv) < 2:
        print(__doc__)
        return 1
    src = Path(sys.argv[1])
    ms = float(sys.argv[2]) if len(sys.argv) > 2 else 10.0
    dst = Path(sys.argv[3]) if len(sys.argv) > 3 else src.with_suffix(".svg")

    with wave.open(str(src), "rb") as w:
        if w.getsampwidth() != 2:
            print("only 16-bit PCM is supported")
            return 1
        rate, channels = w.getframerate(), w.getnchannels()
        frames = min(w.getnframes(), max(2, int(rate * ms / 1000)))
        raw = w.readframes(frames)

    # '<h' = little-endian int16; take the first channel only.
    ints = struct.unpack(f"<{frames * channels}h", raw)[::channels]
    samples = [s / 32767 for s in ints]

    plot_w, plot_h = WIDTH - 2 * MARGIN, HEIGHT - 2 * MARGIN
    def x(i): return MARGIN + plot_w * i / (len(samples) - 1)
    def y(v): return MARGIN + plot_h * (1 - v) / 2       # +1 at top, -1 at bottom

    points = " ".join(f"{x(i):.1f},{y(v):.1f}" for i, v in enumerate(samples))
    dots = "".join(f'<circle cx="{x(i):.1f}" cy="{y(v):.1f}" r="1.6"/>'
                   for i, v in enumerate(samples)) if len(samples) <= 1500 else ""

    svg = f"""<svg xmlns="http://www.w3.org/2000/svg" width="{WIDTH}" height="{HEIGHT}"
     font-family="sans-serif" font-size="12">
  <rect width="100%" height="100%" fill="white"/>
  <g stroke="#ccc">
    <line x1="{MARGIN}" y1="{y(0)}" x2="{WIDTH - MARGIN}" y2="{y(0)}"/>
    <line x1="{MARGIN}" y1="{y(1)}" x2="{WIDTH - MARGIN}" y2="{y(1)}" stroke-dasharray="4"/>
    <line x1="{MARGIN}" y1="{y(-1)}" x2="{WIDTH - MARGIN}" y2="{y(-1)}" stroke-dasharray="4"/>
  </g>
  <text x="{MARGIN - 8}" y="{y(1) + 4}" text-anchor="end">+1</text>
  <text x="{MARGIN - 8}" y="{y(0) + 4}" text-anchor="end">0</text>
  <text x="{MARGIN - 8}" y="{y(-1) + 4}" text-anchor="end">-1</text>
  <text x="{MARGIN}" y="{HEIGHT - 15}">0 ms</text>
  <text x="{WIDTH - MARGIN}" y="{HEIGHT - 15}" text-anchor="end">{1000 * (len(samples) - 1) / rate:.2f} ms</text>
  <text x="{WIDTH / 2}" y="25" text-anchor="middle">{src.name}: {len(samples)} samples at {rate} Hz</text>
  <polyline points="{points}" fill="none" stroke="#2a6fdb" stroke-width="1"/>
  <g fill="#2a6fdb">{dots}</g>
</svg>
"""
    dst.write_text(svg)
    print(f"wrote {dst}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
