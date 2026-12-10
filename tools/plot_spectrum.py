#!/usr/bin/env python3
"""Plot the magnitude spectrum of a 16-bit PCM .wav file as an SVG (no third-party packages).

Usage:  python3 tools/plot_spectrum.py osc.wav [fundamentalHz] [output.svg]
        defaults: no harmonic markers, <input>-spectrum.svg -> open in a browser

Analyses the first 8192 samples (Hann window), 0 dB = a full-scale sine.
With fundamentalHz, light vertical lines mark where its harmonics belong.
Peaks *between* those lines are aliases.
Lesson: docs/lessons/05-oscillators-polyblep.md
"""
import cmath
import math
import struct
import sys
import wave
from pathlib import Path

WIDTH, HEIGHT, MARGIN = 1000, 450, 55
N = 8192
FLOOR_DB = -120.0


def fft(x):
    """Recursive radix-2 Cooley-Tukey; len(x) must be a power of two.
    The C++ version (dsp/include/synth/analysis/Fft.h) is the iterative form."""
    n = len(x)
    if n == 1:
        return list(x)
    even, odd = fft(x[0::2]), fft(x[1::2])
    out = [0j] * n
    for k in range(n // 2):
        t = cmath.exp(-2j * math.pi * k / n) * odd[k]
        out[k], out[k + n // 2] = even[k] + t, even[k] - t
    return out


def main() -> int:
    if len(sys.argv) < 2:
        print(__doc__)
        return 1
    src = Path(sys.argv[1])
    fundamental = float(sys.argv[2]) if len(sys.argv) > 2 else None
    dst = Path(sys.argv[3]) if len(sys.argv) > 3 else src.with_name(src.stem + "-spectrum.svg")

    with wave.open(str(src), "rb") as w:
        if w.getsampwidth() != 2:
            print("only 16-bit PCM is supported")
            return 1
        rate, channels = w.getframerate(), w.getnchannels()
        if w.getnframes() < N:
            print(f"need at least {N} samples")
            return 1
        raw = w.readframes(N)
    samples = [s / 32767 for s in struct.unpack(f"<{N * channels}h", raw)[::channels]]

    windowed = [s * (0.5 - 0.5 * math.cos(2 * math.pi * i / N)) for i, s in enumerate(samples)]
    spectrum = fft(windowed)[: N // 2 + 1]
    db = [max(FLOOR_DB, 20 * math.log10(abs(c) / (N / 4) + 1e-20)) for c in spectrum]

    plot_w, plot_h = WIDTH - 2 * MARGIN, HEIGHT - 2 * MARGIN
    nyquist = rate / 2
    def x(hz): return MARGIN + plot_w * hz / nyquist
    def y(level): return MARGIN + plot_h * (level / FLOOR_DB)        # 0 dB top, floor bottom

    grid = []
    for level in range(0, int(FLOOR_DB) - 1, -20):
        grid.append(f'<line x1="{MARGIN}" y1="{y(level):.1f}" x2="{WIDTH - MARGIN}" y2="{y(level):.1f}" stroke="#ddd"/>'
                    f'<text x="{MARGIN - 8}" y="{y(level) + 4:.1f}" text-anchor="end">{level}</text>')
    for khz in range(0, int(nyquist / 1000) + 1, 4):
        grid.append(f'<text x="{x(khz * 1000):.1f}" y="{HEIGHT - 25}" text-anchor="middle">{khz}k</text>')
    if fundamental:
        h = 1
        while h * fundamental <= nyquist:
            grid.append(f'<line x1="{x(h * fundamental):.1f}" y1="{MARGIN}" x2="{x(h * fundamental):.1f}" '
                        f'y2="{HEIGHT - MARGIN}" stroke="#f3b0a0" stroke-dasharray="3"/>')
            h += 1

    points = " ".join(f"{x(k * rate / N):.1f},{y(v):.1f}" for k, v in enumerate(db))
    title = f"{src.name}: spectrum of the first {N} samples at {rate} Hz"
    if fundamental:
        title += f" (dashed: harmonics of {fundamental:g} Hz)"

    svg = f"""<svg xmlns="http://www.w3.org/2000/svg" width="{WIDTH}" height="{HEIGHT}"
     font-family="sans-serif" font-size="12">
  <rect width="100%" height="100%" fill="white"/>
  {''.join(grid)}
  <text x="{WIDTH / 2}" y="25" text-anchor="middle">{title}</text>
  <text x="{WIDTH / 2}" y="{HEIGHT - 8}" text-anchor="middle">frequency (Hz)</text>
  <text x="15" y="{HEIGHT / 2}" transform="rotate(-90 15 {HEIGHT / 2})" text-anchor="middle">dB</text>
  <polyline points="{points}" fill="none" stroke="#2a6fdb" stroke-width="1"/>
</svg>
"""
    dst.write_text(svg)
    print(f"wrote {dst}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
