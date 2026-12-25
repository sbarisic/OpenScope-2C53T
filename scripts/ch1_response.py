#!/usr/bin/env python3
"""Measure a known square-wave tone in independent OpenScope snapshots."""
import argparse
import base64
import json
from pathlib import Path
import numpy as np


def crossings(x, low, high):
    """Hysteretic rising crossings, linearly interpolated in samples."""
    mid = (low+high)*.5
    arm = low+(high-low)*.3
    fire = high-(high-low)*.3
    armed = False
    candidate = None
    fired = []
    for i, current in enumerate(x):
        if current < arm:
            armed = True
            candidate = None
        if armed and i and x[i-1] < mid <= current:
            candidate = i-1+(mid-x[i-1])/(current-x[i-1])
        if armed and current >= fire and candidate is not None:
            fired.append(candidate)
            armed = False
    return np.asarray(fired)


def edge_widths(x, low, high):
    lo, hi = low+.1*(high-low), high-.1*(high-low)
    start = None
    widths = []
    for i, current in enumerate(x[1:]):
        if current < lo:
            start = None
        if x[i] < lo <= current:
            start = i+(lo-x[i])/(current-x[i])
        if start is not None and x[i] < hi <= current:
            widths.append(i+(hi-x[i])/(current-x[i])-start)
            start = None
    return widths


def measure(x, fs, hz, other=None):
    """One capture. Never infer continuity between frames."""
    x = np.asarray(x, dtype=float)
    if x.ndim != 1 or len(x) < 64 or not fs>0 or not 4 <= hz*len(x)/fs < len(x)/2:
        raise ValueError("need four or more cycles below Nyquist")
    if min(x) <= 3 or max(x) >= 227:
        raise ValueError("CH1 clipped")
    w = np.hanning(len(x))
    phase = (np.arange(len(x))-(len(x)-1)/2)*(hz/fs)
    kernel = w*np.exp(-2j*np.pi*phase)*(2/w.sum())
    z = (x-x.mean())@kernel
    if abs(z) < 1:
        raise ValueError("tone below one count")
    result = dict(peak_counts=float(abs(z)), phase_rad=float(np.angle(z)))
    if other is not None:
        y = np.asarray(other, dtype=float)
        if x.shape != y.shape or min(y) <= 3 or max(y) >= 227:
            raise ValueError("invalid or clipped second ADC")
        ratio = ((y-y.mean())@kernel)/z
        result.update(gain_b_a=float(abs(ratio)), offset_counts=float((y-x).mean()),
                      delay_ns=float(np.angle(ratio)*1e9/(2*np.pi*hz)))
    if fs/hz < 8:
        return result
    low, high = np.percentile(x, [25,75])
    if high-low < 6:
        return result
    times = crossings(x, low, high)
    if len(times) < 4 or np.any(abs(np.diff(times)*hz/fs-1)>.25):
        return result
    # Fit the capture's actual slope so oscillator mismatch is not
    # included as a ramp in the timing residual.
    k = np.arange(len(times))
    slope, intercept = np.polyfit(k, times, 1)
    result.update(edge_hz=float(fs/slope),
                  residual_ns=float(np.std(times-(intercept+k*slope))*1e9/fs))
    if fs/hz >= 20:
        for key, widths in (("rise_samples",edge_widths(x,low,high)),
                            ("fall_samples",edge_widths(-x,-high,-low))):
            if widths:
                result[key]=float(np.median(widths))
        # Central 30% of each nominal half cycle, excluding edge ringing.
        cycles=((np.arange(len(x))-intercept)/slope)%1
        high_mid=x[abs(cycles-.25)<.075]
        low_mid=x[abs(cycles-.75)<.075]
        if len(high_mid)>1 and len(low_mid)>1:
            result["plateau_rms_counts"]=float(np.hypot(high_mid.std(),low_mid.std())/np.sqrt(2))
        result.update(step_counts=float(high-low),
                      overshoot_pct=float(100*(np.percentile(x,99.5)-high)/(high-low)),
                      undershoot_pct=float(100*(low-np.percentile(x,.5))/(high-low)))
    return result


def summarize(rows, hz):
    if not rows:
        raise ValueError("no valid records")
    keys = set().union(*(row.keys() for row in rows))
    out = {k:float(np.median([r[k] for r in rows if k in r])) for k in keys if k!='phase_rad'}
    phases = np.array([r['phase_rad'] for r in rows])
    out.update(records=len(rows), edge_records=sum('edge_hz' in r for r in rows))
    if len(rows)>1:
        c = min(1.0, abs(np.mean(np.exp(1j*phases))))
        out['phase_coherence'] = float(c)
        if c > .8:
            out['phase_spread_ns'] = float(np.sqrt(-2*np.log(c))*1e9/(2*np.pi*hz))
    return out


def archive(path, hz, lanes, limit=500):
    rows = []
    invalid = repeated = 0
    key = previous = None
    with path.open(encoding='utf-8-sig') as file:
        header = json.loads(file.readline())
        if (header.get('type'),header.get('version'),header.get('format')) != ('scope',1,'base64-u8'):
            raise ValueError("expected a Windows .scope.jsonl recording")
        for line in file:
            r = json.loads(line)
            if r['type']=='end':
                break
            if r['type']!='capture' or r['first']['channel']!=1:
                raise ValueError("select a CH1 capture")
            if not r['rate']>0 or not 4<=hz*1023/r['rate']<1023/2:
                raise ValueError("need four or more cycles below Nyquist")
            if r['id']==previous:
                repeated+=1
                continue
            previous=r['id']
            a, b = r['first'], r['second']
            settings=(r['rate'],r['timebase'],a['range'],a['headSkip'])
            if key is not None and key!=settings:
                raise ValueError("analyze one rate and range at a time")
            key=settings
            if not r['rate'] or lanes and (r['rate']!=125000000 or not b or b['channel']!=2):
                raise ValueError("missing rate or expected 125 MS/s pair")
            def samples(ch):
                data=base64.b64decode(ch['samples'],validate=True)
                if len(data)+ch['headSkip']!=1024:
                    raise ValueError("bad capture length")
                return np.frombuffer(data, np.uint8)
            x, y = samples(a), samples(b) if lanes else None
            try:
                rows.append(measure(x,r['rate'],hz,y))
            except ValueError:
                invalid+=1
            if invalid+len(rows)>=limit:
                break
    return dict(**summarize(rows,hz),invalid=invalid,repeated=repeated,rate=key[0],range=key[2])


if __name__ == "__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('path',type=Path)
    parser.add_argument('hz',type=float,help="known input frequency")
    parser.add_argument('--lanes',action='store_true',
                        help="compare ADCs only if CH1 alone was routed to both during capture")
    try:
        args=parser.parse_args()
        print(json.dumps(archive(args.path,args.hz,args.lanes),indent=2,sort_keys=True))
    except (ValueError, KeyError, TypeError, OSError) as exc:
        parser.exit(1,f"CH1: {exc}\n")
