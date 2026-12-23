#!/usr/bin/env python3
"""Display cost per scope view, from the device's own counters (`ui drawstat`).

For each view (Time, FFT, Split, Waterfall, X-Y) it lets the scope run for a
few seconds on a steady signal and reads, per kind of repaint: how many ran,
their average / max wall time in microseconds, and the pixels and address
windows each wrote. Then it times key-press repaints (DCMD_REDRAW_ALL) by
opening and closing the Trigger menu. Last, the meter screen: `ui dump`
reports only the latest meter draw's time, so it is polled and every new draw
is recorded (draw_meter_screen()'s own DWT timing, the over_budget counter's
source).

Use it before and after a display change and compare the tables; the
numbers are the point, not a pass/fail. Wall time includes preemption by
higher-priority tasks (the display task is the lowest), so max is noisy.

Usage: python3 scripts/drawstat_bench.py [--scope /dev/ttyACM0] [--jds /dev/ttyUSB0]
                                         [--seconds 5] [--json out.json]
"""
import argparse
import json
import re
import sys
import time

sys.path.insert(0, __file__.rsplit("/", 1)[0])
from bench import Scope, JDS6600  # noqa: E402

VIEWS = ["time", "fft", "split", "waterfall", "xy"]
METER = re.compile(r"meter_ui draws=(\d+) full_clears=(\d+) partial_clears=(\d+) "
                   r"draw_us=(\d+) max_draw_us=(\d+) over_budget=(\d+)")
# The 8th column (away_us, EXP-97) is absent on older images.
ROW = re.compile(r"^(\S+)\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)(?:\s+(\d+))?\s*$")


def read_stats(sc):
    out = {}
    for line in sc.cmd("ui drawstat", 3).splitlines():
        m = ROW.match(line.strip())
        if m:
            k = m.group(1)
            n, avg, last, mx, px, win = (int(g) for g in m.groups()[1:7])
            away = int(m.group(8)) if m.group(8) is not None else -1
            out[k] = dict(n=n, avg_us=avg, last_us=last, max_us=mx, px=px, win=win, away_us=away)
    return out


def view_now(sc):
    m = re.search(r"scope_view=(\d)", sc.cmd("ui dump", 3))
    return int(m.group(1)) if m else -1


def meter_draws(sc, seconds):
    """Every meter draw in `seconds`: [(draw_us, full)], plus over_budget delta."""
    seen, first, draws = None, None, []
    t_end = time.time() + seconds
    while time.time() < t_end:
        m = METER.search(sc.cmd("ui dump", 3))
        if m:
            n, full, part, us, _mx, ob = (int(g) for g in m.groups())
            if seen is not None and n == seen[0] + 1:
                draws.append((us, full > seen[1]))
            if first is None:
                first = ob
            seen = (n, full, ob)
        time.sleep(0.05)
    return draws, (seen[2] - first) if seen else 0


def presentation_sample(sc, seconds):
    """Observe the selected view without driving the panel, keys or generator."""
    if not 0 < seconds <= 50:
        raise ValueError("use 0 < --seconds <= 50")

    def snapshot():
        raw = sc.cmd("ui present")
        fields = dict(re.findall(r"(\w+)=([\w]+)", raw))
        line = re.search(r"hist_ms +([0-9 ]+)", raw)
        if not line or len(line.group(1).split()) != 12:
            raise ValueError("incomplete ui present reply")
        return {**{k: int(v) if v.isdigit() else v for k, v in fields.items()},
                "hist": list(map(int, line.group(1).split()))}

    a = snapshot()
    time.sleep(seconds)
    b = snapshot()
    elapsed = ((b["tick"] - a["tick"]) & 0xFFFFFFFF) / 1000
    if not 0 < elapsed < 60:
        raise ValueError("clock reset or invalid duration")
    counts = {k: (b[k] - a[k]) & 0xFFFFFFFF for k in (
        "slots", "frames", "skipped", "late", "commits", "shown", "fresh",
        "rejected", "polls", "history", "forced", "expired", "dma", "faults",
        "px", "win", "resets", "probe_err")}
    for k in ("idle", "complete", "eligible", "fft_n", "extra", "reused",
              "unanalyzed", "extra_skip", "extra_late", "rows", "gaps", "unknown"):
        if k in a and k in b:
            counts[k] = (b[k] - a[k]) & 0xFFFFFFFF
    for k in ("view", "profile", "span_s", "ch", "tb", "trigger", "half", "detail", "trace"):
        if a.get(k) != b.get(k):
            raise ValueError(f"{k} changed during measurement")
    bins = [y - x for x, y in zip(a["hist"], b["hist"])]
    if min(bins) < 0 or abs(sum(bins) - counts["frames"]) > 2:
        raise ValueError("counters reset during measurement")

    def percentile(p):
        if not sum(bins):
            return None
        total = 0
        for n, bound in zip(bins, (1, 2, 4, 6, 8, 12, 16, 17, 25, 34, 50, ">50")):
            total += n
            if total * 100 >= p * sum(bins):
                return bound

    return {"seconds": elapsed, "counts": counts, "sync_start": a["sync"],
            "sync_end": b["sync"], "panel_hz_at_end": 240000000 / b["period"]
            if b["sync"] == "scan" and b["period"] else None,
            "per_second": {k: round(counts[k] / elapsed, 2) for k in
                           ("frames", "fresh", "commits", "shown", "px", "rows", "fft_n",
                            "extra", "eligible", "unanalyzed", "complete") if k in counts},
            "draw_ms_upper_bound": {p: percentile(p) for p in (50, 95, 99)},
            "histogram": bins, "cumulative_end": b}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--scope", default="/dev/ttyACM0")
    ap.add_argument("--jds", default="/dev/ttyUSB0")
    ap.add_argument("--seconds", type=float, default=5.0)
    ap.add_argument("--meter-seconds", type=float, default=12.0)
    ap.add_argument("--json")
    ap.add_argument("--present", action="store_true",
                    help="observe current view only, no mode, probe or generator changes")
    a = ap.parse_args()

    sc = Scope(a.scope)
    if a.present:
        try:
            result = presentation_sample(sc, a.seconds)
            print(json.dumps(result, indent=2))
            if a.json:
                with open(a.json, "w", encoding="utf-8") as f:
                    json.dump(result, f, indent=2)
            return 0
        finally:
            sc.close()
    if "drawstat" not in sc.cmd("help", 5):
        print("this image has no `ui drawstat` -- flash a newer build")
        return 2
    sg = JDS6600(a.jds)
    sg.waveform(0, 1); sg.freq(1000.0, 1); sg.amp(2.0, 1); sg.offset(0.0, 1)
    sg.output(True, False)

    sc.cmd("mode scope", 4)
    sc.scope_main_bar()
    sc.trigger_mode("auto")
    for _ in range(6):                       # back to the Time view
        if view_now(sc) == 0:
            break
        sc.cmd("btn prm", 3); time.sleep(0.8)
    results = {}
    for i, name in enumerate(VIEWS):
        if i:
            sc.cmd("btn prm", 3)             # View: next
        time.sleep(1.0)
        sc.cmd("ui drawstat reset", 3)
        time.sleep(a.seconds)
        results[name] = read_stats(sc)
    sc.cmd("btn prm", 3); time.sleep(1.0)    # X-Y -> Time

    # Key presses: Trigger > then < Back, five times, in the Time view.
    sc.cmd("ui drawstat reset", 3)
    for _ in range(5):
        sc.cmd("btn trigger", 3); time.sleep(0.4)
        sc.cmd("btn prm", 3); time.sleep(0.4)
    results["keys"] = read_stats(sc)

    # Meter screen, steady state (whatever it redraws on its own).
    sc.cmd("mode meter", 4); time.sleep(2.0)
    md, ob = meter_draws(sc, a.meter_seconds)
    sc.cmd("mode scope", 4)
    us = [d[0] for d in md]
    if us:
        results["meter"] = {"draw": dict(n=len(us), avg_us=sum(us) // len(us), last_us=us[-1],
                                         max_us=max(us), px=0, win=0, away_us=-1,
                                         full=sum(1 for d in md if d[1]), over_budget=ob)}

    print("%-10s %-11s %6s %8s %8s %9s %9s %7s %8s"
          % ("view", "kind", "n", "avg_us", "max_us", "px/draw", "win/draw", "per s", "away_us"))
    for name in VIEWS + ["keys", "meter"]:
        for k, d in results.get(name, {}).items():
            rate = d["n"] / a.seconds if name not in ("keys", "meter") else float("nan")
            print("%-10s %-11s %6d %8d %8d %9d %9d %7.1f %8s"
                  % (name, k, d["n"], d["avg_us"], d["max_us"], d["px"], d["win"], rate,
                     d.get("away_us", -1) if d.get("away_us", -1) >= 0 else "-"))
    if "meter" in results:
        d = results["meter"]["draw"]
        print("meter: %d draws sampled (%d full), over_budget +%d (px/win not counted there)"
              % (d["n"], d["full"], d["over_budget"]))
    if a.json:
        with open(a.json, "w") as f:
            json.dump(results, f, indent=1)
    sg.output(False, False)
    return 0


if __name__ == "__main__":
    sys.exit(main())
