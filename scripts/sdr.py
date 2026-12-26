"""Control the standalone SDR. All commands require a responding SDR guest."""
import argparse
from pathlib import Path
import struct
import time
import zlib

import serial

from cdc_flash import stream_ports


def request(port, command):
    line = command.encode('ascii')
    if not line or len(line) > 42 or not all(32 <= x <= 126 for x in line):
        raise ValueError('invalid command line')
    port.write(b'sdr ' + line + b'\r\n')
    header = port.read_until(b'\n', 128)
    if header.startswith(b'ERR'):
        raise ValueError(header.decode().strip())
    if header.startswith(b'DATA '):
        fields = header.split()
        length = int(fields[1])
        sizes = {'screen': 38432, 'iq': 16256, 'bins': 320, 'baseband': 12800, 'trace': 3908, 'symbols': 3616, 'history': 3736, 'audio': 5000}
        if length != sizes.get(command):
            raise ValueError('unexpected snapshot length')
        # Firmware v1 ends bulk transfers on a 64-byte packet. A following
        # status response supplies the short packet Windows CDC waits for.
        if command != 'audio':
            port.write(b'sdr\r\n')
        data = port.read(length)
        if command != 'audio':
            read_status(port, port.read_until(b'\n', 128))
        if len(data) != length or zlib.crc32(data) != int(fields[2], 16):
            raise ValueError('incomplete or corrupt snapshot')
        return header.decode().strip(), data
    return read_status(port, header)


def read_status(port, header):
    if header.strip() != b'OpenScope SDR v1':
        raise ValueError(f'no SDR reply ({header[:64]!r})')
    lines = [header]
    for _ in range(7):
        lines.append(port.read_until(b'\n', 200))
        if lines[-1].startswith(b'cache:') and lines[-1].endswith(b'\n'):
            return b''.join(lines).decode().strip(), None
    raise ValueError('incomplete SDR status')


def trace(port, out, seconds):
    """Store CRC-protected packets unchanged. Keep one second of overlap."""
    end = time.monotonic() + seconds
    previous = None
    with out.open('xb') as f:
        while time.monotonic() < end:
            _, chunk = request(port, 'trace')
            generation, first, tick = struct.unpack_from('<III', chunk)
            if previous is not None:
                epoch, next_seq = previous
                if epoch != generation or first > next_seq:
                    print('Discontinuity at', generation, first, tick)
            previous = generation, first + 400
            f.write(struct.pack('<II', len(chunk), zlib.crc32(chunk)) + chunk)
            time.sleep(.45)


def trace_samples(path):
    """Yield epoch, sequence and (I, Q, flag), skipping duplicate overlap."""
    epoch = next_seq = None
    with path.open('rb') as f:
        while head := f.read(8):
            length, crc = struct.unpack('<II', head)
            if length != 3908:
                raise ValueError('bad trace length')
            data = f.read(length)
            if len(data) != length or zlib.crc32(data) != crc:
                raise ValueError('bad trace CRC')
            generation, first = struct.unpack_from('<II', data)
            if epoch != generation:
                epoch, next_seq = generation, first
            for i, sample in enumerate(struct.iter_unpack('<ffB', data[308:]), first):
                if i >= next_seq:
                    yield epoch, i, sample
                    next_seq = i+1


def screenshot(data):
    from PIL import Image
    colors = struct.unpack_from('<16H', data)
    palette = []
    for c in colors:
        palette.extend([(c >> 11)*255//31, ((c >> 5) & 63)*255//63, (c & 31)*255//31])
    img = Image.frombytes('P', (320, 240), data[32:], 'raw', 'P;4')
    img.putpalette(palette)
    return img.convert('RGB')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--serial', required=True, help='USB serial of the target 2C53T')
    parser.add_argument('-o', '--out', type=Path, help='PNG for screen, binary for IQ or bins')
    parser.add_argument('command', nargs='*', help='status, view clock, tune 162000, screen, ...')
    parser.add_argument('--seconds', type=int, default=30, help='trace collection time')
    args = parser.parse_args()
    ports = stream_ports(args.serial)
    if len(ports) != 1:
        parser.error('expected one connected receiver with that serial')
    cmd = ' '.join(args.command) or 'status'
    if cmd == 'audio':
        parser.error('use fm_radio.py for live audio')
    if cmd in ('screen', 'bins', 'iq', 'baseband', 'trace', 'symbols', 'history') and not args.out:
        parser.error('use -o to save a snapshot')
    with serial.Serial(ports[0], 115200, timeout=2, write_timeout=1) as port:
        time.sleep(0.3)  # allow Windows to assert DTR
        port.reset_input_buffer()
        status, data = request(port, 'status')
        if cmd == 'trace':
            return trace(port, args.out, args.seconds)
        if cmd != 'status':
            status, data = request(port, cmd)
        print(status)
        if data is not None:
            if cmd == 'screen':
                screenshot(data).save(args.out, format='PNG')
            else:
                args.out.write_bytes(data)


if __name__ == '__main__':
    main()
