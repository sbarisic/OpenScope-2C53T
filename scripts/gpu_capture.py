"""Receive a CRC-independent pixel comparison capture from FPGA MISO as RGB565."""
import argparse
from pathlib import Path
import struct
import zlib
import time
from gpu_bench import PATHS, connect, query, status


def png(pixels):
    """Expand RGB565 exactly to 8-bit RGB, with no external image libraries."""
    if len(pixels)!=320*240*2:
        raise ValueError('incomplete RGB565 frame')

    def chunk(key, data):
        return struct.pack('>I',len(data))+key+data+struct.pack('>I',zlib.crc32(key+data))

    bitmap=bytearray()
    for i,(pixel,) in enumerate(struct.iter_unpack('<H',pixels)):
        if not i%320:
            bitmap.append(0)
        red,green,blue=pixel>>11,(pixel>>5)&63,pixel&31
        bitmap.extend(((red<<3)|(red>>2),(green<<2)|(green>>4),(blue<<3)|(blue>>2)))
    header=struct.pack('>2I5B',320,240,8,2,0,0,0)
    return (b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',header)+chunk(b'IDAT',zlib.compress(bitmap))
            +chunk(b'IEND',b''))


def capture(port, name, preset):
    if name == 'citycheck':
        if 'city' not in query(port, '?').split():
            raise ValueError('Palm Quay requires a city-capable guest')
        name = 'islandcheck'  # preserve the second game's USB path ID
    if name not in ('compare', 'racecheck', 'islandcheck') or preset not in range(24 if name=='racecheck' else 8):
        raise ValueError('invalid capture path or preset')
    path = PATHS.index(name)
    if preset >= 16 and 'park' not in query(port,'?').split():
        raise ValueError('unsupported course')
    if preset >= 8 and 'mesa' not in query(port,'?').split():
        raise ValueError('unsupported course')
    current = status(port)
    # A previous USB snapshot can outlast the freshness window of
    # the battery monitor. Wait for a new sample without repeating snap.
    for _ in range(20):
        if current['busy'] or current['fault'] or current['mv']:
            break
        time.sleep(.25)
        current = status(port)
    if current['busy'] or current['fault'] or current['mv'] < 3500:
        raise RuntimeError(current)
    if query(port, f'snap {path} {preset}') != 'RGB565 320 240':
        raise ValueError('bad format')
    pixels = bytearray()
    for i in range(240):
        line = port.read(642)
        if len(line) != 642 or int.from_bytes(line[:2], 'little') != i:
            raise RuntimeError(f'missing row {i}')
        pixels.extend(line[2:])
    r = status(port)
    if (r['err'] or r['frames'] != 1 or r['busy'] or r['abort'] or r['fault']
            or r['path'] != name or r['pat'] != preset):
        raise RuntimeError(r)
    return pixels


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('serial')
    p.add_argument('path', choices=['racecheck', 'compare', 'islandcheck', 'citycheck'])
    p.add_argument('preset', type=int, choices=range(24))
    p.add_argument('output', type=Path, help='new .png file or raw little-endian RGB565 output')
    a = p.parse_args()
    if a.output.exists():
        p.error('choose a new output file')
    with connect(a.serial, 5) as port:
        time.sleep(.2)
        port.reset_input_buffer()
        if not query(port, '?').startswith('GPU1 '):
            raise ValueError('wrong firmware')
        data = capture(port, a.path, a.preset)
    with a.output.open('xb') as f:
        f.write(png(data) if a.output.suffix.lower()=='.png' else data)
    print(a.output, 'RGB565 CRC32', f'{zlib.crc32(data):08x}')
