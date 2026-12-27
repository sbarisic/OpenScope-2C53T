"""Lossless CH1 capture. Spool wire bytes before doing expensive expansion."""
import functools
import json
import operator
import secrets
import struct
import subprocess
import time
from pathlib import Path
from .link import AT32_VCP, NoDevice

CLOCK = 12_500_000


def parser(p):
    p.add_argument("action", choices=("info", "enter", "capture", "exit"))
    p.add_argument("--seconds", type=float, default=10)
    p.add_argument("--output", type=Path)
    p.add_argument("--range", type=int, choices=range(10), default=0)
    p.add_argument("--ac", action="store_true")
    rate = p.add_mutually_exclusive_group()
    rate.add_argument("--rate", type=int)
    rate.add_argument("--divisor", type=int, choices=range(2, 51))
    p.add_argument("--source", type=int, choices=range(7), default=0)
    p.add_argument("--v1", action="store_true")


def packet(cmd, data):
    b = struct.pack(">BH", cmd, len(data)) + data
    return b'\xaa' + b + bytes([functools.reduce(operator.xor, b)])


class Frames:
    def __init__(self):
        self.buf = bytearray()
        self.errors = 0

    def feed(self, chunk):
        b = self.buf
        b.extend(chunk)
        while b:
            pos = b.find(170)
            if pos < 0:
                b.clear()
                return
            del b[:pos]
            if len(b) < 4:
                return
            cmd, n = struct.unpack_from(">BH", b, 1)
            # The CH1 pair tool uses request() for both GEN lease edges.
            # Its one-byte ACK is distinct from the 0x94 waveform data.
            if n > 540 or (cmd not in (0x82, 0x98, *range(0xa0, 0xa7))
                           and (cmd != 0x95 or n != 1)):
                del b[0]
                self.errors += 1
                continue
            if len(b) < n+5:
                return
            if functools.reduce(operator.xor, b[1:n+5]):
                del b[0]
                self.errors += 1
                continue
            yield cmd, bytes(b[4:n+4])
            del b[:n+5]


class Refused(ValueError):
    pass


def request(s, cmd, payload, expected):
    s.write(packet(cmd, payload))
    fr = Frames()
    until = time.monotonic()+2
    while time.monotonic() < until:
        for code, data in fr.feed(s.read(1024)):
            if code == 0x82:
                raise Refused(f"Device refused command {cmd:02x} ({data.hex()})")
            if code == expected:
                return data
    raise TimeoutError(f"No reply to {cmd:02x}")


def ports():
    from serial.tools.list_ports import comports
    return [p for p in comports() if (p.vid, p.pid) == AT32_VCP]


def select(port=None, identity=None):
    matches = [p for p in ports() if (not port or port == p.device) and
               (not identity or identity == p.serial_number)]
    if not matches:
        raise NoDevice("no OpenScope found with the selected USB identity")
    if len(matches) != 1 or not matches[0].serial_number:
        raise NoDevice("Expected one identifiable OpenScope. Specify --port if necessary.")
    return matches[0]


def capabilities(s, ext=7):
    p = request(s, 0x30, bytes((2, ext)), 0xa0)
    if len(p) < 19 or p[0] != 2 or int.from_bytes(p[4:8], "little") != CLOCK or \
            len(p) != 18+p[13]+int(ext >= 3):
        raise ValueError("Invalid streaming capabilities")
    return dict(mode=p[1], codecs=p[12], divisors=list(p[14:14+p[13]]),
                groups=p[-5] if ext >= 3 else 0, build=p[-4:].hex())


def decoder():
    root = Path(__file__).parent / "codec"
    dll = root / "bin/Release/net10.0/Codec.dll"
    if not dll.is_file() or any(p.stat().st_mtime > dll.stat().st_mtime for p in root.glob("*.cs")):
        subprocess.run(["dotnet", "build", str(root/"Codec.csproj"), "-c", "Release"],
                       check=True)
    return dll


def decode(dll, wire, raw, index, session, group, source, divisor):
    p = subprocess.run(["dotnet", str(dll), str(wire), str(raw), str(index),
                        str(session), str(group), str(source), str(divisor)],
                       stdout=subprocess.PIPE, check=True, text=True)
    return json.loads(p.stdout)


def collect(s, a, info, identity, requested=lambda: False):
    d = a.divisor or 50
    if a.rate is not None:
        if a.rate <= 0 or CLOCK % a.rate:
            raise ValueError("Use --divisor for non-integral rates")
        d = CLOCK // a.rate
    if info["mode"] != 1 or d not in info["divisors"] or not 0 < a.seconds <= 86400:
        raise ValueError("Need idle streaming mode, a supported rate and a bounded duration")
    if a.v1 and (d != 50 or a.source > 3):
        raise ValueError("V1 supports D=50 and sources 0..3")
    if a.output is None:
        raise ValueError("Specify --output BASENAME")
    dll = decoder()
    wire, raw, index = [Path(str(a.output)+suffix) for suffix in (".wire",".u8",".jsonl")]
    if any(p.exists() for p in (wire,raw,index)):
        raise ValueError("Recording already exists")
    group = 0
    if not a.source and d == 2:
        group = info["groups"]
    if not a.source and 5 <= d <= 11:
        group = capabilities(s, 4)["groups"]
    session = secrets.randbelow(0xffffffff)+1
    sid = struct.pack("<I", session)
    start = sid + bytes((a.range, a.ac, a.source))
    if not a.v1:
        start += bytes((d, info["codecs"])) + (bytes([group]) if group else b"")
    meta = dict(serial=identity, session=session, clock=CLOCK, divisor=d, source=a.source,
                ac=a.ac, range=a.range, groups=group, version=1 if a.v1 else 2, caps=info)
    state = None
    stopped = running = False
    fr = Frames()
    backlog = 0
    error = None
    with index.open("x", encoding="ascii") as f, wire.open("xb", buffering=262144) as spool:
        f.write(json.dumps(meta)+"\n")
        f.flush()
        try:
            s.write(packet(0x31, start))
            deadline = time.monotonic()+2
            stop_at = heartbeat = float("inf")
            stopping = False
            poll_at = 0
            while not stopped:
                now = time.monotonic()
                if now > deadline:
                    raise TimeoutError("Lost session acknowledgment")
                if running and not stopping and now >= poll_at:
                    poll_at = now + .1
                    if requested():
                        stop_at = now
                if not stopping and now >= stop_at:
                    stopping = True
                    s.write(packet(0x32, sid))
                    deadline = now+3
                elif not stopping and now >= heartbeat:
                    s.write(packet(0x33, sid))
                    heartbeat = now+1
                backlog = max(backlog, s.in_waiting)
                chunk = s.read(8192)
                spool.write(chunk)
                for code, p in fr.feed(chunk):
                    if code == 0x82:
                        raise ValueError("Stream request refused "+p.hex())
                    if code != 0xa1 or len(p) not in (44,50,51) or p[4:8] != sid:
                        continue
                    if p[8:12]!=sid or p[3]!=a.source or p[12:14]!=start[4:6] or \
                            p[0]!=meta["version"] or (not a.v1 and p[48:]!=start[7:]):
                        raise ValueError("Negotiated settings mismatch")
                    state = struct.unpack_from("<QQQI", p, 16)
                    if p[1] == 2:
                        if not running:
                            running = True
                            stop_at = time.monotonic()+a.seconds
                            heartbeat = time.monotonic()+1
                        if not stopping:
                            deadline = time.monotonic()+3
                    elif p[1] == 1 and stopping:
                        stopped = True
                    else:
                        raise ValueError("Capture stopped unexpectedly")
        except (KeyboardInterrupt, OSError, ValueError) as exc:
            error = str(exc) or "Interrupted"
        finally:
            if not stopped:
                try:
                    s.write(packet(0x32, sid))
                except OSError:
                    pass
    summary = decode(dll,wire,raw,index,session,group,a.source,d)
    summary.update(stopped=stopped, error=error, rx_errors=fr.errors, host_backlog=backlog,
                   counters=state, unknown_tail=not stopped)
    with index.open("a", encoding="ascii") as f:
        f.write(json.dumps(dict(final=summary))+"\n")
    print(json.dumps(summary))
    return int(bool(error or fr.errors or not summary["samples"] or
                    any(summary[k] for k in ("bad","rejected","wrong","gap")) or
                    state and (state[0]!=summary["next"] or any(state[1:]))))


def run(a):
    import serial
    from .handoff import owner
    if a.action == "exit":
        from .device import Device
        dev = Device.open(a.port)
        try:
            print(dev.link.port, "Instrument")
        finally:
            dev.close()
        return 0
    port = select(a.port)
    with serial.Serial(port.device,115200,timeout=.025,write_timeout=1,exclusive=True) as s:
        info = capabilities(s)
        if a.action == "info":
            print(json.dumps(info))
            return 0
        if a.action == "capture":
            with owner(port.serial_number) as requested:
                try:
                    return collect(s,a,info,port.serial_number,requested)
                finally:
                    s.close()
        enter = a.action == "enter"
        if enter and info["mode"] == 0:
            current = request(s,0x2e,b"",0x98)
            if len(current)!=3 or current[2] or request(s,0x2e,current[:2]+b"\x04",0x98)!=current[:2]+b"\x01":
                raise ValueError("Mode change pending or refused")
            time.sleep(.65)  # keep DTR raised through the reset boundary
        else:
            raise ValueError("Check mode and stop any live session before switching")
    until = time.monotonic()+20
    while time.monotonic() < until:
        time.sleep(.35)
        try:
            p = select(identity=port.serial_number)
            with serial.Serial(p.device,115200,timeout=.025,write_timeout=1,exclusive=True) as s:
                if capabilities(s)["mode"] == int(enter):
                    print(p.device, "Streaming" if enter else "Instrument")
                    return 0
        except (NoDevice, OSError):
            pass
    raise NoDevice("Same instrument did not confirm the requested image. Check the handheld.")
