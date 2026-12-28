"""Stage a GPU development image in SRAM. Explicit --install for device writes."""
import argparse
from pathlib import Path
import time
import zlib

import check_gpu
from gpu_bench import connect, query, status


def info(port, *, standalone=False):
    signature, size, crc, limit = query(port, 'fw info').split()
    if signature != 'GPUFW1' and (standalone or signature != 'ARC3'):
        raise ValueError('not an updatable GPU guest')
    return int(size), int(crc, 16), int(limit)


def expect(port, command, reply):
    if query(port, command) != reply:
        raise RuntimeError(f'unexpected reply to {command[:10]}, no retry')


def stage(port, data, crc):
    expect(port, f'fw begin {len(data)} {crc:08x}', 'READY')
    for offset in range(0, len(data), 24):
        chunk = data[offset:offset+24]
        expect(port, f'fw +{offset:05x} {chunk.hex()}', f'NEXT {offset+len(chunk)}')


def update(uid, image, install):
    data = image.read_bytes()
    check_gpu.check(data, image.with_suffix('.elf.symbols').read_text(),
                    image.with_suffix('.elf.ram').read_text())
    crc = zlib.crc32(data)
    with connect(uid, 5) as port:
        time.sleep(.25)
        port.reset_input_buffer()
        if not query(port, '?').startswith('GPU1 240MHz '):
            raise ValueError('return to the GPU launcher at 240 MHz first')
        r = status(port)
        if r['busy'] or r['fault'] or r['mv'] < 3500:
            raise ValueError(r)
        size, old, limit = info(port, standalone=True)
        print(f'Current {size} bytes CRC {old:08x}, candidate {len(data)} CRC {crc:08x}')
        if len(data) > limit:
            raise ValueError('too large for SRAM staging')
        if install and (size, old) == (len(data), crc):
            print('Already installed')
            return
        stage(port, data, crc)
        if not install:
            expect(port, 'fw cancel', 'OK')
            print('Staged then cancelled. No flash write.')
            return
        expect(port, f'fw apply GPU1 {crc:08x}', 'INSTALL')
    time.sleep(4)
    with connect(uid, 12) as port:
        time.sleep(.35)
        port.reset_input_buffer()
        if (not query(port, '?').startswith('GPU1 240MHz ') or
                info(port)[:2] != (len(data), crc) or status(port)['fault']):
            raise RuntimeError('post-reset verification failed')
        print('Boot and full flash CRC verified')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('serial')
    parser.add_argument('image', type=Path)
    parser.add_argument('--install', action='store_true')
    args = parser.parse_args()
    update(args.serial, args.image, args.install)
