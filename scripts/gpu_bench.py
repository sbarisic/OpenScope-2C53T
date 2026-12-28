"""One bounded GPU1 trial with exact frame intervals and optional live USB queries."""
import argparse
import json
import math
from pathlib import Path
import time
from rs3_usb import connect

PATHS = 'cpu dma1 dma2 ram direct lines baseline compare cube serial racecheck race islandcheck island islandfast race192 race120'.split()
CLOCK = 240000000


def query(port, cmd):
    wire = (cmd+'\n').encode('ascii')
    if len(wire) > 64 or not cmd.isprintable():
        raise ValueError('invalid console command')
    if port.write(wire) != len(wire):
        raise RuntimeError('short serial write, no retry')
    data = port.read_until(b'\n', 512)
    if not data.endswith(b'\n') or data.startswith(b'ERR'):
        raise RuntimeError((cmd, data))
    return data.decode().strip()


def status(port):
    line = query(port, 'status')
    if not line.startswith('GPU1 '):
        raise ValueError(line)
    d = dict(field.split('=') for field in line.split()[1:])
    hi, lo = map(int, d.pop('cycles').split(':'))
    result = {k: (v if k == 'path' else int(v)) for k, v in d.items()}
    result['cycles'] = (hi << 32) + lo
    return result


def profile(port, frames):
    header, *fields = query(port, 'profile').split()
    if header != 'GPUST1' or not frames:
        raise ValueError('missing profile')
    values = {k: int(v) for k, v in (x.split('=') for x in fields)}
    if (not 121*frames <= values['packets'] <= 259*frames or values['peak'] > 316
            or values['words'] > 316*240*frames or values['quality'] > 2):
        raise ValueError('inconsistent scanline profile')
    return dict(values, payload_per_frame=values['words']*2/frames,
                wire_per_frame=values['packets']*648/frames,
                row_budget_words=316-values['peak'])


def trial(port, path, br, pat, seconds=0, words=76800, busy=False, abort=False):
    if (path not in PATHS or br not in range(5) or pat not in range(24 if path in ("race", "racecheck", "race192", "race120") else 8)
            or seconds not in range(36) or not 1 <= words <= 76800
            or (words != 76800 and (seconds or PATHS.index(path) > PATHS.index('direct')))):
        raise ValueError('invalid trial parameters')
    state = status(port)
    if state['busy'] or state['fault'] or state['mv'] < 3500:
        raise RuntimeError(state)
    if pat >= 16 and 'park' not in query(port,'?').split():
        raise ValueError('unsupported course')
    if pat >= 8 and 'mesa' not in query(port,'?').split():
        raise ValueError('unsupported course')
    if path in ('islandfast','race192','race120') and path not in query(port,'?').split():
        raise ValueError('unsupported compact path')
    cmd = f'run {PATHS.index(path)} {br} {pat} {seconds} {words}'
    if query(port, cmd) != 'OK':
        raise RuntimeError(cmd)
    start = time.monotonic()
    if abort:
        time.sleep(.15)
        query(port, 'stop')
    elif not busy:
        time.sleep(seconds)
    queries = 0
    while True:
        r = status(port)
        if not r['busy']:
            break
        queries += 1
        if time.monotonic()-start > seconds+3:
            query(port, 'stop')
            raise TimeoutError(cmd)
        time.sleep(.08 if busy else .025)
    clock = r.get("hz", CLOCK)
    if clock not in (192000000, CLOCK):
        raise ValueError(clock)
    if (r['fault'] or r['err'] or r['abort'] != int(abort) or not r['frames']
            or (r['path'], r['br'], r['pat']) != (path, br, pat)
            or (not abort and r['cycles'] < seconds*clock)):
        raise RuntimeError(r)
    # Four accepted vertices. Single precision rounds the last diffuse
    # intensity to 4.5, yielding shade 144 (not 143 from double precision).
    checksum = 0
    for u, v, shade in ((153, 116, 124), (197, 107, 220), (169, 189, 47), (217, 171, 144)):
        checksum = (33*checksum + (u << 16) + (v << 8) + shade) & 0xffffffff
    if r['sum'] != (checksum * r['work']) & 0xffffffff:
        raise ValueError('geometry checksum')
    return timing(port, r, clock, words, queries)


def timing(port, r, clock, words, queries):
    path, br = r['path'], r['br']
    if not 0 < r['frames'] <= 4096:
        raise ValueError('incomplete timing history')
    samples = []
    for i in range(0, r['frames'], 24):
        samples.extend(map(int, query(port, f'times {i}').split()))
    if (len(samples) != r['frames'] or sum(samples) != r['cycles']
            or max(samples) != r['worst'] or min(samples) <= 0):
        raise ValueError('inconsistent timing')
    if PATHS.index(path) >= PATHS.index('compare'):
        features = query(port, '?').split()
        if 'profile' in features:
            p = r['profile'] = profile(port, len(samples))
            if 'idx' in features:
                marker, enabled, short, tagged, cycles = query(port, 'index').split()
                short, tagged = int(short), int(tagged)
                if marker != 'IDX' or not 0 <= short <= tagged <= p['packets']:
                    raise ValueError('inconsistent indexed transfer counts')
                p.update(indexed=int(enabled), short=short, tagged=tagged, expansion_cycles=int(cycles),
                         wire_per_frame=(648*p['packets'] - 320*short)/len(samples))
    ordered = sorted(samples)
    duration = sum(samples)/clock
    r.update(words=words, sclk_khz=(clock//4000)>>br, queries=queries, seconds=duration,
             fps=len(samples)/duration if words==76800 and path!='baseline' else None,
             groups_s=r['work']/duration, p50_ms=ordered[(len(samples)-1)//2]/(clock/1000),
             p99_ms=ordered[math.ceil(.99*len(samples))-1]/(clock/1000),
             max_ms=max(samples)/(clock/1000), intervals=samples)
    return r


def record(port, dest, *args, **kwargs):
    r = trial(port, *args, **kwargs)
    print(r['path'], r['sclk_khz'], r['words'], r['frames'],
          round(r['fps'] or 0, 3), round(r['groups_s']), r['err'], flush=True)
    with dest.open('a') as f:
        print(json.dumps(r), file=f)
    return r


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('serial')
    p.add_argument('action', choices=PATHS+['status', 'stop'])
    p.add_argument('--br', type=int, choices=range(5), default=4)
    p.add_argument('--pat', type=int, choices=range(24), default=6)
    p.add_argument('--seconds', type=int, default=0, choices=range(36))
    p.add_argument('--words', type=int, default=76800)
    p.add_argument('--busy', action='store_true')
    p.add_argument('--out', type=Path)
    a = p.parse_args()
    with connect(a.serial, 6) as port:
        time.sleep(.2)
        port.reset_input_buffer()
        if not query(port, '?').startswith('GPU1 '):
            raise RuntimeError('unexpected firmware')
        if a.action == 'status':
            print(status(port))
        elif a.action == 'stop':
            print(query(port, 'stop'))
        elif a.out:
            record(port, a.out, a.action, a.br, a.pat, a.seconds, a.words, a.busy)
        else:
            p.error('provide --out for measurements')
