#!/usr/bin/env python3
"""Measure a known square wave in a continuous CH1 .u8 recording."""
import argparse
import json
from pathlib import Path

import numpy as np

if __package__:
    from .check_ch1_recording import check_analog
else:
    from check_ch1_recording import check_analog


def thresholds(raw, low, high, chunk):
    hist = np.zeros(256, dtype=np.int64)
    for start in range(0, len(raw), chunk):
        hist += np.bincount(raw[start:start+chunk], minlength=256)
    if hist[0] or hist[255]:
        raise ValueError("possible clipping at an ADC rail")
    if low is None and high is None:
        # Cross the central third before accepting a change of state.
        lo, hi = map(int, np.searchsorted(hist.cumsum(), (.03*len(raw), .97*len(raw))))
        if hi-lo < 4:
            raise ValueError("indistinct levels, check the signal or supply both thresholds")
        return lo+(hi-lo)//3, hi-(hi-lo)//3
    if low is None or high is None or not 0 <= low < high <= 255:
        raise ValueError("supply both thresholds with 0 <= low < high <= 255")
    return low, high


def cycles(raw, low, high, chunk):
    """Yield rising, falling and next rising indices for complete cycles."""
    state = None
    tail = np.empty(0, dtype=np.int64)
    for start in range(0, len(raw), chunk):
        x = raw[start:start+chunk]
        idx = np.flatnonzero((x <= low) | (x >= high))
        if not len(idx):
            continue
        levels = x[idx] >= high
        # The first definite level establishes state without adding an edge.
        changed = np.empty_like(levels)
        changed[0] = state is not None and levels[0] != state
        changed[1:] = levels[1:] != levels[:-1]
        state = levels[-1]
        edges = idx[changed]
        if not len(tail) and len(edges) and x[edges[0]] <= low:
            edges = edges[1:]
        edges = np.concatenate((tail, start+edges))
        n = max(0, (len(edges)-1)//2)
        if n:
            yield edges[:2*n:2], edges[1:2*n:2], edges[2:2*n+1:2]
        tail = edges[2*n:].copy()


def measure(raw, rate, expected, low=None, high=None, *, chunk=1 << 19):
    """Fit rising edge times without keeping a recording-sized array in RAM."""
    if not 0 < expected <= rate/8:
        raise ValueError("need a positive frequency and at least eight samples per cycle")
    low, high = thresholds(raw, low, high, chunk)
    period = rate/expected
    shortest, longest = len(raw), 0
    min_high = min_low = len(raw)
    count = high_time = 0
    first = None
    for rise, fall, following in cycles(raw, low, high, chunk):
        if first is None:
            first = int(rise[0])
        last = int(following[-1])
        periods = following-rise
        bad = np.flatnonzero(abs(periods-period) > period*.25)
        if len(bad):
            i = bad[0]
            raise ValueError(f"unexpected period of {periods[i]} samples at run offset {rise[i]}")
        shortest = min(shortest, int(periods.min()))
        longest = max(longest, int(periods.max()))
        widths = fall-rise
        high_time += int(widths.sum())
        min_high = min(min_high, int(widths.min()))
        min_low = min(min_low, int((following-fall).min()))
        count += len(rise)
    if count < 4:
        raise ValueError("need at least four complete cycles")

    # Remove the endpoint trend before accumulating fit moments. This keeps
    # sub-sample deviations visible even with millions of cycles in a file.
    step = (last-first)/count
    total = squares = cross = 0.0
    offset = 0
    for rise, _, _ in cycles(raw, low, high, chunk):
        k = np.arange(offset, offset+len(rise), dtype=float)
        residual = rise-first-step*k
        total += float(residual.sum())
        squares += float(np.sum(residual*residual))
        cross += float(np.sum((k-count/2)*residual))
        offset += len(rise)
    # Include the final rise, whose residual is zero by construction.
    n = count+1
    slope = cross/(n*(n*n-1)/12)
    rms = max(0., (squares-total*total/n-cross*slope)/n)**.5
    return dict(low=low, high=high, cycles=count, first_rise=first, last_rise=last,
                frequency_hz=rate/(step+slope), duty_percent=100*high_time/(last-first),
                shortest_samples=shortest, longest_samples=longest,
                min_high_samples=min_high, min_low_samples=min_low,
                phase_rms_samples=rms, phase_rms_ns=rms*1e9/rate)


def analyze(path, expected, low=None, high=None, *, longest=False):
    meta = check_analog(path, longest)
    run = meta["longest"]
    raw = np.memmap(path.with_suffix(".u8"), dtype=np.uint8, mode="r",
                    offset=run["offset"], shape=(run["count"],))
    result = measure(raw, meta["rate"], expected, low, high)
    return dict(input_first=run["first"], input_offset=run["offset"], input_samples=run["count"],
                recording_missing=meta["missing"], rate=meta["rate"], expected_hz=expected, **result)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("recording", type=Path, help="CH1 .u8 or .jsonl")
    parser.add_argument("expected", type=float, help="nominal square wave frequency in Hz")
    parser.add_argument("--low", type=int, help="arm at or below this ADC code")
    parser.add_argument("--high", type=int, help="fire at or above this ADC code")
    parser.add_argument("--longest", action="store_true",
                        help="allow indexed gaps and analyze only the longest uninterrupted run")
    args = parser.parse_args()
    try:
        print(json.dumps(analyze(args.recording, args.expected, args.low, args.high,
                                 longest=args.longest), indent=2))
    except (ValueError, KeyError, TypeError, OSError) as exc:
        parser.exit(1, f"CH1: {exc}\n")


if __name__ == "__main__":
    main()
