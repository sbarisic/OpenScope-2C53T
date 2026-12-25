#!/usr/bin/env python3
"""Tune a continuous OpenScope CH1 recording to 48 kHz complex baseband."""
import argparse
from fractions import Fraction
import json
from pathlib import Path
import numpy as np
from scipy import signal
from scipy.io import wavfile

if __package__:
    from .check_ch1_recording import check
else:
    from check_ch1_recording import check

OUT = 48000


def carrier(raw, fs, center, search):
    """Estimate the strongest nearby line, once, without following modulation."""
    x = raw[:min(len(raw), 1 << 20)].astype(float)
    window = np.hanning(len(x))
    power = abs(np.fft.rfft((x-x.mean())*window))
    lo = max(1, int(np.ceil((center-search)*len(x)/fs)))
    hi = min(len(power)-2, int(np.floor((center+search)*len(x)/fs)))
    if lo > hi:
        raise ValueError("search narrower than a frequency bin")
    k = lo + int(np.argmax(power[lo:hi+1]))
    if power[k] < max(power[k-1], power[k+1]):
        raise ValueError("strongest candidate peaks outside the search band")
    if power[k] < window.sum()*0.5:
        raise ValueError("no carrier above one ADC count in the search band")
    a, b, c = np.log(np.maximum(power[k-1:k+2], 1e-12))
    den = a-2*b+c
    shift = np.clip(0.5*(a-c)/den, -0.5, 0.5) if den < 0 else 0
    fitted = float((k+shift)*fs/len(x))
    if abs(fitted-center) > search:
        raise ValueError("strongest candidate peaks outside the search band")
    return fitted


def tune(raw, divisor, center, cutoff, search=0):
    """NCO + polyphase decimation. Each block starts on an output sample.
    Guard samples keep the resampler's finite impulse response across seams.
    Amplitudes use ADC counts. Positive frequency is above the tuned carrier.
    """
    if type(divisor) is not int or not 2 <= divisor <= 50:
        raise ValueError("invalid native sample divisor")
    fs = 12500000 / divisor
    if not (0 < cutoff <= 16000 and 0 <= search and
            cutoff+search < center < fs/2-cutoff-search):
        raise ValueError("require 0 < cutoff <= 16000 and passband clear of DC and Nyquist")
    if len(raw) < fs/100:
        raise ValueError("need at least 10 ms of contiguous data")
    if search:
        center = carrier(raw, fs, center, search)
    ratio = Fraction(OUT*divisor, 12500000)
    up, down = ratio.numerator, ratio.denominator
    chunk = max(1, 262144//down)*down
    guard = ((12+up-1)//up)*down
    iq = np.empty((len(raw)*up+down-1)//down, np.complex64)
    for start in range(0, len(raw), chunk):
        end = min(start+chunk, len(raw))
        a, b = max(0, start-guard), min(end+guard, len(raw))
        phase = (-center/fs)*np.arange(a, b, dtype=np.float64)
        z = (raw[a:b].astype(float)-128.0)*2*np.exp(2j*np.pi*phase)
        y = signal.resample_poly(z, up, down, window=('kaiser', 8.0))
        left = start*up//down
        right = (end*up+down-1)//down
        offset = (start-a)*up//down
        iq[left:right] = y[offset:offset+right-left]
    sos = signal.butter(8, cutoff, fs=OUT, output="sos")
    return signal.sosfiltfilt(sos, iq).astype(np.complex64), center


def demod(iq, mode):
    if mode == "am":
        return np.abs(iq)
    if mode == "fm":
        angles = np.angle(iq[1:]*np.conj(iq[:-1]))
        return np.r_[angles[0], angles]*(OUT/(2*np.pi))
    raise ValueError("demodulation must be am or fm")


def preview(path, center, cutoff, search=0, seconds=3, *, longest=False):
    """Select a complete run in file order. Never mix across a gap."""
    meta = check(path, require_continuous=not longest)
    if meta['source'] != 0:
        raise ValueError("select an analog CH1 recording")
    if meta["interrupted"] or meta["queue_drops"] > meta["missing"]:
        raise ValueError("interrupted recording or unindexed queue losses")
    if not 0 < seconds <= 60:
        raise ValueError("preview length must be in (0, 60] seconds")
    run = meta["longest"]
    count = min(int(seconds*meta["rate"]), run["count"])
    if count < meta["rate"]/100:
        raise ValueError("need at least 10 ms of contiguous data")
    raw = np.memmap(path.with_suffix(".u8"), dtype=np.uint8, mode='r',
                    offset=run["offset"], shape=(count,))
    iq, tuned = tune(raw, meta["divisor"], center, cutoff, search)
    return iq, tuned, dict(input_first=run["first"], input_offset=run["offset"],
                           input_samples=count, recording_missing=meta["missing"])


def receive(path, center, cutoff, search=0, seconds=3):
    return preview(path, center, cutoff, search, seconds)[:2]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("recording", type=Path, help="CH1 .u8 or .jsonl")
    parser.add_argument("center", type=float, help="positive carrier frequency in Hz")
    parser.add_argument("--cutoff", type=float, default=6000, help="baseband low-pass Hz")
    parser.add_argument("--search", type=float, default=0, help="retune to strongest line within +/- Hz")
    parser.add_argument("--seconds", type=float, default=3, help="preview the first N seconds")
    parser.add_argument("--longest", action="store_true",
                        help="allow indexed gaps, preview only the longest uninterrupted run")
    parser.add_argument("--iq", type=Path, help="write NumPy complex64 .npy")
    parser.add_argument("--wav", type=Path, help="write normalized 48 kHz mono .wav")
    parser.add_argument("--mode", choices=["am","fm"], default="am")
    args = parser.parse_args()
    try:
        for path, suffix in ((args.iq, ".npy"), (args.wav, ".wav")):
            if path and (path.exists() or path.suffix.lower()!=suffix):
                raise ValueError(f"choose a new {suffix} output file")
        iq, center, selection = preview(args.recording, args.center, args.cutoff, args.search,
                                        args.seconds, longest=args.longest)
        if args.iq:
            with args.iq.open("xb") as f:
                np.save(f, iq)
        if args.wav:
            audio = demod(iq, args.mode)
            audio = signal.sosfiltfilt(signal.butter(2, 30, "highpass", fs=OUT, output="sos"), audio)
            # Mute the filter startup and end transients before normalizing.
            fade = min(len(audio)//4, OUT//100)
            audio[:fade] *= np.linspace(0, 1, fade)
            audio[-fade:] *= np.linspace(1, 0, fade)
            with args.wav.open("xb") as f:
                wavfile.write(f, OUT, np.rint(audio*(30000/max(abs(audio).max(), 1e-6))).astype('<i2'))
        print(json.dumps(dict(tuned_hz=center, rate=OUT, samples=len(iq), **selection,
                              median_amplitude_counts=float(np.median(abs(iq))))))
    except (ValueError, KeyError, TypeError, OSError) as exc:
        parser.exit(1, f"CH1: {exc}\n")


if __name__ == "__main__":
    main()
