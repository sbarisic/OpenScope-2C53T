"""Measure CH1 ADC alignment from independent built-in GEN edges. Research only."""
import argparse
import json
from pathlib import Path
import struct
import sys
import time

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools/openscope_host"))
from openscope import proto
from openscope.stream import select, request, capabilities

# For a two-lane timing mismatch the image/carrier ratio is tan(pi*f*error).
MAX_PS = 1e12*np.arctan(10**(-30/20))/(np.pi*50e6)


def pair(frames):
    if len(frames) != 2 or any(f.cmd != 0x94 or len(f.payload) != 1048 for f in frames):
        raise ValueError("Expected two complete CH1 lanes")
    a,b = [f.payload for f in frames]
    gen, lane, flags, code, gain, count, header, rate = struct.unpack_from("<IBBBBHHI",a)
    if not gen or gen & 1 or lane or b[4] != 1 or a[:4]!=b[:4] or a[5:24]!=b[5:24] or \
            flags & 0xda != 0x42 or code>4 or gain>9 or count!=1024 or header!=24 or \
            rate!=125_000_000 or a[22:24]!=b"\x01\x00":
        raise ValueError("Stale, unordered or incompatible lane metadata")
    return dict(generation=gen, code=code, gain=gain, a=a[24:].hex(), b=b[24:].hex())


def capture(path, port, count):
    import serial
    dev = select(port)
    with path.open("x", encoding="ascii") as out, \
         serial.Serial(dev.device,115200,timeout=.025,write_timeout=.5) as s:
        info = capabilities(s)
        if info["mode"]:
            raise ValueError("Select Oscilloscope first")
        decoder = proto.Decoder()
        seen = set()
        end = time.monotonic()+4
        try:
            if request(s,0x2b,b"GEN1\x01",0x95) != b"\x01":
                raise ValueError("GEN not armed")
            time.sleep(.12)
            while time.monotonic()<end:
                s.write(proto.encode(0x2a))
                frames = []
                due = time.monotonic()+.35
                while time.monotonic()<due and len(frames)<2:
                    frames.extend(decoder.feed(s.read(2200)))
                    if frames and frames[0].cmd == 0x82:
                        raise ValueError("Scope refused pair, check trigger and capture mode")
                rec = pair(frames)
                if rec["generation"] in seen:
                    continue
                seen.add(rec["generation"])
                if len(seen)==1:  # discard a record that could predate arming
                    continue
                out.write(json.dumps(dict(rec,serial=dev.serial_number,build=info["build"]))+"\n")
                if len(seen)>count:
                    break
        finally:
            # Even a lost START acknowledgement must release the DAC.
            if request(s,0x2b,b"GEN1\x00",0x95) != b"\x00":
                raise ValueError("Check GEN shutdown on the handheld")
    print(len(seen)-1, "pairs written")


def edge(lane):
    x = np.asarray(lane,dtype=float)[1:]  # first SPI byte is invalid
    if len(x)!=1023 or not (np.all(x>0) and np.all(x<227)):
        raise ValueError("Missing or clipped lane")
    left, right = x[30:230], x[-230:-30]
    lo, hi = np.median(left), np.median(right)
    if abs(hi-lo)<32 or max(left.std(), right.std())>2:
        raise ValueError("Need one well-settled edge with at least 32 counts")
    v=(x-lo)/(hi-lo)
    times=[]
    for level in (.25,.5,.75):
        k, = np.where((v[1:]>=level)&(v[:-1]<level))
        if len(k)!=1 or not 230<=k[0]<790:
            raise ValueError("Ambiguous edge, noisy input or off-center trigger")
        i=k[0]
        times.append(i+(level-v[i])/(v[i+1]-v[i]))
    return np.array(times), lo, hi


def estimate(records):
    # Split by acquisition within each direction. Do not mix devices,
    # ranges or builds. Even and odd trials have separate edges.
    buckets = {1:[], -1:[]}
    for a,b in records:
        ta,la,ha = edge(a)
        tb,lb,hb = edge(b)
        scale=(ha-la)/(hb-lb)
        if not .85<scale<1.15:
            raise ValueError("Incompatible gain or edge direction")
        buckets[1 if ha>la else -1].append([ta[1]%1,scale,la-scale*lb,*((ta-tb)*8000)])
    if min(map(len,buckets.values()))<16:
        raise ValueError("Need at least 16 rising and 16 falling edges")
    fit, test = [np.vstack([np.asarray(v[i::2]) for v in buckets.values()]) for i in (0,1)]
    delay = np.median(fit[:,3:])
    checks=[]
    for v in buckets.values():
        for i in (0,1):
            trials=np.asarray(v[i::2])
            if len(np.unique(np.floor(8*trials[:,0])))<6:
                checks.append("insufficient phase diversity")
            if np.max(abs(np.median(trials[:,3:],axis=0)-delay))>MAX_PS:
                checks.append("direction or threshold bias")
    uncertainty = np.percentile(abs(test[:,3:]-delay),95)
    if uncertainty>MAX_PS:
        checks.append("held-out spread exceeds timing budget")
    if not 2000<delay<6000:
        checks.append("lanes not near half-period spacing")
    return dict(delay_ps=float(delay), gain=float(np.median(fit[:,1])),
                bias_counts=float(np.median(fit[:,2])), holdout_p95_ps=float(uncertainty),
                budget_ps=float(MAX_PS), rejected=sorted(set(checks)), qualified=False,
                reason="GEN edges cannot validate the response at 50 MHz", sample_rate=125_000_000)


def analyze(paths):
    identity=None
    records=[]
    seen=set()
    for path in paths:
        for line in path.read_text().splitlines():
            row=json.loads(line)
            key=(row["serial"],row["build"],row["gain"],row["code"])
            if identity is not None and key!=identity:
                raise ValueError("Cannot combine different devices, builds, ranges or timebases")
            identity=key
            if row["generation"] in seen:
                raise ValueError("Duplicate capture generation")
            seen.add(row["generation"])
            records.append([np.frombuffer(bytes.fromhex(row[k]),np.uint8) for k in ("a","b")])
    print(json.dumps(dict(estimate(records),identity=identity,pairs=len(records)),indent=2))


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("files",type=Path,nargs="+")
    p.add_argument("--port")
    p.add_argument("--gen-loopback",action="store_true",help="Temporarily enable GEN connected ONLY to CH1")
    p.add_argument("--count",type=int,default=48,choices=range(16,129),metavar="16..128")
    a=p.parse_args()
    if a.gen_loopback:
        if len(a.files)!=1 or not a.port:
            p.error("Supply --port and one new capture path")
        capture(a.files[0],a.port,a.count)
    else:
        analyze(a.files)
