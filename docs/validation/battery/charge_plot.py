"""Plot a contiguous fixed-profile USB log. No serial access or third-party packages."""
import argparse
import csv
from datetime import datetime
import math
from pathlib import Path
from statistics import linear_regression
import time


def read_trace(path, deep=False):
    profile, duty = (2, 0) if deep else (0, 100)
    with path.open(newline="") as src:
        rows = list(csv.DictReader(src))
    stamps = [datetime.fromisoformat(r["time_local"]) for r in rows]
    elapsed = [(t - stamps[0]).total_seconds() / 60 for t in stamps]
    # Do not silently fit across pauses, profile changes or a board reboot.
    for i, row in enumerate(rows):
        if any(int(row[k]) != v for k, v in
               dict(usb=1, profile=profile, duty=duty, parked=profile, faults=0).items()):
            raise ValueError(f"Unexpected USB or profile state at row {i+1}")
        if int(row["n"]) < 48 or not 2500 <= int(row["mV"]) <= 6000:
            raise ValueError(f"Invalid ADC window at row {i+1}")
        if i and (not 0 < elapsed[i]-elapsed[i-1] <= 0.5 or
                  not 0 < int(row["tick"])-int(rows[i-1]["tick"]) <= 30):
            raise ValueError(f"Gap or restart at row {i+1}")
    return elapsed, [int(r["mV"]) for r in rows], [int(r["sample_mV"]) for r in rows], stamps


def plot(path, deep=False):
    mode = "Deep Charge" if deep else "Normal mode"
    t, filtered, samples, stamps = read_trace(path, deep)
    first = next(i for i, x in enumerate(t) if x >= 3)
    fit = linear_regression(t[first:], filtered[first:])
    direct = linear_regression(t[first:], samples[first:])
    print(f"{len(t)} readings, {t[-1]:.2f} min, {filtered[0]} to {filtered[-1]} mV, "
          f"after 3 min {fit.slope*60:+.1f} mV/h filtered, {direct.slope*60:+.1f} mV/h sampled")
    navy, gray, teal, orange, grid = "#112f48", "#506779", "#007779", "#ae4913", "#dae6ee"
    out = ['<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1100 560" width="1100" height="560">',
           f'<title>{mode} battery voltage with USB connected</title>',
           '<rect width="100%" height="100%" fill="white"/>',
           '<g font-family="Segoe UI,DejaVu Sans,sans-serif">']

    def label(x, y, text, size=16, color=navy, align="start", bold=400):
        out.append(f'<text x="{x}" y="{y}" text-anchor="{align}" font-size="{size}" '
                   f'font-weight="{bold}" fill="{color}">{text}</text>')

    def line(x1, y1, x2, y2, color=grid, width=1, dash="none"):
        out.append(f'<line x1="{x1:.1f}" x2="{x2:.1f}" y1="{y1:.1f}" y2="{y2:.1f}" '
                   f'stroke="{color}" stroke-width="{width}" stroke-dasharray="{dash}"/>')

    label(42, 37, f"FNIRSI  2C53T     /     {mode.upper()}     /     USB", 15, teal, bold=700)
    label(42, 82, "Battery voltage in Deep Charge" if deep else "Battery voltage after reconnection", 30, bold=700)
    label(1050, 76, f"{filtered[-1]/1000:.3f} V", 35, teal, "end", 700)
    label(42, 119, f"{stamps[0]:%d %b %Y   %H:%M:%S} – {stamps[-1]:%H:%M:%S %z}     ·     "
          f"{len(t)} readings     ·     {filtered[-1]-filtered[0]:+d} mV overall", 16, gray)
    label(1050, 119, f"{fit.slope*60:+.1f} mV/h after minute 3", 17, orange, "end", 600)
    lo, hi = min(samples+filtered)-2, max(samples+filtered)+2
    step = next(s for s in (5, 10, 20, 25, 50, 100, 200, 500, 1000) if hi-lo <= 7*s)
    lo, hi = math.floor(lo/step)*step, math.ceil(hi/step)*step
    left, right, top, bottom = 106, 1040, 193, 454

    def x(minute):
        return left+(right-left)*minute/t[-1]

    def y(mv):
        return bottom-(bottom-top)*(mv-lo)/(hi-lo)

    for pos, color, name in [(left, "#97aeba", "One-second sample"),
                             (394, teal, "Filtered voltage"), (670, orange, "Fitted trend after 3 min")]:
        line(pos, 157, pos+31, 157, color, 3)
        label(pos+41, 162, name, 15, gray)
    out.append(f'<rect x="{left}" y="{top}" width="{x(3)-left:.1f}" height="{bottom-top}" fill="#f1f5f8"/>')
    for v in range(lo, hi+1, step):
        line(left, y(v), right, y(v))
        label(left-12, y(v)+5, f"{v/1000:.3f} V", 15, gray, "end")
    interval = next((s for s in (1, 2, 5, 10, 15, 30, 60, 120, 240) if t[-1] <= 12*s),
                    math.ceil(t[-1]/10))
    for m in range(0, int(t[-1])+1, interval):
        label(x(m), bottom+25, str(m), 15, gray, "middle")
    for values, color, width in [(samples, "#97aeba", 1.5), (filtered, teal, 3)]:
        points = " ".join(f"{x(a):.1f},{y(b):.1f}" for a, b in zip(t, values))
        out.append(f'<polyline points="{points}" stroke="{color}" stroke-width="{width}" fill="none"/>')
    line(x(t[first]), y(fit.intercept+fit.slope*t[first]), right, y(fit.intercept+fit.slope*t[-1]),
         orange, 2.5, "8 5")
    label(550, 511, "Minutes in this segment", 17, navy, "middle", 600)
    label(550, 542, "The first three minutes are excluded from the fit. Voltage alone cannot establish net current.",
          15, gray, "middle")
    return "\n".join(out+["</g></svg>", ""])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("csv", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--deep", action="store_true", help="Require Deep Charge with backlight off")
    parser.add_argument("--watch", action="store_true", help="Refresh local HTML until a stop file appears beside the CSV")
    args = parser.parse_args()
    if args.csv.resolve() == args.output.resolve():
        parser.error("Choose a separate output file")
    while True:
        svg = plot(args.csv, args.deep)
        if not args.watch:
            args.output.write_text(svg, encoding="utf-8")
            break
        done = args.csv.with_name("stop").exists()
        refresh = '' if done else '<meta http-equiv="refresh" content="15">'
        page = ('<!doctype html><meta charset="utf-8">' + refresh +
                '<title>Battery voltage on USB</title><style>body{background:#edf2f6;margin:4vw}'
                'svg{width:100%;height:auto;max-width:1300px;display:block;margin:auto}</style>' + svg)
        tmp = args.output.with_suffix(".tmp")
        tmp.write_text(page, encoding="utf-8")
        tmp.replace(args.output)
        if done:
            break
        time.sleep(15)
