"""Run a bounded, silent board acceptance test. No key injection, install or reboot."""
import argparse
import json
from pathlib import Path
import time

from gpu_bench import connect, query, record, status
from gpu_update import info

# A preset advances the same pilot by a fixed number of 10 ms ticks.
# Measurement begins after fast-forwarding. Keep the two island runs paired.
SCENES = (
    ("start grid", "race", 1),
    ("contacts", "race", 2),
    ("approach to tunnel", "race", 3),
    ("inside tunnel", "race", 5),
    ("last lap", "race", 6),
    ("results", "race", 7),
    ("desert grid", "race", 10),
    ("desert bends", "race", 11),
    ("tunnel 4/5", "race192", 5),
    ("tunnel 1/2", "race120", 5),
    ("desert 4/5", "race192", 11),
    ("desert 1/2", "race120", 11),
    ("island", "island", 0),
    ("compact island", "islandfast", 0),
)


# Keep the original table stable for historical GPU 2.0 reports.
SCENES21 = SCENES[:-2] + (
    ("Pine Park grid", "race", 16),
    ("Pine Park bends", "race", 19),
    ("approach replay", "race", 21),
    ("departure replay", "race", 22),
) + SCENES[-2:]


# Station-based starts let ARM fixtures and the handheld share an exact
# point on the road, independently of the pilot or compiler float flags.
RALLY_SCENES = (
    ("Pine countdown", "race", 1),
    ("Pine turn", "race", 2),
    ("Pine crest", "race", 3),
    ("Pine switchback", "race", 4),
    ("Pine bridge", "race", 5),
    ("Pine mud", "race", 6),
    ("Copper braking", "race", 10),
    ("Copper hairpin", "race", 11),
    ("Bridge 4/5", "race192", 5),
    ("Bridge 1/2", "race120", 5),
    ("Pass 4/5", "race192", 11),
    ("Pass 1/2", "race120", 11),
    ("Frost grid", "race", 16),
    ("Frost ice", "race", 19),
    ("Trackside replay", "race", 21),
    ("Chase replay", "race", 22),
) + SCENES[-2:]


def check_console(port, mhz):
    banner = query(port, '?').split()
    if banner[:2] != ['GPU1', f'{mhz}MHz'] or not {'mesa', 'profile', 'islandfast', 'race192', 'race120'} <= set(banner):
        raise ValueError('unsupported guest or clock')
    state = status(port)
    if state['busy'] or state['fault'] or state['err'] or state['mv'] < 3500:
        raise RuntimeError(state)
    fields = query(port, 'usb').split()
    stats = dict(x.split('=') for x in fields[1:])
    if fields[0] != 'CDC' or any(int(stats[k]) for k in ('stalls', 'heals', 'recovered')):
        raise RuntimeError(fields)


def run(port, folder, speed, seconds, busy):
    if speed not in (30, 48, 60) or seconds not in range(4, 31):
        raise ValueError('use a 4 to 30 second window and 30, 48 or 60 MHz SPI')
    check_console(port, 240)
    size, crc, _ = info(port)
    mhz, br = (192, 0) if speed == 48 else (240, int(speed == 30))
    folder.mkdir(exist_ok=False)
    features = query(port, '?').split()
    scenes = RALLY_SCENES if 'rally' in features else SCENES21 if 'gpu21' in features else SCENES
    if 'city' in features:
        scenes = scenes[:-2] + (('Palm Quay boulevard', 'island', 0), ('Palm Quay coast', 'islandfast', 3))
    metadata = dict(bytes=size, crc32=f'{crc:08x}', spi_mhz=speed, seconds=seconds,
                    queries=busy, scenes=scenes)
    (folder/'run.json').write_text(json.dumps(metadata, indent=2))
    if mhz == 192:
        if query(port, 'pll 192') != 'OK':
            raise RuntimeError('clock switch failed')
        check_console(port, mhz)
    log = folder/'trials.jsonl'

    def measure(path, pat, duration):
        result = record(port, log, path, br, pat, duration, busy=busy and duration>0)
        if result['sclk_khz'] != speed*1000 or result['stack'] < 128:
            raise RuntimeError('unexpected clock or low stack')
        check_console(port, mhz)
        return result

    # Compare complete frames before sending unchecked pixels to the LCD.
    measure('ram', 6, 0)
    for check, preset in [('compare', 0), ('racecheck', 2), ('racecheck', 10), ('islandcheck', 2)]:
        measure(check, preset, 0)
    rows = []
    for name, path, pat in scenes:
        r = measure(path, pat, seconds)
        p = r['profile']
        packets = p['packets']/r['frames']
        expected = {'race192': 204, 'race120': 147}.get(path, 241)
        if path.startswith('race') and 'gpu2' in query(port,'?').split():
            uploads = 18
            if 'gpu21' in query(port,'?').split():
                fields = dict(x.split('=') for x in query(port,'stats2').split()[1:])
                uploads = int(fields['uploads'])
                if uploads < 18 or (uploads-18)%4:
                    raise RuntimeError('invalid texture page replacement count')
            expected = (expected*r['frames']+uploads)/r['frames']
        if path == 'islandfast' and 'city' in features:
            expected = 121
        if not (121 <= packets < 241 if path == 'islandfast' and 'city' not in features else packets == expected):
            raise RuntimeError('unexpected packet count')
        rows.append(dict(scene=name, fps=r['fps'], p50_ms=r['p50_ms'], p99_ms=r['p99_ms'],
                         worst_ms=r['max_ms'], packets=packets, spi_bytes=p['wire_per_frame'],
                         peak=p['peak'], quality=p['quality'], changes=p['changes'],
                         panel_waits=r['stalls'], stack_words=r['stack']))
        (folder/'scenes.json').write_text(json.dumps(rows, indent=2))
        if r['fps'] < 20:
            raise RuntimeError(f'{name} below the 20 FPS target')
    measure('ram', 7, 0)
    if mhz == 192:
        if query(port, 'pll 240') != 'OK':
            raise RuntimeError('clock restore failed')
        check_console(port, 240)
    if info(port)[:2] != (size, crc):
        raise RuntimeError('firmware changed')
    return rows


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('serial')
    parser.add_argument('new_folder', type=Path)
    parser.add_argument('--speed', type=int, choices=(30,48,60), default=48)
    parser.add_argument('--seconds', type=int, choices=range(4,31), default=5)
    parser.add_argument('--busy', action='store_true', help='poll status during acquisition')
    args = parser.parse_args()
    with connect(args.serial, 5) as port:
        time.sleep(.25)
        port.reset_input_buffer()
        results = run(port, args.new_folder, args.speed, args.seconds, args.busy)
        if results[-1]['scene'].startswith('Palm Quay'):
            for row in results[-2:]:
                print(f"{row['scene']}: {row['fps']} FPS")
        else:
            print(f"Compact island throughput relative to normal: {results[-1]['fps']/results[-2]['fps']:.2f}x")
