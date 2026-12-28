"""Check clock handoff and game controls on a fresh idle Arcade launcher."""
import argparse
import time

from gpu_bench import connect, query, status
from gpu_games import check_console
from gpu_update import info


def metrics(port, command, marker):
    heading, *values = query(port, command).split()
    if heading != marker:
        raise ValueError(f'wrong {command} header')
    return {name: int(number) for name, number in (v.split('=') for v in values)}


def test(port, delay=time.sleep):
    # No automatic retry of any command. If the device stops replying we
    # want the last request, screen, clock and state preserved for diagnosis.
    check_console(port, 240)
    previous = info(port)
    if metrics(port, 'input', 'PAD')['held']:
        raise RuntimeError('release all physical buttons first')
    report = []
    for key, path in [(4, 'island'), (2, 'race')]:
        if query(port, f'pad {key} 200') != 'OK':
            raise RuntimeError('launcher rejected the key')
        delay(.35)
        r = status(port)
        if (not r['busy'] or r['path'] not in ((path,'islandfast') if path=='island' else (path,)) or r['hz'] != 240000000 or r['br'] != 0
                or r['err'] or r['fault'] or r['abort'] or not r['frames']):
            raise RuntimeError(r)
        if path == 'island' and 'city' in query(port,'?').split():
            def city_key(button):
                if query(port, f'pad {button} 80') != 'OK':
                    raise RuntimeError(f'key {button}')
                delay(.22)
                return metrics(port, 'city', 'CITY')
            stats = metrics(port, 'city', 'CITY')
            if not stats['car'] or city_key(8)['car']:
                raise RuntimeError('exit car')
            if 'shots' in stats:
                if city_key(16)['weapon'] != 1 or not city_key(2)['shots']:
                    raise RuntimeError('weapon switch or fire')
            if not city_key(8)['car']:
                raise RuntimeError('re-enter car')
            if not city_key(16)['job'] or not city_key(32)['map'] or city_key(32)['map']:
                raise RuntimeError('job and map controls')
            later = city_key(1024)
            if later['t'] <= stats['t']:
                raise RuntimeError('city stopped')
        elif path == 'island':
            stats = metrics(port, 'island', 'ISLAND')
            if 'builder' in stats:
                def press(mask):
                    if query(port, f'pad {mask} 80') != 'OK':
                        raise RuntimeError(f'key {mask}')
                    delay(.22)
                    return metrics(port, 'island', 'ISLAND')

                muted = metrics(port, 'audio', 'AUDIO')['muted']
                if not muted:
                    press(64)
                if not metrics(port, 'audio', 'AUDIO')['muted']:
                    raise RuntimeError('unable to mute edit cues')
                frozen = press(128)
                changed = press(16384)
                if not frozen['paused'] or not changed['builder'] or frozen['t'] != changed['t']:
                    raise RuntimeError('build camera')
                if press(128)['paused'] or press(8)['stock'] != 1 or press(16)['stock']:
                    raise RuntimeError('dig and replace')
                if not muted:
                    press(64)
                if muted != metrics(port, 'audio', 'AUDIO')['muted']:
                    raise RuntimeError('mute changed')
            if query(port, 'pad 1024 350') != 'OK':
                raise RuntimeError('forward key')
            delay(.5)
            later = metrics(port, 'island', 'ISLAND')
            if later['t'] <= stats['t']:
                raise RuntimeError('island stopped')
        else:
            stats = metrics(port, 'race', 'RACE')
            rally = 'rally' in query(port,'?').split()
            if 'detail' in stats and not rally:
                for i in range(1,4):
                    if query(port, 'pad 16 80') != 'OK':
                        raise RuntimeError('detail toggle')
                    delay(.18)
                    check = metrics(port, 'race', 'RACE')
                    if check['mode'] or check['detail'] != (stats['detail']+i)%3:
                        raise RuntimeError('detail did not cycle at the grid')
            if query(port, 'pad 8192 100') != 'OK':
                raise RuntimeError('course selection')
            delay(.2)
            later = metrics(port, 'race', 'RACE')
            if later['mode'] or later['course'] != (stats['course']+1)%(3 if 'gpu21' in query(port,'?').split() else 2):
                raise RuntimeError('course selection did not take effect')
            if rally:
                for key, field, expected in ((8, 'manual', 1), (8, 'manual', 0),
                                             (32, 'kind', 1), (32, 'kind', 2), (32, 'kind', 0)):
                    if query(port, f'pad {key} 80') != 'OK':
                        raise RuntimeError('rally selection')
                    delay(.2)
                    if metrics(port, 'rally', 'RALLY')[field] != expected:
                        raise RuntimeError(field)
            elif 'trial' in later:
                for selected in (1, 0):
                    if query(port, 'pad 32 80') != 'OK':
                        raise RuntimeError('trial toggle')
                    delay(.18)
                    check = metrics(port, 'race', 'RACE')
                    if check['mode'] or check['trial'] != selected or check['course'] != later['course']:
                        raise RuntimeError('trial selection changed course or started the race')
            if 'gpu2' in query(port, '?').split():
                v22 = "gpu22" in query(port, "?").split()
                for button, expected in ((1024,1), (1024,2), (2048,1), (2048,0)):
                    if query(port, f'pad {button} 80') != 'OK':
                        raise RuntimeError('car selection')
                    delay(.22)
                    car = metrics(port, 'vehicle', 'CAR')
                    if car['model'] != (expected + (2 if v22 else 0))%3 or not car['preview']:
                        raise RuntimeError(car)
                for expected in (1,2,3,2):
                    if query(port, 'pad 16384 80') != 'OK':
                        raise RuntimeError('OK refused')
                    delay(.22)
                    if metrics(port, 'race', 'RACE')['mode'] != expected:
                        raise RuntimeError('countdown, skip, pause or resume')
                if rally:
                    for key, field, expected in ((8, 'cam', 1), (8, 'cam', 2), *([(8, 'cam', 3)] if v22 else []), (8, 'cam', 0),
                                                 (16, 'notes', 0), (16, 'notes', 1),
                                                 (128, 'penalty', 5000)):
                        if query(port, f'pad {key} 80') != 'OK':
                            raise RuntimeError('rally drive')
                        delay(.2)
                        if metrics(port,'rally','RALLY')[field] != expected:
                            raise RuntimeError(field)
                if 'gpu21' in query(port,'?').split():
                    # Record enough history for the camera action to complete
                    # well before automatic return. Replay freezes game ticks.
                    delay(1.0)
                    for key, replay, angle in ((2,1,0),(4,1,1),(2,0,1)):
                        if query(port, f'pad {key} 80') != 'OK':
                            raise RuntimeError('camera refused')
                        delay(.2)
                        cam = metrics(port, 'vehicle', 'CAR')
                        tick = metrics(port, 'race', 'RACE')['t']
                        if not cam['samples'] or (cam['replay'],cam['angle']) != (replay,angle):
                            raise RuntimeError(cam)
                        if not angle:
                            frozen = tick
                        elif (tick == frozen) != bool(replay):
                            raise RuntimeError('unexpected simulation time during replay')
        inputs = metrics(port, 'input', 'PAD')
        if inputs['held'] or inputs['remote'] or inputs['losses']:
            raise RuntimeError(inputs)
        if query(port, 'stop') != 'OK':
            raise RuntimeError('stop')
        delay(.25)
        check_console(port, 240)
        if info(port) != previous:
            raise RuntimeError('image identity changed')
        report.append((path, later))
    return report


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('serial')
    args = parser.parse_args()
    with connect(args.serial, 5) as device:
        time.sleep(.25)
        device.reset_input_buffer()
        print(test(device))
