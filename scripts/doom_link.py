"""Trace compiled GPU submissions and compare lossless SPI3 wire costs offline."""
import argparse
import itertools
import os
from pathlib import Path
import struct

RECORD = struct.Struct('<BHIIH')


def mask_encode(data):
    result = bytearray()
    last = None
    for i in range(0, len(data), 8):
        at = len(result)
        result.append(0)
        for j, value in enumerate(data[i:i+8]):
            if value == last:
                result[at] |= 1 << j
            else:
                result.append(value)
                last = value
    return bytes(result)


def mask_decode(data, size):
    out = bytearray()
    i = 0
    while len(out) < size:
        if i >= len(data):
            raise ValueError('missing mask')
        bits = data[i]
        i += 1
        for _ in range(min(8, size-len(out))):
            if bits & 1:
                if not out:
                    raise ValueError('leading repeat')
                out.append(out[-1])
            else:
                if i >= len(data):
                    raise ValueError('missing literal')
                out.append(data[i])
                i += 1
            bits >>= 1
        if bits:
            raise ValueError('nonzero unused bits')
    if i != len(data):
        raise ValueError('trailing data')
    return bytes(out)


def runs(data):
    literal = 0
    cost = 0
    for _, group in itertools.groupby(data):
        n = len(list(group))
        while n >= 3:
            cost += literal + (literal+127)//128 + 2
            literal = 0
            n = max(0, n-128)
        literal += n
    return cost + literal + (literal+127)//128


def crc(data):
    value=0xffffffff
    for b in data:
        value ^= b<<24
        for _ in range(8):
            value=((value<<1)&0xffffffff) ^ (0x04c11db7 if value>>31 else 0)
    return value


class WirePeer:
    """Independent model at the STM32-style SPI/DMA buffer boundary."""
    def __init__(self):
        self.textures=bytearray(4096)
        self.light=bytearray(2048)
        self.tag=self.flags=self.pairs=self.bytes=self.draws=self.savings=0
        self.result=b''
        self.consumed=True

    def handle(self, packet):
        self.bytes+=len(packet)
        out=bytearray(len(packet))
        out[1:5]=bytes((0x5a,self.tag,self.flags,len(self.result)&255))
        if not packet[0]:
            assert len(packet)==6
            return out
        op,tag,slot,p,d,n,stored,end=struct.unpack_from('>BBHIIHHH',packet)
        assert end+4==len(packet) and end>=19 and crc(packet)==0
        assert tag==(self.tag+1)&255
        if not self.consumed:
            assert len(self.result)<=end-18
        count=min(len(self.result),end-18)
        out[18:18+count]=self.result[:count]
        out[-4:]=crc(out[1:-4]).to_bytes(4,'big')
        if op==0xe0:
            self.consumed=True
            return out
        if self.result and not self.consumed:
            self.pairs+=1
        self.tag=tag
        self.flags=0
        self.result=b''
        self.consumed=False
        if op in (0xd1,0xd2):
            assert 0<stored<=n and 18+stored<=end
            b=packet[18:18+stored]
            target=self.textures if op==0xd1 else self.light
            assert slot+n<=len(target)
            target[slot:slot+n]=b if stored==n else mask_decode(b,n)
        else:
            assert op in (0xd3,0xd4) and not stored and 0<n<=320
            self.draws+=1
            raw=bytearray()
            for _ in range(n):
                address=((p>>4)&4032)|(p>>26) if op==0xd4 else (slot&4095)+(p>>25)
                raw.append(self.light[(slot>>12)*256+self.textures[address]])
                p=(p+d)&0xffffffff
            packed=mask_encode(raw)
            self.result=packed if len(packed)<n else bytes(raw)
            self.flags=(64 if len(self.result)<n else 0)|(len(self.result)>>8)
            self.savings+=n-len(self.result)
        return out


def capture(image, wad, path, level):
    from test_doom_arm import exercise
    os.environ['DOOM_TEST_PEER'] = 'gpu'
    with path.open('wb') as f:
        def submit(op, slot, pos, step, data):
            f.write(RECORD.pack(op, slot, pos, step, len(data)) + data)
        exercise(image, wad.read_bytes(), level, submit)


def records(path):
    with path.open('rb') as f:
        while header := f.read(RECORD.size):
            op, slot, pos, step, size = RECORD.unpack(header)
            data = f.read(size)
            if len(data) != size:
                raise ValueError('truncated trace')
            yield op, slot, pos, step, data


def link_cost(previous, upload):
    # One 6-byte ready poll, 18-byte header, at least one byte of
    # payload, then 4 bytes of CRC. A completed upload's ACK is also
    # the next request's credit. A drain does not queue another job.
    return 6 + 18 + max(1,previous,upload) + 4


def model(paths):
    # Single request in flight. Previous output overlaps a subsequent
    # descriptor or upload only after rendering and before the frame drain.
    totals = [[0]*4 for _ in range(4)]
    wire = [0]*4
    link = [0]*3
    pixels = 0
    frames = 0
    first = [0]*4
    hot = [0, 0]
    for path in paths:
        previous = [0, 0]
        pending = [0]*3
        frame = 0
        for op, slot, pos, step, b in records(path):
            n = len(b)
            packed = mask_encode(b)
            assert mask_decode(packed, n) == b
            z = min(n, len(packed))
            draw = op >= 0xd3
            if op:
                if draw:
                    pixels += n
                r = min(n, runs(b) + 2*draw)
                for i, v in enumerate([1, n, r, z]):
                    totals[op-0xd1][i] += v
                    if not frame:
                        first[i] += v
                wire[0] += 18+n
                wire[1] += 18+z
                if draw and n >= 80 and z <= n//5:
                    hot[0] += 1
                    hot[1] += n
            # Compare identical V2 framing with raw results, encoded
            # results only, then optimistic precompression of all uploads.
            for i, count in enumerate([n, z, z]):
                if op or pending[i]:
                    link[i] += link_cost(pending[i], 0 if draw else (z if i==2 else n))
                pending[i] = count if draw else 0
            for i, count in enumerate([n, z]):
                tx = 0 if draw else count
                if op or previous[i]:
                    wire[i+2] += 18 + max(previous[i], tx)
                previous[i] = count if draw else 0
            if not op:
                frames += 1
                frame += 1
    print('first frames [count, raw, run, mask]', first)
    for name, row in zip(['texture', 'light', 'column/post', 'span'], totals):
        print(name, row)
        if any(pending):
            raise ValueError('trace missing final drain')
    print(frames, 'frames. Normalized at 18 bytes overhead [legacy, mask, duplex, both]', wire)
    print('V2 minimum wire bytes [raw, masked output, both masked]',link)
    if frames and pixels:
        print('V2 at SPI 60 MHz, ms/frame', [round(n/(7500*frames),3) for n in link])
        print('V2 bus cycles/pixel at MCU 240 MHz', [round(32*n/pixels,2) for n in link])
    print('long draws, at least 5:1 compression [count, pixels]', hot)
    print('Normalized excludes polls. V2 assumes one poll per transaction.')
    print('Both exclude setup, CPU work, render stalls and cache hazards.')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path)
    parser.add_argument('--image', type=Path)
    parser.add_argument('--wad', type=Path)
    args = parser.parse_args()
    paths = [args.folder/f't{i}' for i in range(1, 10)]
    if args.image and args.wad:
        args.folder.mkdir(parents=True, exist_ok=True)
        for level, path in enumerate(paths, 1):
            capture(args.image, args.wad, path, level)
    model(paths)
