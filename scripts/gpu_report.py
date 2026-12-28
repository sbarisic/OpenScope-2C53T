"""Plot completed frames from the first hardware runs. No USB access."""
import csv
from collections import defaultdict
from pathlib import Path
from math import ceil
import statistics

ROOT = Path(__file__).resolve().parents[1] / "docs/gpu"


def read(path):
    runs = defaultdict(list)
    with path.open(newline="") as stream:
        for record in csv.DictReader(stream):
            name = record["workload"]
            clock = int(record["cpu_mhz"])
            intervals = [int(x)/clock/1000 for x in record["cycles"].split()]
            assert 0 < min(intervals) and len(intervals) == int(record["frames"])
            assert clock in (192, 240)
            runs[name].extend(intervals)
    return runs


def plot(runs):
    svg = [
        '<svg xmlns="http://www.w3.org/2000/svg" width="920" height="510" viewBox="0 0 920 510">',
        '<rect width="920" height="510" fill="#101a30" rx="14"/>',
        '<g font-family="Segoe UI,DejaVu Sans,sans-serif" fill="#f3f6fe">',
        '<text x="30" y="41" font-size="23" font-weight="bold">2C53T   /   Frame time on the handheld</text>',
        '<text x="30" y="68" font-size="14" fill="#c6d3ea">SPI clock shown in MHz. Shorter is faster. Each row pools the recorded frames for one configuration.</text>',
        '<path d="M37 99h44" stroke="#52dbcb" stroke-width="8"/>',
        '<text x="91" y="104" font-size="15">Median</text>',
        '<circle cx="200" cy="99" r="5" fill="#ffb951"/>',
        '<text x="214" y="104" font-size="15">99th percentile</text>',
        '<text x="878" y="104" font-size="15" text-anchor="end">FPS</text>']
    x0 = 222
    scale = 9.5
    for limit, tag in [(0, "0"), (20, "20 ms"), (1000/30, "30 FPS"), (50, "20 FPS"), (60, "60 ms")]:
        x = x0+scale*limit
        color = "#c5d5fc" if "FPS" in tag else "#7588a5"
        svg.append(f'<path d="M{x} 132v307" stroke="{color}" stroke-dasharray="3 5"/>')
        svg.append(f'<text x="{x}" y="459" text-anchor="middle" fill="{color}" font-size="13">{tag}</text>')
    for i, (name, samples) in enumerate(runs.items()):
        y = 145+i*34
        med = statistics.median(samples)
        p99 = sorted(samples)[ceil(len(samples)*.99)-1]
        fps = len(samples)*1000/sum(samples)
        print(f"{name:23} {len(samples):5} frames  {fps:5.2f} FPS  p50 {med:5.2f}  p99 {p99:5.2f}")
        svg.extend([
            f'<text x="30" y="{y+5}" font-size="15">{name}</text>',
            f'<path d="M{x0} {y}h{scale*med:.1f}" stroke="#52dbcb" stroke-width="9"/>',
            f'<path d="M{x0+scale*med:.1f} {y}H{x0+scale*p99:.1f}" stroke="#ffb951" stroke-width="2"/>',
            f'<circle cx="{x0+scale*p99:.1f}" cy="{y}" r="5" fill="#ffb951"/>',
            f'<text x="878" y="{y+5}" text-anchor="end" font-size="16">{fps:.2f}</text>'])
    svg.append('<text x="30" y="490" font-size="13" fill="#c6d3ea">Initial hardware build series. Frame completion includes USB overhead. Panel scanout and the newer shading core are excluded.</text></g></svg>')
    return '\n'.join(svg)+'\n'


if __name__ == "__main__":
    (ROOT / "frame-times.svg").write_bytes(plot(read(ROOT / "frame-times.csv")).encode())
