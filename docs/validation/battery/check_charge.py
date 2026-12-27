"""Verify the USB checkpoint and compare voltage slopes using the recorded discharge."""
import csv
import json
from pathlib import Path
import re
from statistics import linear_regression

from charge_plot import read_trace

ROOT = Path(__file__).resolve().parent
LOGS = ROOT / "logs"


def verify(segment, count):
    table = LOGS / f"usb-{segment}.csv"
    with table.open(newline="") as src:
        rows = list(csv.DictReader(src))
    replies = [json.loads(line) for line in table.with_suffix(".jsonl").read_text().splitlines()]
    if segment == "normal":
        replies.insert(0, (rows[0]["time_local"], (LOGS / "run10/battery.txt").read_text()))
    assert len(rows) == count
    for row, (stamp, text) in zip(rows, replies, strict=True):
        assert stamp == row["time_local"]
        fields = dict(re.findall(r"(\w+)=(\d+)", text.split("last_host0")[0]))
        assert all(fields[k] == v for k, v in row.items() if k != "time_local")
        assert (row["state"], row["PC7"], row["PC14"]) == ("2", "0", "1")
    return table


def estimate(trace, discharge, skip, band=None):
    minutes, voltage, _, _ = trace
    points = [(t/60, v) for t, v in zip(minutes, voltage) if t >= skip]
    x, y = zip(*points)
    low, high = band or (min(y), max(y))
    off = [(t, v) for t, v in discharge if low <= v <= high]
    rise = linear_regression(x, y).slope
    fall = linear_regression(*zip(*off)).slope
    assert rise > 0 and fall < 0
    print(f"Skip {skip:2} min, {low}-{high} mV, n={len(x)}/{len(off)}, "
          f"{rise:+.1f}/{fall:+.1f} mV/h, ~{-530*rise/fall:.0f} mA")


if __name__ == "__main__":
    normal = read_trace(verify("normal", 483))
    verify("transition", 2)  # Keep both transient readings out of the regressions.
    deep = read_trace(verify("deep", 43), deep=True)
    verify("wake", 1)
    deep2 = read_trace(verify("deep2", 46), deep=True)
    with (ROOT / "discharge-10runs.csv").open(newline="") as src:
        discharge = [(float(r["midpoint_min_excluding_USB"])/60, int(r["mean_mV"]))
                     for r in csv.DictReader(src)]
    estimate(normal, discharge, 10)
    estimate(normal, discharge, 60)
    # Only two discharge points fall within the settled Deep Charge window.
    estimate(deep, discharge, 3, (3490, 3550))
    estimate(deep2, discharge, 3, (3490, 3550))
