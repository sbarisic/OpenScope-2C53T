"""Lossless DLK2 game container. Keep offsets in the original prepared IWAD."""
from pathlib import Path
import argparse
import struct
import zlib

import doom_wad
from doom_link import mask_encode, mask_decode

HEADER = struct.Struct('<4s7I')
PAGE, BLOCK, MAX = 4096, 128, 0x8c0000


# Optional directly addressable copies for repeated, unaligned MCU reads.
RUNS = struct.Struct('<4s4I')


def pack(data, *, direct=True):
    doom_wad.verify(data)
    # Keep directory, simulation data, sound and music contiguous. Anchor
    # page boundaries to the 64x64 flats and compress sprites and patches too.
    _, count, directory = struct.unpack_from('<4sII', data)
    entries = list(struct.iter_unpack('<II8s', data[directory:directory+count*16]))
    # Some converters give marker lumps offset zero. Locate real data.
    names = [e[2].rstrip(b'\0') for e in entries]
    def first(marker):
        return next(a for a, n, _ in entries[names.index(marker)+1:] if n)
    flat = first(b'F_START')
    sprite = first(b'S_START')
    base = sprite - ((sprite-flat) % PAGE)
    if not 12 <= base < flat < len(data) <= MAX:
        raise ValueError('unsupported texture layout')
    pages = (len(data)-base+PAGE-1)//PAGE
    out = bytearray(HEADER.size)
    out.extend(data[:base])
    index = len(out)
    out.extend(bytes((pages+1)*4))
    for j in range(pages):
        at = base+j*PAGE
        raw = data[at:at+PAGE]
        block = bytearray(PAGE//BLOCK)
        for i in range(0, len(raw), BLOCK):
            b = raw[i:i+BLOCK]
            encoded = mask_encode(b)
            best = encoded if len(encoded)<len(b) else b
            block[i//BLOCK] = len(best)
            block.extend(best)
        struct.pack_into('<I',out,index+4*j,len(out))
        out.extend(block if len(block)<len(raw) else raw)
    struct.pack_into('<I',out,index+4*pages,len(out))
    if direct:
        patches = first(b'P_START')
        # A patch can have a five-byte gap between its pixel columns.
        # Reading those columns from the archive can cost two decodes each.
        # Include the early sprites (weapons and common enemies) when they fit.
        room = MAX-len(out)-RUNS.size-(flat-patches)
        if room>=0 and base<=sprite<patches<flat:
            end = sprite + min(patches-sprite, room, 1024*1024)
            out.extend(RUNS.pack(b'RUN2',sprite,end,patches,flat))
            out.extend(data[sprite:end])
            out.extend(data[patches:flat])
    if len(out)>MAX:
        raise ValueError('game area exceeded')
    HEADER.pack_into(out,0,b'DLK2',len(data),zlib.crc32(data),base,pages,len(out),BLOCK,0)
    struct.pack_into('<I',out,28,zlib.crc32(out[:28]))
    if unpack(out)!=data:
        raise ValueError('round trip failed')
    return bytes(out)


def unpack(blob):
    if not HEADER.size <= len(blob) <= MAX:
        raise ValueError('physical length')
    magic,size,crc,base,pages,total,block,check = HEADER.unpack_from(blob)
    if (magic!=b'DLK2' or total!=len(blob) or block!=BLOCK or
            not 12<=base<size<=MAX or check!=zlib.crc32(blob[:28]) or
            pages!=(size-base+PAGE-1)//PAGE):
        raise ValueError('invalid DLK2 header')
    index = HEADER.size+base
    first = index+4*(pages+1)
    if first>total:
        raise ValueError('truncated table')
    offsets = struct.unpack_from(f'<{pages+1}I',blob,index)
    if offsets[0]!=first or offsets[-1]>total:
        raise ValueError('invalid page extent')
    out = bytearray(blob[HEADER.size:index])
    for a,b in zip(offsets,offsets[1:]):
        n = min(PAGE,size-len(out))
        if not 0 < b-a <= n or b>total:
            raise ValueError('invalid page length')
        if b-a==n:
            out.extend(blob[a:b])
            continue
        p = a+32
        for i in range(0,n,BLOCK):
            count = min(n-i,BLOCK)
            if p>b or not 0<blob[a+i//BLOCK]<=count:
                raise ValueError('invalid block')
            end = p+blob[a+i//BLOCK]
            if end>b:
                raise ValueError('truncated block')
            value = blob[p:end]
            out.extend(value if len(value)==count else mask_decode(value,count))
            p = end
        if p!=b:
            raise ValueError('trailing block data')
    if len(out)!=size or zlib.crc32(out)!=crc:
        raise ValueError('logical CRC')
    if offsets[-1]!=total:
        at = offsets[-1]
        if at+RUNS.size>total:
            raise ValueError('short direct index')
        tag,a,b,c,d = RUNS.unpack_from(blob,at)
        at += RUNS.size
        if tag!=b'RUN2' or not base<=a<=b<=c<d<=size or at+b-a+d-c!=total:
            raise ValueError('direct range')
        if blob[at:at+b-a]!=out[a:b] or blob[at+b-a:]!=out[c:d]:
            raise ValueError('direct copy differs')
    doom_wad.verify(out)
    return bytes(out)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source',type=Path)
    parser.add_argument('target',type=Path)
    parser.add_argument('--unpack',action='store_true')
    parser.add_argument('--compact',action='store_true',help='omit optional fast MCU reads')
    args=parser.parse_args()
    src=args.source.read_bytes()
    result=unpack(src) if args.unpack else pack(src,direct=not args.compact)
    with args.target.open('xb') as f:
        f.write(result)
    print(f'{len(src)} -> {len(result)} bytes, CRC32 {zlib.crc32(result):08X}')
