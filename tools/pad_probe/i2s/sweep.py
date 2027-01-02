"""Clock master bench, with guarded start/stop and a rate cross-check."""

import argparse
import sys
import time
from pathlib import Path
import serial

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "openscope_host"))
from openscope.device import Device


def request(p, cmd):
    p.write((cmd + "\n").encode())
    return p.readline().decode("ascii").strip()


def check_scope(d, code=0):
    text = d.shell("spi3 opread 0e 36 dump")
    word = text.split("0010: ")[1].split()[13:15]
    if word != ["B9", "%02X" % (240 - code * 15)]:
        raise RuntimeError(f"Expected master code {code}, got {word}")


def set_clock(d, code):
    text = d.shell(f"spi3 opread {208+code:02x} 5")
    if "ERR" in text:
        raise RuntimeError(text)


def sweep(p, d, cases, out):
    if not d.shell("ui dump").startswith(
        "mode=0 "
    ) or "probe=0 output=0" not in d.shell("gen status"):
        raise RuntimeError("Select Oscilloscope with GEN idle")
    check_scope(d)
    passed = True
    for div, n, edge, fifo, sync, dsync, fmt in cases:
        if not (2 <= div <= 16 and 2 <= n <= 50000):
            raise ValueError("Bad divider or block count")
        if (
            edge not in (0, 1)
            or fifo not in (0, 1, 3)
            or not (0 <= sync <= 7 and 0 <= dsync <= 31 and 0 <= fmt <= 3)
        ):
            raise ValueError("Bad receiver configuration")
        if request(p, "status") != "CAM1 idle faults=0":
            raise RuntimeError(
                "ESP32 must be running the camera receiver with all outputs off"
            )
        code = div if div != 16 else 1
        args = f"run {n} {edge} {fifo} {sync} {dsync} {fmt}"
        try:
            set_clock(d, code)
            check_scope(d, code)
            line = request(p, args)
        finally:
            set_clock(d, 0)
        check_scope(d)
        print(div, args, line, file=out, flush=True)
        if not line.startswith("CAM "):
            raise RuntimeError(line)
        result = dict(z.split("=") for z in line.split()[1:])
        per_block = 1024 if fifo == 1 else 512
        samples = int(result["blocks"]) * per_block
        us = int(result["us"])
        mhz = samples / max(1, us)
        ok = (
            samples == n * per_block
            and int(result["reason"]) == 0
            and us > 0
            and abs(mhz * div / 125 - 1) < 0.02
        )
        passed &= ok
        print(
            f"/{div:2}  {125/div:6.3f} MHz  {samples:9d} symbols  {us:6d} us  "
            + (
                f"PASS  {mhz*3:.3f} Mbit/s"
                if ok
                else f'FAIL reason={result["reason"]}, first={result["first"]}, status={result["status"]}'
            ),
            flush=True,
        )
    return passed


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--scope", required=True)
    cli.add_argument("--esp", required=True)
    cli.add_argument("--log", required=True, type=Path)
    cli.add_argument(
        "--case",
        nargs=7,
        action="append",
        type=int,
        metavar=("DIV", "BLOCKS", "EDGE", "FIFO", "SYNC", "DSYNC", "FORMAT"),
    )
    cli.add_argument("--repeat", type=int, default=1, help="repeat the selected cases")
    args = cli.parse_args()
    if args.repeat < 1:
        cli.error("repeat must be positive")
    cases = args.case or [(div, 1024, 0, 3, 1, 0, 0) for div in range(16, 1, -1)]
    d = Device.open(args.scope, timeout=2)
    try:
        p = serial.Serial(None, 115200, timeout=3, write_timeout=1)
        p.port = args.esp
        p.dtr = p.rts = False
        with p, args.log.open("a") as out:
            time.sleep(0.4)
            p.reset_input_buffer()
            if not sweep(
                p, d, (case for _ in range(args.repeat) for case in cases), out
            ):
                sys.exit(1)
    finally:
        d.close()
