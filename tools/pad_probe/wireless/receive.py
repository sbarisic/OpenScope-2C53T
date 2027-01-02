"""Receive signed 8-bit CH1 I/Q from the three-wire data link over UDP."""

import argparse
import json
import re
import signal
import secrets
import socket
import struct
import sys
import time
from pathlib import Path

here = Path(__file__).resolve().parent
sys.path[:0] = [
    str(here.parent / "wifi_bench"),
    str(here.parents[1] / "openscope_host"),
]
import bench
from openscope.device import Device


def crc_entry(v):
    for i in range(8):
        v = (v >> 1) ^ (0xA001 if v & 1 else 0)
    return v


CRC = [crc_entry(i) for i in range(256)]
HEADER = struct.Struct("<II8H")


def check_crc(block, expected):
    crc = 65535
    for v in block:
        crc = (crc >> 8) ^ CRC[(crc ^ v) & 255]
    return crc == expected


def signature(d):
    answer = d.shell("spi3 xfer e6 00 00 00 00 00 00 00")
    m = re.search(r"MISO: .. C3 E6 57 49 01 (..) (..)", answer)
    if not m:
        raise RuntimeError("Need the wireless instrument FPGA: " + answer[:140])
    return int(m[1] + m[2], 16)


def guard(d):
    if not d.shell("ui dump").startswith(
        "mode=0 "
    ) or "probe=0 output=0" not in d.shell("gen status"):
        raise RuntimeError("Select Oscilloscope with GEN off")
    return signature(d)


def tune(d, hz=0, cfg=0):
    step = round(hz * (1 << 32) / 12500000)
    cmd = struct.pack(">BIH", 0xE7, step, cfg)
    d.shell("spi3 xfer " + cmd.hex(" "))
    if signature(d) != cfg:
        raise RuntimeError("Tuner readback mismatch")


def run(d, p, a, out):
    info = bench.status(p, "IQ1")
    if "net=1 " not in info:
        raise RuntimeError("Run join first")
    addr = re.search(r" ip=([0-9.]+)", info)[1], bench.PORT
    token = secrets.randbelow(0xFFFFFFFF) + 1
    cfg = (secrets.randbelow(255) + 1) << 8 | (a.test << 7) | (a.gain << 5) | a.div
    rate = 12500000 / a.div
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock, socket.socket(
        socket.AF_INET, socket.SOCK_DGRAM
    ) as relay:
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 2**21)
        sock.connect(addr)
        local = sock.getsockname()[0]
        sock.settimeout(0.08)
        cmd = f"stream {cfg} {a.ms} {token} {local}\n"
        if bench.command(p, f"sender {a.core}\n".encode()) != "OK":
            raise RuntimeError("Need the wireless ESP32 build with sender selection")
        tune(d, a.hz, cfg)
        if bench.command(p, cmd.encode()) != "READY":
            raise RuntimeError("ESP not ready")
        sock.send(struct.pack("<I", token))
        t0 = time.monotonic()
        first = last = end = gap = lag = 0
        complete = reply = None
        highest = lastseq = -1
        received = bad = reorder = holes = 0
        seen = set()
        hist = [0] * 256
        # A bitmap of sequence numbers is unnecessary for streaming. Limit
        # duplicate detection to the last few seconds even on long captures.
        deadline = t0 + a.ms / 1000 + 15 if a.ms else float("inf")
        heartbeat = t0
        stop_requested = False
        stopping = False

        def stop(*_):
            nonlocal stop_requested
            stop_requested = True

        saved = signal.signal(signal.SIGINT, stop)
        next_check = t0
        try:
            while time.monotonic() < deadline:
                try:
                    raw = sock.recv(2048)
                except socket.timeout:
                    raw = None
                now = time.monotonic()
                if not reply and now - (last or t0) > 8:
                    raise RuntimeError("No valid I/Q packets for eight seconds")
                if stop_requested and not stopping and not reply:
                    p.write(b"!")
                    stopping = True
                    deadline = now + 15
                if not a.ms and not stopping and not reply and now >= heartbeat:
                    heartbeat = now + 1
                    p.write(b"+")
                    if received:
                        print(
                            f"{received*720:,} I/Q pairs, {holes} discontinuities, {bad} invalid",
                            flush=True,
                        )
                if now > next_check and not reply:
                    if p.in_waiting:
                        reply = p.readline().decode().strip()
                        if not reply.startswith("END "):
                            raise RuntimeError(reply)
                        complete = {
                            k: int(v) for k, v in re.findall(r"(\w+)=(-?\d+)", reply)
                        }
                        end = now
                    next_check = now + 0.06
                if raw:
                    if len(raw) != 1464:
                        bad += 1
                        continue
                    key, id, conf, *meta = HEADER.unpack_from(raw)
                    if key != token or conf != cfg or id in seen:
                        bad += 1
                        continue
                    payload = raw[24:]
                    valid = True
                    for i in range(3):
                        part = payload[i * 480 : (i + 1) * 480]
                        if not check_crc(part, meta[3 + i]):
                            valid = False
                        if a.test and (
                            part[::2] != bytes(range(240))
                            or part[1::2] != bytes([meta[i] & 255]) * 240
                        ):
                            valid = False
                        if lastseq >= 0 and (lastseq + 1) & 65535 != meta[i]:
                            holes += 1
                        lastseq = meta[i]
                    if not valid:
                        bad += 1
                        continue
                    if id < highest:
                        reorder += 1
                    highest = max(highest, id)
                    seen.add(id)
                    if len(seen) > 8192:
                        seen = {n for n in seen if n > highest - 4096}
                    if not received:
                        first = now
                    else:
                        gap = max(gap, now - last)
                    lag = max(lag, now - first - id * 720 / rate)
                    last = now
                    received += 1
                    for v in payload[::47]:
                        hist[v] += 1
                    if out:
                        out.write(payload)
                    if a.forward:
                        relay.sendto(payload, ("127.0.0.1", a.forward))
                if complete and (
                    received >= complete["sent"] or now - max(end, last) > 1.5
                ):
                    break
        finally:
            signal.signal(signal.SIGINT, saved)
            if not complete:
                p.write(b"!\n")
                p.timeout = 10
                print(p.readline().decode().strip(), file=sys.stderr)
        if not complete:
            raise RuntimeError("No end report")
        seconds = complete["us"] / 1e6
        samples = received * 720
        measured = (
            (complete["frames"] * 720 + complete["tail"] * 240) / seconds
            if seconds
            else 0
        )
        result = dict(
            hz=a.hz,
            div=a.div,
            gain=a.gain,
            test=a.test,
            ms=a.ms,
            **complete,
            received=received,
            missing=complete["sent"] - received,
            bad=bad,
            reorder=reorder,
            holes=holes,
            gap_ms=round(gap * 1000, 3),
            lag_ms=round(lag * 1000, 3),
            iq_s=round(measured, 1),
            mbps=round(samples * 16 / 1e6 / max(seconds, last - first, 0.001), 4),
            levels=sum(v > 0 for v in hist),
            clip_pct=round(100 * (hist[127] + hist[128]) / max(1, sum(hist)), 3),
        )
        result["clean"] = bool(
            complete["pins"]
            and highest + 1 == received
            and (seconds >= a.ms / 1000 if a.ms else stopping)
            and abs(measured - rate) < rate * 0.005
            and received > 0
            and not any(
                result[k]
                for k in (
                    "missing",
                    "bad",
                    "reorder",
                    "holes",
                    "gaps",
                    "ring",
                    "drops",
                    "dma",
                    "invalid",
                    "crc",
                )
            )
        )
        return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "action", choices=("join", "status", "leave", "probe", "capture", "stop")
    )
    parser.add_argument("--scope", default="COM16")
    parser.add_argument("--esp", default="COM18")
    parser.add_argument("--hz", type=int, default=1500000)
    parser.add_argument(
        "--div", type=int, choices=range(10, 26), default=25, help="12.5 MHz / divisor"
    )
    parser.add_argument("--gain", type=int, choices=range(4), default=1)
    parser.add_argument("--test", action="store_true")
    parser.add_argument(
        "--ms",
        type=int,
        default=10000,
        help="duration in milliseconds, 0 streams until Ctrl+C",
    )
    parser.add_argument(
        "--core", type=int, choices=(0, 1), default=0, help="ESP32 network sender CPU"
    )
    parser.add_argument("--log", type=Path)
    parser.add_argument("--out", type=Path, help="New interleaved signed 8-bit IQ file")
    parser.add_argument(
        "--forward", type=int, help="Relay 1440-byte IQ packets to localhost UDP port"
    )
    a = parser.parse_args()
    if (
        (a.ms != 0 and not 100 <= a.ms <= 3600000)
        or not 0 <= a.hz <= 6250000
        or (a.forward is not None and not 1 <= a.forward <= 65535)
    ):
        parser.error("Check duration, frequency and port")
    with bench.open_port(a.esp) as p:
        print(bench.status(p, "IQ1"), flush=True)
        if a.action == "status":
            return
        if a.action == "join":
            return bench.join(p, "IQ1")
        if a.action == "leave":
            return print(bench.command(p, b"leave\n"))
        d = Device.open(a.scope, timeout=2)
        try:
            guard(d)
            try:
                if a.action == "stop":
                    return
                if a.action == "probe":
                    tune(d, a.hz, 0x55 << 8 | a.test << 7 | a.gain << 5 | a.div)
                    return print(bench.command(p, b"probe\n"))
                out = a.out.open("xb") if a.out else None
                try:
                    record = run(d, p, a, out)
                finally:
                    if out:
                        out.close()
                row = json.dumps(record)
                print(row, flush=True)
                if a.log:
                    with a.log.open("a") as f:
                        print(row, file=f)
                if not record["clean"]:
                    raise SystemExit(2)
            finally:
                tune(d)
        finally:
            d.close()


if __name__ == "__main__":
    main()
