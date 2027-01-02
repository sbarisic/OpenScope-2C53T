"""USB checks for the temporary JTAG input bench. No push-pull commands."""
import argparse
import re
import sys
import time
from pathlib import Path
import serial
from serial.tools import list_ports

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "openscope_host"))
from openscope.device import Device

PINS = (18, 19, 23, 26)
NAMES = ("TMS", "TCK", "TDI", "TDO")


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def query(esp, command, mask):
    esp.write((command + "\n").encode())
    line = esp.readline().decode("ascii").strip()
    match = re.fullmatch(r"PAD1 mask=(-?\d+) up=(\d+) down=(\d+) levels=(\d+) faults=(\d+)", line)
    require(match, f"Unexpected ESP answer: {line!r}")
    actual, up, down, levels, faults = map(int, match.groups())
    require((actual, up, down, faults) == (mask, max(0, mask), 0 if mask < 0 else mask ^ 15, 0), line)
    require(0 <= levels < 16, line)
    return levels


def read_scope(scope):
    text = scope.shell("spi3 opread 0e 36 dump")
    rows = re.findall(r"(?m)^([0-9A-Fa-f]{4}): ((?:[0-9A-Fa-f]{2} ?)+)", text)
    require([int(r[0], 16) for r in rows] == [0, 16, 32], "Use Oscilloscope with the pad image. " + text[:80])
    data = b"".join(bytes.fromhex(r[1]) for r in rows)
    # opread omits three framing bytes. Hardware byte 32 appears at data[29].
    require(len(data) == 36 and data[0] == 0xA5 and data[11:17] == bytes.fromhex("53 01 CA 02 D2 01")
            and data[29] == 0xB7, "Pad diagnostic missing")
    code = data[30]
    require((code >> 4) ^ (code & 15) == 15, "Corrupt pad read")
    return code & 15


def bench(esp):
    # Only for unconnected boards. Resets the ESP, never the scope.
    esp.rts = True
    esp.dtr = False
    time.sleep(.25)
    esp.reset_input_buffer()
    esp.rts = False
    esp.dtr = False
    time.sleep(1)
    boot = esp.read_all()
    require(b"PAD1 mask=-1 up=0 down=0" in boot and b"faults=0" in boot, repr(boot[-200:]))
    query(esp, "status", -1)
    print("ESP reset: inputs, no output enable, no pulls")
    for mask in range(16):
        value = query(esp, f"pull {mask:X}", mask)
        print(f"ESP pulls {mask:04b} levels {value:04b}")
        require(value == mask, "Check ESP pin loading with signal wires disconnected")
    time.sleep(3.2)
    query(esp, "status", -1)
    query(esp, "pull 5", 5)
    query(esp, "pull 00", -1)
    query(esp, "pull 1" + "0"*32, -1)
    print("PASS automatic release and invalid command release")


def linked(esp, scope):
    def sample(mask):
        query(esp, f"pull {mask:X}", mask)
        time.sleep(.04)
        values = [read_scope(scope) for _ in range(3)]
        levels = query(esp, "status", mask)
        print(f"ESP {mask:04b} local {levels:04b} FPGA", *(f"{v:04b}" for v in values))
        require(levels == mask and len(set(values)) == 1, "Unstable or loaded input")
        return values[0]

    require(sample(0) == 0, "One or more pads not pulled low")
    mapping = [sample(1 << i) for i in range(4)]
    require(sorted(mapping) == [1, 2, 4, 8], "No unique mapping")
    for mask in range(16):
        expected = sum(mapping[i] for i in range(4) if mask & (1 << i))
        require(sample(mask) == expected, f"Mismatch at {mask:04b}")
    for pin, bit in zip(PINS, mapping):
        print(f"GPIO{pin} -> {NAMES[bit.bit_length()-1]}")
    print("PASS all 16 static patterns, three reads per pattern")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--scope")
    parser.add_argument("--esp")
    parser.add_argument("test", choices=["isolated", "read", "linked"])
    args = parser.parse_args()
    require(args.scope or args.esp, "Choose at least one device")
    if args.test == "linked":
        require(args.scope and args.esp, "Both devices required")
    if args.test == "read":
        require(args.scope and not args.esp, "read is scope only")
    if args.esp:
        port, = [p for p in list_ports.comports() if p.device == args.esp]
        require(port.vid == 0x1A86 and port.pid == 0x55D4, "Unexpected ESP USB bridge")
    scope = Device.open(args.scope, timeout=2) if args.scope else None
    try:
        if scope:
            for _ in range(12 if args.test != "linked" else 1):
                print(f"FPGA TDO TDI TCK TMS = {read_scope(scope):04b}")
        if args.esp:
            with serial.Serial(args.esp, 115200, timeout=1, write_timeout=1) as esp:
                time.sleep(1)
                esp.reset_input_buffer()
                query(esp, "status", -1)
                try:
                    if args.test == "isolated":
                        bench(esp)
                    else:
                        linked(esp, scope)
                finally:
                    query(esp, "off", -1)
                    print("ESP pins released")
    finally:
        if scope:
            scope.close()


if __name__ == "__main__":
    main()
