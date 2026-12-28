"""RS3 USB control and maintenance. Never replay a write after a lost reply."""

import argparse
import re
import secrets
import struct
import time
import zlib
from pathlib import Path
import rs3

COMMANDS = "info battery menu back up down left right ok screen scope sdr can service settings".split()


def frame(command, session, seq):
    data = f"@3{COMMANDS.index(command):02x}{seq:08x}{session:08x}00".encode()
    return data + f"{zlib.crc32(data):08x}\n".encode()


def parse(line, seq, session):
    start = line.find(b"!3")
    b = line[start:].strip()
    if start < 0 or len(b) < 28 or int(b[-8:], 16) != zlib.crc32(b[:-8]):
        raise ValueError("bad reply or CRC")
    current = int(b[10:18], 16)
    if (
        int(b[2:10], 16) != seq
        or not current
        or session not in (0, current)
        or int(b[18:20], 16) != len(b) - 28
    ):
        raise ValueError("stale or truncated reply")
    return current, b[20:-8].decode("ascii")


def control(port, command, session=0):
    seq = secrets.randbelow(0xFFFFFFFF) + 1
    port.write(frame(command, session, seq))
    deadline = time.monotonic() + 3
    while time.monotonic() < deadline:
        line = port.read_until(b"\n", 512)
        if b"!3" in line:
            return parse(line, seq, session)
    raise TimeoutError("no acknowledgement, inspect state before retrying")


def screenshot(port, dest):
    line = port.read_until(b"\n", 512)
    sd = re.fullmatch(rb"DATA (38432) ([0-9a-fA-F]{8}) .*", line.strip())
    m = sd or re.search(
        rb"SCREENBIN x=0 y=0 w=320 h=240 format=indexed4 len=(38400) crc32=([0-9a-fA-F]{8})", line
    )
    if not m:
        raise RuntimeError(line)
    count = int(m[1])
    if sd:
        # Windows CDC waits for a short packet after the final 64-byte row.
        port.write(b"sdr\r\n")
    raw = port.read(count)
    if sd:
        from sdr import read_status

        read_status(port, port.read_until(b"\n", 128))
    if len(raw) != count or zlib.crc32(raw) != int(m[2], 16):
        raise ValueError("screen transfer")
    dest.write_bytes(raw)
    print(dest, "320x240 indexed4", "32-byte palette prefix" if sd else "instrument palette")


def message(op, tx=0, mask=0, arg=0, data=b""):
    if len(data) > 1024:
        raise ValueError("oversize packet")
    body = struct.pack("<4I", 0x3300 + op, tx, mask, arg) + data
    return (body + struct.pack("<I", zlib.crc32(body))).hex().encode() + b"\n"


def exchange(port, op, *args):
    port.write(message(op, *args))
    if op == 6:
        return
    line = port.read_until(b"\n", 200)
    expected = {0: b"RS3 2C53T ", 1: b"ITEM ", 5: b"APPLY\r\n"}.get(op, b"OK\r\n")
    if not line.startswith(expected) or not line.endswith(b"\r\n"):
        raise RuntimeError(f"operation {op} interrupted or refused {line!r}")
    return line.decode().strip()


def stage(port, folder, mask, generation):
    images = {i: (folder / (rs3.NAME[i] + ".rs3")).read_bytes() for i in rs3.ORDER}
    for i, b in images.items():
        rs3.check(i, b)
    headers = b"".join(images[i][512:640] if i in rs3.APP else images[i][:128] for i in range(8))
    tx = secrets.randbelow(0xFFFFFFFF) + 1
    exchange(port, 2, tx, mask, generation, headers)
    for i, b in images.items():
        if mask & (1 << i):
            for pos in range(0, len(b), 512):
                exchange(port, 3, tx, i, pos, b[pos : pos + 512])
    exchange(port, 4, tx)
    g, _, phase, m, _, seen, _ = map(int, exchange(port, 0).split()[2:])
    if (g, phase, m, seen) != (generation + 1, 1, mask, tx):
        raise ValueError("staged transaction mismatch")
    print("Staged. Review before apply", "--generation", g, "--tx", tx, "--mask", mask)


def connect(serial_id, wait):
    import cdc_flash
    import serial

    deadline = time.monotonic() + wait
    while True:
        matches = cdc_flash.stream_ports(serial_id)
        if len(matches) == 1:
            try:
                return serial.Serial(matches[0], 115200, timeout=2, write_timeout=3)
            except serial.SerialException:
                # Windows can list the new port before its device is openable.
                # No transaction has been sent yet. Never retry a write.
                if time.monotonic() >= deadline:
                    raise
        if len(matches) > 1 or time.monotonic() >= deadline:
            raise RuntimeError("expected exactly one matching USB serial")
        time.sleep(0.25)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--serial", required=True)
    p.add_argument("--wait", type=float, default=5)
    p.add_argument("action", choices=COMMANDS + ["list", "verify", "stage", "apply", "exit"])
    p.add_argument("--folder", type=Path)
    p.add_argument("--roles", nargs="+", choices=list(rs3.NAME.values()))
    p.add_argument("--output", type=Path)
    for flag in ("tx", "generation", "mask"):
        p.add_argument("--" + flag, type=int)
    a = p.parse_args()
    if not a.serial.strip() or a.wait < 0:
        p.error("supply the USB serial and a nonnegative wait interval")
    with connect(a.serial, a.wait) as port:
        time.sleep(0.35)
        port.reset_input_buffer()
        if a.action in COMMANDS:
            session, info = control(port, "info")
            print(a.serial, info)
            if a.action == "info":
                return
            if a.action == "screen" and not a.output:
                p.error("supply --output file")
            _, answer = control(port, a.action, session)
            print(answer)
            if answer == "NATIVE":
                if a.action == "screen":
                    screenshot(port, a.output)
                else:
                    print(port.read_until(b"\n", 256).decode().strip())
            return
        status = exchange(port, 0)
        print(status)
        g, _, phase, mask, _, tx, _ = map(int, status.split()[2:])
        port.timeout = 120
        if a.action == "list":
            for i in rs3.ORDER:
                print(rs3.NAME[i], exchange(port, 1, 0, i))
        elif a.action == "verify":
            print(exchange(port, 7))
        elif a.action == "exit":
            exchange(port, 6)
        elif a.action == "stage":
            if not a.folder or not a.roles or g != a.generation:
                p.error("supply --folder, --roles and matching --generation")
            stage(port, a.folder, sum(1 << i for i, n in rs3.NAME.items() if n in a.roles), g)
        elif a.action == "apply":
            if phase != 1 or (g, mask, tx) != (a.generation, a.mask, a.tx):
                p.error("supply exact staged generation, mask and transaction")
            print(exchange(port, 5, tx, mask, g))


if __name__ == "__main__":
    main()
