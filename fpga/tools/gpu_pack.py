"""Make a single bounded DEFLATE member for the volatile SSPI loader."""
from pathlib import Path
import sys
import zlib

SIZE = 115638


def pack(raw):
    if len(raw) != SIZE:
        raise ValueError('bad SSPI stream length')
    mask = bytearray((SIZE + 7) // 8)
    for i, v in enumerate(raw):
        if v:
            mask[i >> 3] |= 1 << (i & 7)
    literals = raw.replace(b'\0', b'')
    payload = literals + mask
    if len(payload) > 65536:
        raise ValueError('sparse FPGA image exceeds boot inflater workspace')
    z = zlib.compressobj(9, zlib.DEFLATED, -15)
    data = z.compress(payload) + z.flush()
    if zlib.decompress(data, -15) != payload:
        raise ValueError('round trip failed')
    lines = [f'#define GPU_IMAGE_CRC 0x{zlib.crc32(raw):08x}u',
             f'#define GPU_PAYLOAD_SIZE {len(payload)}u',
             'static const uint8_t gpu_packed[] = {']
    for j in range(0, len(data), 24):
        lines.append(','.join(map(str, data[j:j+24])) + ',')
    lines.append('};')
    print(lines[0], 'bytes', len(raw), '->', len(payload), '->', len(data))
    return '\n'.join(lines)+'\n'


if __name__ == '__main__':
    bits = ''.join(Path(sys.argv[1]).read_text().split())
    if len(bits) != SIZE * 8 or set(bits) != set('01'):
        raise ValueError('bad SSPI stream')
    Path(sys.argv[2]).write_text(pack(int(bits, 2).to_bytes(SIZE, 'big')))
