"""Check the overlapping battery logs and replay the recorded exposure."""
import csv
from pathlib import Path
from statistics import linear_regression

ROOT = Path(__file__).resolve().parent


def read(name):
    with (ROOT / name).open(newline="") as src:
        return list(csv.reader(src))[1:]


def check():
    rows = read("discharge-10runs.csv")
    assert rows[:149] == read("discharge-4runs.csv")
    previous = read("run4-minutes.csv")
    assert [r[-1] for r in previous] == [r[2] for r in rows if r[0] == "4"]
    for i, count in enumerate([50, 52, 40, 8, 15, 23], 5):
        history = read(f"logs/run{i}/history.csv")
        assert len(history) == 60 and history[:-count] == previous[-(60-count):]
        fresh = history[-count:]
        assert [r[-1] for r in fresh] == [r[2] for r in rows if r[0] == str(i)]
        for j, (tick, profile, start, mv) in enumerate(fresh):
            assert profile == "0" and int(start) == int(j == 0)
            assert (int(tick) - int(fresh[0][0])) % 65536 == 60*j
        previous = history
    seconds, area = 0, 0
    for run, midpoint, mv, interval in rows:
        duration = int(interval)
        assert duration == (30 if int(run) <= 3 else 60)
        assert float(midpoint)*60 == seconds + duration/2
        seconds += duration
        area += duration*int(mv)
    assert len(rows) == 337 and seconds == 17310
    print(f"{len(rows)} averages, {seconds/60:g} min, weighted mean {area/seconds:.1f} mV")
    for run in range(1, 11):
        points = [(float(t)/60, int(v)) for i, t, v, s in rows if int(i) == run]
        slope = linear_regression(*zip(*points)).slope
        print(f"Run {run:2}: {points[0][1]} to {points[-1][1]} mV, {slope:.1f} mV/h")
    return rows


if __name__ == "__main__":
    check()
