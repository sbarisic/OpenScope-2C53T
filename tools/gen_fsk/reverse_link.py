"""One finite GEN -> ESP32 bench packet. No updates, no background transmitter."""

import argparse
import concurrent.futures
import math
from pathlib import Path
import re
import sys
import time
import zlib

import numpy as np
import serial
import serial.tools.list_ports

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "scripts"))
from cdc_flash import stream_ports


def crc(data):
    c = 0
    for b in data:
        c ^= b
        for _ in range(8):
            c = ((c << 1) ^ (7 if c & 128 else 0)) & 255
    return c


def pair(reg):
    return [((reg & g).bit_count() & 1) for g in (0o171, 0o133)]


# Fixed PN mask to keep long runs of constant data from starving a tone.
mask = np.unpackbits(
    np.frombuffer(bytes.fromhex("d297cb4369ac8de1"), dtype="u1")
).astype(int)


def encode(data):
    if len(data) != 3:
        raise ValueError("expected three bytes")
    u = data + bytes([crc(data)])
    s = u[-1] & 63
    bits = []
    for b in np.unpackbits(np.frombuffer(u, dtype="u1")):
        s = (s << 1) | int(b)
        bits.extend(pair(s))
        s &= 63
    return "".join(map(str, np.array(bits) ^ mask))


def decode(y):
    # One column per initial state. Final state must equal initial state.
    cost = np.full((64, 64), -np.inf)
    np.fill_diagonal(cost, 0)
    reg = np.arange(128)
    sym = np.array([pair(int(i)) for i in reg]) * 2 - 1
    hist = []
    for v in (np.asarray(y) * (1 - 2 * mask)).reshape(-1, 2):
        options = cost[reg // 2] + (sym @ v)[:, None]
        hist.append(options[64:] > options[:64])
        cost = np.maximum(options[64:], options[:64])
    first = state = int(np.argmax(cost.diagonal()))
    bits = []
    for back in hist[::-1]:
        bits.append(state & 1)
        state = (state >> 1) + 32 * int(back[state, first])
    if first != state:
        raise ValueError("invalid closed path")
    msg = np.packbits(bits[::-1]).tobytes()
    return msg[:3], crc(msg) == 0


def classify(z, start, hz, r, n, ppm=None, lag=0.002):
    # Estimate the common fractional clock offset from the whole burst's
    # two coherent spectral lines, independent of symbol contents.
    ix = round((start + lag) * 5000)
    length = 5000 // r
    x = z[ix : ix + n * length]
    t = np.arange(len(x)) / 5000
    frames = x[:, None] * np.exp(-2j * np.pi * t[:, None] * np.array([-500, 500]))
    if ppm is None:
        # Narrow search centered at +28 ppm from the separate 25 kHz CW run.
        a = np.sum(frames.reshape(-1, 5, 2), axis=1)
        tt = t[::5]
        grid = np.linspace(18, 38, 201)
        amps = a
        metric = np.linalg.norm(
            np.exp((-2j * np.pi * hz * 1e-6) * np.outer(grid, tt)) @ amps, axis=1
        )
        ppm = grid[metric.argmax()]
    u = frames * np.exp(-2j * np.pi * t[:, None] * ppm * hz / 1e6)
    a = u.reshape(n, length, 2).mean(axis=1)
    # USB start has sub-symbol uncertainty, so learn a separate phase per
    # tone, without consulting the test payload. Both advance at the same offset.
    phi = np.angle(a.mean(axis=0))
    p = (a * np.exp(-1j * phi)).real
    return (p[:, 1] - p[:, 0]), abs(a[:, 1]) - abs(a[:, 0]), ppm, a


def expect(condition, reason):
    if not condition:
        raise RuntimeError(reason)


def tx(p, hz, rate, bits, t0):
    time.sleep(max(0, t0 + 0.65 - time.perf_counter()))
    p.reset_input_buffer()
    start = time.perf_counter() - t0
    p.write(f"genfsk {hz} {rate} 1 {bits}\r\n".encode("ascii"))
    response = bytearray()
    deadline = t0 + start + len(bits) / rate + 1
    while time.perf_counter() < deadline:
        response.extend(p.readline())
        if b"FSK END" in response or b"FSK REJECT" in response:
            break
    expect(
        b"FSK START\r\n" in response and b"FSK END 0\r\n" in response, repr(response)
    )
    return start


def capture(args, bits):
    ports = stream_ports(args.scope_serial)
    expect(len(ports) == 1, "Expected one OpenScope with this serial number")
    esp_ports = [
        p.device
        for p in serial.tools.list_ports.comports()
        if p.serial_number == args.esp_serial and p.vid == 0x1A86
    ]
    expect(
        len(esp_ports) == 1 and ports != esp_ports,
        "Expected one separate ESP32 USB adapter",
    )
    secs = math.ceil(len(bits) / args.rate + 1.25)
    with serial.Serial(
        esp_ports[0], 921600, timeout=2, write_timeout=1
    ) as esp, serial.Serial(ports[0], 115200, timeout=0.25, write_timeout=0.5) as scope:
        time.sleep(1.6)
        esp.reset_input_buffer()
        esp.write(b"status\n")
        expect(
            esp.readline().startswith(b"ESP-RX ADC1 GPIO33 bias GPIO18 idle"),
            "Unexpected receiver",
        )
        esp.write(f"fast2 {args.hz} {secs}\n".encode())
        expect(esp.readline().strip().endswith(b"ok=1"), "GPIO33 bias rejected")
        size = secs * 20000
        begin = esp.readline().split()
        t0 = time.perf_counter()
        expect(
            begin == [b"BEGIN", b"2000000", str(args.hz).encode(), str(size).encode()],
            repr(begin),
        )
        with concurrent.futures.ThreadPoolExecutor(1) as pool:
            future = pool.submit(tx, scope, args.hz, args.rate, bits, t0)
            data = bytearray()
            while len(data) < size:
                if future.done():
                    future.result()
                chunk = esp.read(min(4096, size - len(data)))
                expect(chunk, "Short IQ stream")
                data.extend(chunk)
            status = esp.readline().decode("ascii").strip()
            start = future.result()
        f = dict(re.findall(r"(\w+)=(-?\w+)", status))
        expect(
            status.startswith("END ")
            and all(f.get(k) == "0" for k in ("lost", "bad", "rail", "err"))
            and int(f["bytes"]) == size
            and int(f["count"]) == 2000000 * secs
            and int(f["crc"], 16) == zlib.crc32(data),
            status,
        )
        print(status)
        x = np.frombuffer(data, "<i2").astype(float)
        return x[::2] + 1j * x[1::2], start


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--scope-serial", required=True)
    parser.add_argument("--esp-serial", required=True)
    parser.add_argument("--hz", type=int, default=24439)
    parser.add_argument(
        "--rate", type=int, choices=[4, 5, 8, 10, 20, 25, 40, 50], default=5
    )
    parser.add_argument(
        "--send", required=True, help="three ASCII bytes, starts one GEN burst"
    )
    parser.add_argument("--save", type=Path)
    args = parser.parse_args()
    if not 6000 <= args.hz <= 24500 or not args.send.isascii() or len(args.send) != 3:
        parser.error("Center 6000..24500 Hz and three ASCII characters required")
    bits = encode(args.send.encode())
    z, start = capture(args, bits)
    if args.save:
        np.savez(args.save, z=z, bits=bits, rate=args.rate, hz=args.hz, start=start)
    soft, _, ppm, _ = classify(z, start, args.hz, args.rate, 64)
    data, ok = decode(soft)
    # Expected bits enter only scoring, never acquisition or decoding.
    errors = np.count_nonzero((soft > 0) != (np.array(list(bits)) == "1"))
    print(
        f"{args.rate} bit/s, {ppm:+.1f} ppm, {errors}/64 raw errors, received {data!r}, CRC {ok}"
    )
    if not ok or data != args.send.encode():
        raise SystemExit(1)


if __name__ == "__main__":
    main()
