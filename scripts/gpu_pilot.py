"""Measure a complete, silent three-lap race, including countdown and finish."""
import argparse
import json
from pathlib import Path
import time

from gpu_bench import connect, query, status, timing
from gpu_controls import metrics
from gpu_games import check_console
from gpu_update import info


def race(port, course, delay=time.sleep):
    if course not in (0, 1):
        raise ValueError('course')
    banner = query(port, '?').split()
    if 'pilot' not in banner or banner[1] not in ('240MHz', '192MHz'):
        raise RuntimeError('unsupported guest')
    mhz = int(banner[1][:-3])
    check_console(port, mhz)
    if metrics(port, 'input', 'PAD')['held'] or query(port, f'pilot {course}') != 'OK':
        raise RuntimeError('start refused')
    checkpoints = []
    for poll in range(103):
        delay(1)
        state = status(port)
        if (state['path'] != 'race' or state['br'] != int(mhz == 240) or
                state['hz'] != mhz*1000000 or state['pat'] != 8*course or
                state['err'] or state['abort'] or state['fault'] or state['stalls']):
            raise RuntimeError(state)
        lap = metrics(port, 'race', 'RACE')
        checkpoints.append(dict(frames=state['frames'], ticks=lap['t'], lap=lap['lap'],
                                position=lap['pos'], contacts=lap['contacts'], mv=state['mv']))
        if not state['busy']:
            break
    else:
        query(port, 'stop')
        raise TimeoutError('no finish')
    if (lap['mode'] != 4 or lap['course'] != course or lap['lap'] != 3 or
            lap['trial'] or lap['walls'] or not lap['best'] or not lap['passes']
            or not lap['contacts'] or lap['t'] != (8802 if course else 8363)):
        raise RuntimeError(lap)
    result = timing(port, state, state['hz'], 76800, poll+1)
    if result['profile']['packets'] != 241*result['frames']+(18 if 'gpu2' in query(port,'?').split() else 0):
        raise RuntimeError('missing rows')
    check_console(port, mhz)
    result.update(finish=lap, progress=checkpoints)
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('serial')
    parser.add_argument('course', choices=('night', 'mesa'))
    parser.add_argument('output', type=Path)
    parser.add_argument('--speed', type=int, choices=(30,48), default=30)
    args = parser.parse_args()
    if args.output.exists():
        parser.error('choose a new output file')
    with connect(args.serial, 5) as device:
        time.sleep(.25)
        device.reset_input_buffer()
        check_console(device, 240)
        before = info(device)
        if args.speed == 48 and query(device,'pll 192') != 'OK':
            raise RuntimeError('clock change')
        data = race(device,int(args.course=='mesa'))
        if args.speed == 48 and query(device,'pll 240') != 'OK':
            raise RuntimeError('clock restore')
        check_console(device, 240)
        if info(device) != before:
            raise RuntimeError('image changed')
    data['image_crc'] = f'{before[1]:08x}'
    with args.output.open('x') as out:
        json.dump(data, out, indent=2)
    print(f"{data['frames']} frames, {data['fps']:.2f} FPS, p99 {data['p99_ms']:.2f} ms")
    if data['fps'] < 20:
        raise RuntimeError('below 20 FPS target')
