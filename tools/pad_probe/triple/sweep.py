"""Receive-only DMA bench. Run only on a verified case wiring with the BA FPGA."""

import argparse
from pathlib import Path
import sys
import time

import serial

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "openscope_host"))
from openscope.device import Device


def idle(scope):
    if (
        not scope.shell("ui dump").startswith("mode=0 ")
        or "probe=0 output=0" not in scope.shell("gen status")
        or " BA A5 80" not in scope.shell("spi3 opread 0e 36 dump")
    ):
        raise RuntimeError("Need idle BA FPGA in Oscilloscope with GEN off")


def request(port, cmd):
    port.write((cmd + "\n").encode())
    return port.readline().decode("ascii").strip()


def sweep(port, scope, cases, log):
    idle(scope)
    passed = True
    for count, (mhz, blocks, mode, drive, work, gap) in enumerate(cases, 1):
        if not (
            5 <= mhz <= 80
            and 2 <= blocks <= 4096
            and mode in (0, 3)
            and drive in range(4)
            and work in (0, 1, 2)
            and 3 <= gap <= 100
        ):
            raise ValueError("invalid case")
        if request(port, "status") != "TRI1 idle faults=0":
            raise RuntimeError("ESP32 not ready")
        cmd = f"run {mhz} {blocks} {mode} {drive} {work} {gap}"
        line = request(port, cmd)
        print(line, file=log, flush=True)
        if not line.startswith("TRI "):
            raise RuntimeError(line)
        values = dict(field.split("=") for field in line.split()[1:])
        v = {k: int(s) for k, s in values.items() if k not in ("head", "near")}
        if (
            (v["mode"], v["drive"], v["work"], v["gap"]) != (mode, drive, work, gap)
            or v["err"]
            or v["us"] <= 0
            or v["blocks"] < 1
            or v["bytes"] != 12285 * v["blocks"]
        ):
            raise RuntimeError(line)
        ok = (
            v["train"] == v["bad"] == v["errors"] == 0
            and blocks == v["blocks"]
            and abs(v["khz"]/(mhz*1000)-1) < .02
            and v["khz"] * v["us"] >= v["blocks"] * 32768 * 1000 * 0.995
        )
        passed &= ok
        print(
            f'{count:2}  {v["khz"]/1000:6.3f} MHz x3  mode {mode} drive {drive} pack {work} gap {gap} '
            f'lag {v["lag0"]}/{v["lag1"]}/{v["lag2"]} train {v["train"]} '
            f'{v["blocks"]}/{blocks} blocks  {v["errors"]} bit errors  '
            + (f'{v["bytes"]/v["us"]:.3f} MB/s' if ok else "FAIL"),
            flush=True,
        )
        if request(port, "status") != "TRI1 idle faults=0":
            raise RuntimeError("ESP32 did not park")
        if " BA A5 80" not in scope.shell("spi3 opread 0e 36 dump"):
            raise RuntimeError("FPGA did not park")
    return passed


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--scope", required=True)
    parser.add_argument("--esp", required=True)
    parser.add_argument("--log", required=True, type=Path)
    parser.add_argument(
        "--case",
        nargs=6,
        type=int,
        action="append",
        metavar=("MHZ", "BLOCKS", "MODE", "DRIVE", "PACK", "GAP_US"),
    )
    parser.add_argument("--repeat", type=int, default=1)
    args = parser.parse_args()
    if args.repeat < 1:
        parser.error("--repeat must be positive")
    cases = args.case or [
        (m, m * 2, 3, 2, w, 4) for m in (5, 20, 27, 40, 80) for w in (0, 1)
    ]
    scope = Device.open(args.scope, timeout=2)
    try:
        p = serial.Serial(None, 115200, timeout=4, write_timeout=1)
        p.dtr = p.rts = False
        p.port = args.esp
        with p, args.log.open("a") as log:
            time.sleep(0.4)
            p.reset_input_buffer()
            if not sweep(p, scope, cases * args.repeat, log):
                sys.exit(1)
    finally:
        scope.close()


if __name__ == "__main__":
    main()
