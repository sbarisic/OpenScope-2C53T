"""Production-indexed ARC3 race benchmark with audio and bounded histograms."""
import argparse
import json
import math
import time
from pathlib import Path

from gpu_bench import connect, query, status, profile
from gpu_controls import metrics
from gpu_games import check_console


def drive(port, mode):
    check_console(port, 240)
    if 'gpu2' not in query(port, '?').split() or metrics(port, 'audio', 'AUDIO')['muted']:
        raise RuntimeError("requires GPU2 with sound enabled")
    if query(port, f'drive {mode}') != 'OK':
        raise RuntimeError("start refused")
    for _ in range(105):
        time.sleep(1)
        result = status(port)
        if not result['busy']:
            break
    else:
        query(port, 'stop')
        raise TimeoutError("no finish")
    if any(result[key] for key in ('err','fault','abort','br')):
        raise RuntimeError(result)
    count = result['frames']
    lap = metrics(port, 'race', 'RACE')
    sound = metrics(port, 'audio', 'AUDIO')
    idx = list(map(int, query(port, 'index').split()[1:]))
    gpu = metrics(port, 'stats2', 'GPU2')
    rows = profile(port, count)
    bins = []
    for i in range(0,512,32):
        bins.extend(map(int, query(port, f'hist {i}').split()))
    if (lap['mode'] != 4 or lap['course'] != mode % 2 or lap['trial'] != mode // 2 or
            not sound['samples'] or sound['dry'] or sound['clips'] or idx[0] != 1 or
            rows['packets'] != 241*count + 18 or len(bins) != 512 or sum(bins) != count):
        raise RuntimeError((lap,sound,gpu,idx,rows))
    rows['wire_per_frame'] -= idx[1]*320/count
    # Return the exclusive upper edge of the percentile's 100 us bin.
    def percentile(fraction):
        rank = math.ceil(fraction*count)
        for i, size in enumerate(bins):
            rank -= size
            if rank <= 0:
                return (i+1)/10 if i < 511 else result['worst']*1000/result['hz']
    result.update(fps=count*result['hz']/result['cycles'], p50_ms=percentile(.5),
                  p95_ms=percentile(.95), p99_ms=percentile(.99), max_ms=result['worst']*1000/result['hz'],
                  gpu=gpu, profile=rows, index=idx, audio=sound, finish=lap, histogram=bins)
    check_console(port, 240)
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('serial')
    parser.add_argument('output', type=Path)
    parser.add_argument('modes', type=int, nargs='+', choices=range(4),
                        help="0 night, 1 mesa, 2 night time trial, 3 mesa time trial")
    args = parser.parse_args()
    with connect(args.serial, 4) as port, args.output.open('x') as out:
        for mode in args.modes:
            data = drive(port, mode)
            print(json.dumps(data),file=out,flush=True)
            print(mode, *(round(data[k],2) for k in ('fps','p95_ms','p99_ms','max_ms')),
                  data['gpu'], data['audio'], flush=True)
