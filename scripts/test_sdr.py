"""Offline receiver tests. Pass --capture <long folder> to replay both IQ fixtures."""
import argparse
import datetime as dt
import math
import os
from pathlib import Path
import re
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / 'firmware/src/sdr'


def frame(date):
    def bcd(v, n):
        value = (v // 10) * 16 + v % 10
        return [(value >> i) & 1 for i in range(n)]

    def parity(values):
        return values + [sum(values) % 2]

    data = parity(bcd(date.minute, 7)) + parity(bcd(date.hour, 6))
    data += parity(bcd(date.day, 6) + bcd(date.isoweekday(), 3) +
                   bcd(date.month, 5) + bcd(date.year % 100, 8))
    return [0]*3 + [(sum(data) >> i) & 1 for i in range(1, 5)] + [0]*10 + [0, 1, 0, 1] + data + [0]


def generate(fault):
    import numpy as np
    # Position symbols are public transmitter parameters. Reconstruct the
    # 25 ms phase ramps independently of the C decoder's scoring.
    codes = np.array([[int(v) for v in x.split(',')] for x in
                      re.findall(r'\{([-0-9,]+)\}', (SRC/'als_codes.h').read_text())])
    slopes = (codes[:, 1::2]-codes[:, ::2])/2
    symbols = []
    for m in range(4):
        b = frame(dt.datetime(2024, 2, 29, 12, 35+m))
        if fault == 'parity':
            b[28] ^= 1
        if fault == 'date':
            b[42] ^= 1
            b[58] ^= 1
        for sec,bit in enumerate(b):
            marker = [1, -1, -1, 1] if sec != 59 else [0]*4
            symbols.extend(marker + [x*bit for x in marker] + list(slopes[(sec+1)%60]))
    ramps = np.repeat(symbols, 10)/10
    t = (np.arange(len(ramps))+.5)/400
    phase = np.cumsum(ramps) - ramps/2
    if fault == 'am':
        phase[:] = 0
    x = np.exp(1j*(phase + 2*np.pi*1.25*t))
    if fault == 'am':
        x *= 1+.8*np.sin(2*np.pi*7*t)
    if fault == 'noise':
        r = np.random.default_rng(42)
        x = r.normal(size=len(t)) + 1j*r.normal(size=len(t))
    loss = np.zeros(len(t))
    if fault == 'gap':
        loss[(t%60 > 31) & (t%60 < 32)] = 1
    if fault == 'partial':
        loss[((t%60 >= 29) & (t%60 < 59) & (t%1 < .18))] = 1
    if fault == 'marker':
        loss[t%60 >= 59] = 1
    if fault == 'inverted':
        x = x.conj()
    if fault == 'fade':
        x[t > 221] = 0
    return np.c_[x.real, x.imag, loss].astype('<f4').tobytes()


def replay(folder, name):
    import numpy as np
    a = np.load(folder/name)
    x = a['iq']
    gap = np.zeros(len(x))
    for pos, duration in a['gaps']:
        gap[int(pos*400):math.ceil((pos+duration)*400)] = 1
    return np.c_[x.real, x.imag, gap].astype('<f4').tobytes()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--capture', type=Path)
    parser.add_argument('--symbols', type=Path, help='replay an SDR history or legacy symbols snapshot')
    parser.add_argument('--cc', default=os.environ.get('CC', 'cc'))
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as d:
        binary = Path(d)/'clock'
        cc = [args.cc, '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror', '-I'+str(SRC)]
        subprocess.run(cc + [SRC/'als162.c', ROOT/'firmware/tests/test_als162.c', '-lm', '-o', binary], check=True)
        if args.symbols:
            data = args.symbols.read_bytes()
            if len(data) not in (3616, 3736):
                parser.error('expected SDR symbols or history snapshot')
            epoch, frames, count, tick = struct.unpack_from('<4I', data)
            if count > min(frames, 15):
                parser.error('invalid symbol history')
            print(f'epoch={epoch} frames={frames} stored={count} tick={tick}', flush=True)
            if len(data) == 3616:
                print('Legacy symbols snapshot assumes consecutive minutes.', flush=True)
                subprocess.run([binary, 'symbols'], input=data[16:16+count*240], check=True)
            else:
                groups = []
                for i in range(count):
                    ms, run = struct.unpack_from('<II', data, 3616+8*i)
                    if not i or run != prev_run or not 58000 <= ((ms-prev_ms) & 0xffffffff) <= 62000:
                        groups.append((i, ms, run))
                    prev_ms, prev_run = ms, run
                for j, (first, ms, run) in enumerate(groups):
                    end = groups[j+1][0] if j+1 < len(groups) else count
                    print(f'Run {run}, starting at frame {frames-count+first+1} ({ms} ms)', flush=True)
                    subprocess.run([binary, 'symbols'], input=data[16+first*240:16+end*240], check=True)
            return
        for fault in ['clean','gap','date','parity','noise','am','marker','partial','inverted','fade']:
            print(fault, flush=True)
            subprocess.run([binary, {'clean':'c','partial':'p','fade':'f'}.get(fault,'n')], input=generate(fault), check=True)
        if args.capture:
            for name in ['box.npz','fir.npz']:
                subprocess.run([binary, 'w'], input=replay(args.capture,name), check=True)
        subprocess.run(cc + [SRC/'als162.c', SRC/'hga22.c',
                       ROOT/'firmware/tests/test_hga22.c', '-lm', '-o', binary], check=True)
        subprocess.run([binary], check=True)
        subprocess.run(cc + ['-I'+str(ROOT/'firmware/src/drivers'), SRC/'receiver.c', SRC/'fm.c',
                       ROOT/'firmware/tests/test_sdr.c', '-lm', '-o', binary], check=True)
        subprocess.run([binary], check=True)


if __name__ == '__main__':
    main()
