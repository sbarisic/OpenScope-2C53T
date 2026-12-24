"""Host-only checks for mask blocks, packet integrity and DLK2 bounds."""
from pathlib import Path
import random
import sys
import zlib

from doom_link import mask_encode, mask_decode, crc, link_cost
from doom_pack_game import pack, unpack


def rejected(function, *args):
    try:
        function(*args)
    except ValueError:
        return
    raise AssertionError("malformed input accepted")


def check(wad):
    assert link_cost(0,0)==29
    assert link_cost(48,80)==108
    assert link_cost(80,48)==108
    assert link_cost(320,0)==348
    assert crc(b'123456789') == 0x0376e6e7
    rng = random.Random(0x2c53)
    for size in range(1,321):
        for source in (bytes(size), bytes([255])*size, rng.randbytes(size),
                       bytes(i%2 for i in range(size)), bytes(i//17 for i in range(size))):
            encoded = mask_encode(source)
            assert mask_decode(encoded,size) == source
            rejected(mask_decode,encoded[:-1],size)
            rejected(mask_decode,encoded+b'x',size)
            rejected(mask_decode,bytes([encoded[0]|1])+encoded[1:],size)
            if size%8:
                bad = bytearray(mask_encode(bytes(size)))
                bad[-1 if size>8 else 0] |= 128
                rejected(mask_decode,bad,size)
    compact=pack(wad,direct=False)
    assert unpack(compact)==wad
    blob=pack(wad)
    if len(blob)>len(compact):
        for pos in (0,4,8,12,16,20):
            bad=bytearray(blob)
            bad[len(compact)+pos]^=1
            rejected(unpack,bad)
    assert unpack(blob)==wad
    for where in (0,4,8,12,16,20,24,28,32,len(blob)-1):
        bad=bytearray(blob)
        bad[where]^=1
        rejected(unpack,bad)
    rejected(unpack,blob[:-1])
    print(f'PASS mask lengths 1..320, malformed inputs, DLK2 {len(blob)} bytes, CRC32 {zlib.crc32(blob):08X}')


if __name__ == '__main__':
    check(Path(sys.argv[1]).read_bytes())
