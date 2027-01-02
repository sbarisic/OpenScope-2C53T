"""Temporary Wi-Fi TX bench for the wired BA board. Never pass credentials as arguments."""

import argparse
import json
import re
import secrets
import socket
import struct
import sys
import time
from pathlib import Path

import serial

PAYLOAD = 1440
BATCH = 8
FRAME = PAYLOAD + 8
PORT = 49170


def reference():
    states = [0x362C5B, 0x5A7369, 0x6E8531]
    result = bytearray()
    acc = bits = 0
    # Ignore the first five symbols after three clocks of latency.
    for i in range(5 + PAYLOAD * BATCH * 8 // 3):
        value = sum((x >> 22) << j for j, x in enumerate(states))
        states = [((x << 1) & 0x7FFFFF) | (((x >> 22) ^ (x >> 17)) & 1) for x in states]
        if i >= 5:
            acc |= value << bits
            bits += 3
            if bits >= 8:
                result.append(acc & 255)
                acc >>= 8
                bits -= 8
    return [bytes(result[i : i + PAYLOAD]) for i in range(0, len(result), PAYLOAD)]


def command(p, data):
    p.write(data)
    return p.readline().decode("ascii", errors="replace").strip()


def status(p, signature="WB1"):
    state = command(p, b"status\n")
    if not state.startswith(signature + " idle pins=1 "):
        raise RuntimeError("Not idle with all inputs parked")
    return state


def join(p, signature="WB1"):
    import tkinter as tk
    from tkinter import ttk

    root = tk.Tk()
    root.title("OpenScope   /   ESP32 Wi-Fi test")
    root.attributes("-topmost", True)
    root.resizable(False, False)
    f = ttk.Frame(root, padding=22)
    f.grid()
    ttk.Label(
        f, text="Connect the ESP32 on " + p.port, font=("Segoe UI", 13, "bold")
    ).grid(sticky="w")
    ttk.Label(
        f,
        text="Use a 2.4 GHz network on this PC’s LAN.\nSent locally over USB. No credentials saved.",
        padding=(0, 8, 0, 16),
    ).grid(sticky="w")
    ttk.Label(f, text="Network name (SSID)").grid(sticky="w")
    name = ttk.Entry(f, width=48)
    name.grid(sticky="ew", pady=(3, 10))
    ttk.Label(f, text="Wi-Fi password").grid(sticky="w")
    key = ttk.Entry(f, show="*", width=48)
    key.grid(sticky="ew", pady=(3, 12))
    msg = ttk.Label(f, text="Ready", wraplength=320)
    msg.grid(sticky="w")
    joined = False

    def send(event=None):
        nonlocal joined
        if button.instate(["disabled"]):
            return
        ssid, password = name.get().encode(), key.get().encode()
        if not (1 <= len(ssid) <= 32 and 8 <= len(password) <= 63):
            msg.configure(text="Check the network name and WPA password length.")
            return
        button.state(["disabled"])
        msg.configure(text="Connecting…")
        root.update_idletasks()
        key.delete(0, "end")
        p.timeout = 20
        try:
            answer = command(
                p, b"join\n" + bytes([len(ssid), len(password)]) + ssid + password
            )
            joined = answer.startswith(signature + " idle pins=1 net=1 ")
        finally:
            p.timeout = 2
        if joined:
            root.destroy()
        else:
            msg.configure(
                text="Could not join. Check the name, 2.4 GHz coverage and password."
            )
            button.state(["!disabled"])

    button = ttk.Button(f, text="Connect", command=send)
    button.grid(sticky="e", pady=(8, 0))
    root.bind("<Return>", send)
    name.focus_set()
    root.mainloop()
    if not joined:
        raise SystemExit("Join cancelled")
    print(status(p, signature), flush=True)


def open_port(name):
    p = serial.Serial(None, 115200, timeout=2, write_timeout=2)
    p.port = name
    p.dtr = p.rts = False
    p.open()
    time.sleep(0.25)
    p.reset_input_buffer()
    return p


def run(p, ref, proto, source, rate, ms):
    if not (0 <= rate <= 60000 and 100 <= ms <= 60000):
        raise ValueError("Rate must be 0..60000 kbit/s and duration 100..60000 ms")
    state = status(p)
    if "net=1 " not in state:
        raise RuntimeError("Run join first")
    ip = re.search(r" ip=([0-9.]+)", state)[1]
    addr = ip, PORT
    tcp = proto == "tcp"
    fpga = source == "fpga"
    source_id = {"local": 0, "fpga": 1, "held": 2}[source]
    token = secrets.randbelow(0xFFFFFFFF) + 1
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as route:
        route.connect(addr)
        local = route.getsockname()[0]
    with socket.socket(
        socket.AF_INET, socket.SOCK_STREAM if tcp else socket.SOCK_DGRAM
    ) as s:
        s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 2**20)
        s.settimeout(2)
        cmd = f"run {int(tcp)} {source_id} {rate} {ms} {token} {local}\n"
        if command(p, cmd.encode()) != "READY":
            raise RuntimeError("Socket setup failed")
        s.connect(addr)
        s.sendall(struct.pack("<I", token))
        s.settimeout(0.15)
        started = time.monotonic()
        deadline = started + ms / 1000 + 7
        check = started + 0.1
        finish = first = last = gap = lag = 0
        repeated = order = corrupt = 0
        highest = -1
        seen = set()
        buf = b""
        reply = ""
        while time.monotonic() < deadline:
            try:
                raw = s.recv(65536)
            except socket.timeout:
                raw = None
            now = time.monotonic()
            if raw:
                if not tcp and len(raw) != FRAME:
                    corrupt += 1
                    continue
                buf += raw
                while len(buf) >= FRAME:
                    tag, seq = struct.unpack_from("<II", buf)
                    if tag != token or buf[8:FRAME] != ref[seq % BATCH]:
                        corrupt += 1
                    elif seq in seen:
                        repeated += 1
                    else:
                        order += seq < highest
                        highest = max(highest, seq)
                        seen.add(seq)
                        if not first:
                            first = now
                        else:
                            gap = max(gap, now - last)
                        if rate:
                            lag = max(lag, now - first - seq * PAYLOAD * 0.008 / rate)
                        last = now
                    buf = buf[FRAME:]
            if not reply and now >= check:
                if p.in_waiting:
                    reply = p.readline().decode("ascii").strip()
                    finish = now
                check = now + 0.05
            if tcp and raw == b"":
                break
            if reply and not tcp and reply.startswith("END "):
                sent = re.search(r"sent=(\d+)", reply)
                if (
                    sent
                    and len(seen) == int(sent[1])
                    and now - max(last, finish) > 0.10
                ):
                    break
            if reply and now - max(last, finish) > 2:
                break
        if not reply:
            reply = p.readline().decode("ascii").strip()
        if not reply.startswith("END "):
            raise RuntimeError("Missing completion report")
    fields = {k: int(v) for k, v in re.findall(r"(\w+)=(-?\d+)", reply)}
    if (
        fields.get("source_id", source_id) != source_id
        or fields["err"]
        or not fields["pins"]
        or fields["blocks"] != ((fields["sent"] + 7) // 8 if fpga else 0)
    ):
        raise RuntimeError(reply)
    seconds = max(fields["us"] / 1e6, last - started)
    received = len(seen)
    result = dict(
        proto=proto,
        source=source,
        kbps=rate,
        duration_ms=ms,
        **fields,
        received=received,
        missing=fields["sent"] - received,
        corrupt=corrupt + bool(buf),
        reorder=order,
        repeats=repeated,
        max_seq=highest,
        seconds=round(seconds, 5),
        first_ms=round((first - started) * 1000, 2) if first else None,
        lag_ms=round(lag * 1000, 2) if rate else None,
        gap_ms=round(gap * 1000, 2),
        mbps=round(received * PAYLOAD * 8 / seconds / 1e6, 4),
    )
    result["clean"] = (
        received > 0
        and not any(result[k] for k in ("missing", "corrupt", "reorder", "repeats"))
        and highest == received - 1
        and fields["us"] >= ms * 1000
    )
    # Coverage is separate from packet integrity. A blocked socket may accept
    # every byte at a fraction of the requested rate.
    result["power"] = (
        int(re.search(r" power=(\d+)", state)[1]) if " power=" in state else None
    )
    result["ps"] = int(re.search(r" ps=(\d+)", state)[1]) if " ps=" in state else None
    result["paced_ok"] = bool(
        rate
        and result["clean"]
        and not fields.get("late", 0)
        and result["mbps"] * 1000 >= 0.98 * rate
    )
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--esp", required=True)
    parser.add_argument("--scope")
    parser.add_argument(
        "--power",
        type=int,
        help="Request a Wi-Fi power cap in quarter dBm before a run (8..78)",
    )
    parser.add_argument("--log", type=Path)
    parser.add_argument("action", choices=("join", "leave", "status", "run"))
    parser.add_argument(
        "--case",
        nargs=4,
        action="append",
        metavar=("TRANSPORT", "SOURCE", "KBPS", "MS"),
    )
    args = parser.parse_args()
    with open_port(args.esp) as p:
        print(status(p), flush=True)
        if args.action == "status":
            return
        if args.action == "join":
            return join(p)
        if args.action == "leave":
            print(command(p, b"leave\n"))
            return
        if not args.case or not args.log:
            parser.error("Provide --case and --log")
        if args.power is not None:
            if not 8 <= args.power <= 78:
                parser.error("Expected --power from 8 to 78")
            reply = command(p, f"tx {args.power}\n".encode())
            if not reply.startswith("WB1 idle pins=1 net=1 "):
                raise RuntimeError("Could not request power cap")
            print(reply, flush=True)
        ref = reference()
        sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "triple"))
        from sweep import Device, idle

        d = Device.open(args.scope, timeout=2) if args.scope else None
        try:
            with args.log.open("a") as f:
                for proto, source, rate, ms in args.case:
                    if proto not in ("tcp", "udp") or source not in (
                        "local",
                        "fpga",
                        "held",
                    ):
                        parser.error("Expected tcp/udp, local/fpga/held")
                    if source != "local":
                        if not d:
                            parser.error("FPGA test requires --scope")
                        idle(d)
                    rec = run(p, ref, proto, source, int(rate), int(ms))
                    if source != "local":
                        idle(d)
                    print(json.dumps(rec), file=f, flush=True)
                    print(
                        proto,
                        source,
                        rate,
                        ms,
                        rec["mbps"],
                        "Mbit/s",
                        "missing",
                        rec["missing"],
                        "reorder",
                        rec["reorder"],
                        "bad",
                        rec["corrupt"],
                        "gap",
                        rec["gap_ms"],
                        "ms",
                        "retries",
                        rec["retries"],
                        "RSSI",
                        rec["rssi"],
                        "clean",
                        rec["clean"],
                        "late",
                        rec["late"],
                        "paced",
                        rec["paced_ok"],
                        flush=True,
                    )
                    if rec["corrupt"]:
                        raise RuntimeError("Payload error")
                    time.sleep(0.2)
        finally:
            if d:
                d.close()
        print(status(p), flush=True)


if __name__ == "__main__":
    main()
