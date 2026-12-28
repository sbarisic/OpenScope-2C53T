"""Compare RGB565 and lossless indexed rows on the INDEX_TEST guest."""
import argparse
import json
from pathlib import Path
import time

from gpu_bench import connect, query, status, trial
from gpu_games import check_console
from gpu_update import info


def measure(port, mhz, indexed, path, preset, seconds):
    if query(port, f"index {indexed}") != "OK":
        raise RuntimeError("index toggle failed")
    result = trial(port, path, int(mhz == 240), preset, seconds)
    check_console(port, mhz)
    counters = query(port, "index").split()
    if counters[:2] != ["IDX", str(indexed)] or result["stack"] < 128:
        raise RuntimeError(result)
    short, packed, cycles = map(int, counters[2:])
    profile = result["profile"]
    if not 0 <= short <= packed <= profile["packets"] or (not indexed and (packed or cycles)):
        raise RuntimeError(counters)
    profile["wire_per_frame"] = (648*profile["packets"] - 320*short) / result["frames"]
    result.update(idx=indexed, short=short, packed=packed, expand=cycles, duration=seconds)
    return result


def compare(port, log, mhz):
    check_console(port, 240)
    image = info(port)
    if query(port, "index").split()[0] != "IDX":
        raise ValueError("load the INDEX_TEST build first")
    try:
        if mhz == 192 and query(port, "pll 192") != "OK":
            raise RuntimeError("clock change failed")
        check_console(port, mhz)
        for path, count in (("racecheck", 16), ("islandcheck", 8), ("compare", 8)):
            for preset in range(count):
                row = measure(port, mhz, 1, path, preset, 0)
                print(json.dumps(row), file=log, flush=True)
        for path, preset in (("race", 5), ("race", 11), ("race120", 5),
                             ("island", 0), ("islandfast", 0), ("cube", 0)):
            for indexed in (0, 1):
                row = measure(port, mhz, indexed, path, preset, 3)
                print(json.dumps(row), file=log, flush=True)
                print(mhz, path, preset, indexed, round(row["fps"], 2),
                      round(row["profile"]["wire_per_frame"]), flush=True)
    finally:
        if not status(port)["busy"]:
            if mhz == 192 and query(port, "pll 240") != "OK":
                raise RuntimeError("clock restore failed")
            if query(port, "index 2" if "idx" in query(port, "?").split() else "index 0") != "OK":
                raise RuntimeError("failed to restore the default format")
    check_console(port, 240)
    if info(port) != image:
        raise RuntimeError("firmware changed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("serial")
    parser.add_argument("new_log", type=Path)
    args = parser.parse_args()
    with connect(args.serial, 5) as device, args.new_log.open("x") as output:
        time.sleep(.25)
        device.reset_input_buffer()
        for speed in (192, 240):
            compare(device, output, speed)
