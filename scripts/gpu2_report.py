"""Validate GPU2 bench logs and export the reproducible acceptance tables."""
import argparse
import csv
import json
import math
from pathlib import Path

from gpu_games import SCENES


def require(ok, description):
    if not ok:
        raise ValueError(description)


def records(path):
    return [json.loads(line) for line in path.read_text().splitlines()]


def summarize(folder):
    runs = records(folder/'races.jsonl')
    require(len(runs) == 4, 'expected all four production runs')
    for mode, r in enumerate(runs):
        label = ['Night Run', 'Red Mesa'][mode % 2] + (' trial' if mode >= 2 else ' race')
        g, finish, audio = r['gpu'], r['finish'], r['audio']
        require(r['hz'] == 240000000 and r['br'] == 0 and not any(
                r[k] for k in ('fault','busy','abort','err','bad')), label)
        require(finish['mode'] == 4 and finish['lap'] == 3 and not finish['detail'] and
                finish['trial'] == mode//2 and finish['course'] == mode%2 and
                finish['t'] == [8363,8802,8252,8693][mode], 'simulation divergence')
        require(not audio['muted'] and audio['samples'] and not audio['dry'] and not audio['clips'],
                'audio errors')
        frames = r['frames']
        indexed, short, tagged, _ = r['index']
        require(indexed and 0 < short <= tagged <= frames*240 and g['uploads'] == 18 and
                r['profile']['packets'] == frames*241 + 18, 'wire counts')
        require(sum(r['histogram']) == frames and len(r['histogram']) == 512, 'histogram')
        require(r['fps'] >= 30 and r['p95_ms'] <= 30 and r['p99_ms'] <= 1000/30 and
                r['max_ms'] <= 50 and r['profile']['peak'] <= 316, 'frame budget')
        yield [label,60,frames,r['fps'],r['p50_ms'],r['p95_ms'],r['p99_ms'],r['max_ms'],
               r['profile']['peak'],r['profile']['wire_per_frame'],g['changes'],r['stack']]
    for mhz in (60,48,30):
        d = folder/f'scenes{mhz}'
        meta = json.loads((d/'run.json').read_text())
        data = records(d/'trials.jsonl')
        require(meta['spi_mhz'] == mhz and len(data) == len(SCENES)+6, 'missing presets')
        require([(v['path'],v['pat']) for v in data[:5]] ==
                [('ram',6),('compare',0),('racecheck',2),('racecheck',10),('islandcheck',2)]
                and (data[-1]['path'],data[-1]['pat']) == ('ram',7), 'missing comparisons')
        for r in data:
            require(r['sclk_khz'] == mhz*1000 and not any(r[k] for k in
                    ('fault','busy','abort','err','bad')), 'comparison or transfer error')
        for (name,path,pat), r in zip(SCENES, data[5:-1]):
            p = r['profile']
            times = sorted(r['intervals'])
            require(path == r['path'] and r['pat'] == pat and r['frames'] == len(times) and
                    sum(times) == r['cycles'] and times[-1] == r['worst'], 'intervals')
            p95 = 1000*times[math.ceil(.95*len(times))-1]/r['hz']
            if mhz == 60 and path == 'race':
                require(r['fps'] >= 30 and p95 <= 30 and r['p99_ms'] <= 1000/30 and
                        r['max_ms'] <= 50 and p['peak'] <= 316, name)
            yield [name,mhz,r['frames'],r['fps'],r['p50_ms'],p95,r['p99_ms'],r['max_ms'],
                   p['peak'],p['wire_per_frame'],p['changes'],r['stack']]


if __name__ == '__main__':
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument('folder', type=Path)
    args.add_argument('output', type=Path)
    opt = args.parse_args()
    rows = list(summarize(opt.folder))
    with opt.output.open('w', newline='') as out:
        writer = csv.writer(out, lineterminator='\n')
        writer.writerow('scene spi_mhz frames fps p50_ms p95_ms p99_ms worst_ms peak_words bytes_per_frame changes free_stack_words'.split())
        for row in rows:
            writer.writerow(round(x,3) if isinstance(x,float) else x for x in row)
    print(f'PASS {len(rows)} runs')
