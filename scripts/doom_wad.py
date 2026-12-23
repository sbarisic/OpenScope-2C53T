"""Offline Episode 1 preparation. Accept only the two audited source layouts."""
import argparse
import hashlib
from pathlib import Path
import re
import struct
import subprocess
import tempfile

import doom_engine

SUPPLIED = '77cd3852b5f7114ec64a07a1b1ef1f734736a13bbd186477c9111a7dd8c55f82'
SHAREWARE = 'f0cefca49926d00903cf57551d901abe'
MAP = 'THINGS LINEDEFS SIDEDEFS VERTEXES SEGS SSECTORS NODES SECTORS REJECT BLOCKMAP'.split()


def parse(data):
    if len(data) < 12:
        raise ValueError('missing header')
    magic, count, off = struct.unpack_from('<4sII', data)
    if magic not in (b'IWAD', b'PWAD') or not 1 <= count <= 4096 or off + 16 * count > len(data):
        raise ValueError('invalid directory')
    lumps = []
    for pos, size, name in struct.iter_unpack('<II8s', data[off:off+16*count]):
        if pos + size > len(data):
            raise ValueError('lump outside file')
        lumps.append((name.rstrip(b'\0').decode('ascii'), data[pos:pos+size]))
    return lumps


def episode(data):
    if hashlib.sha256(data).hexdigest() != SUPPLIED and not (
            len(data) == 4196020 and hashlib.md5(data, usedforsecurity=False).hexdigest() == SHAREWARE):
        raise ValueError('Expected the supplied four-episode file or DOOM1.WAD shareware 1.9')
    lumps = parse(data)
    last = {key: i for i, (key, _) in enumerate(lumps)}
    result = []
    skip = 0
    for i, (name, body) in enumerate(lumps):
        if i < skip:
            continue
        if re.fullmatch('E[234]M[1-9]', name):
            if [x for x, _ in lumps[i+1:i+11]] != MAP:
                raise ValueError('unexpected map structure')
            skip = i + 11
            continue
        if name in ('DEMO4', 'TEXTURE2', 'D_BUNNY') or name.startswith(('D_E2','D_E3','D_E4','DP')):
            continue
        if name.startswith(('DS','D_')) and i != last[name]:
            continue
        result.append((name,body))
    # Keep every position aligned for the M4's direct cache copies.
    out = bytearray(12)
    entries = bytearray()
    for name, body in result:
        entries.extend(struct.pack('<II8s', len(out), len(body), name.encode()))
        out.extend(body)
        out.extend(bytes(-len(out) % 4))
    struct.pack_into('<4sII', out, 0, b'IWAD', len(result), len(out))
    return out + entries


def verify(data):
    lumps = parse(data)
    names = [name for name, _ in lumps]
    if data[:4] != b'IWAD' or len(data) > 0x8c0000:
        raise ValueError('invalid type or exceeds game allocation')
    for key in ('PLAYPAL','COLORMAP','GENMIDI','PNAMES','TEXTURE1','S_START','S_END','F_START','F_END'):
        if key not in names:
            raise ValueError('missing ' + key)
    if [n for n in names if re.fullmatch('E.M.', n)] != [f'E1M{i}' for i in range(1,10)]:
        raise ValueError('expected just Episode 1')
    for level in range(1,10):
        start = names.index(f'E1M{level}')
        if names[start+1:start+11] != MAP or f'D_E1M{level}' not in names:
            raise ValueError(f'bad map or music for E1M{level}')
        if len(lumps[start+2][1]) % 56:
            raise ValueError('unconverted lines')
    return len(names)


def convert(data):
    raw = episode(data)
    root = doom_engine.REPO
    doom_engine.git("checkout", doom_engine.PIN, "--", "MCUDoomWadUtil/*.c",
                    "MCUDoomWadUtil/*.h", "MCUDoomWadUtil/LICENSE")
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        for src in (root/'MCUDoomWadUtil').glob('*.[ch]'):
            s = src.read_bytes().decode('latin1').replace('\r\n','\n')
            if src.name == 'main.c':
                # Our menu uses the user's own HUD digits and detail icons.
                a, b = s.index('    char mcuWadFileName'), s.index('    if (!loadWad(argv[1]')
                s = s[:a] + s[b:]
                s = s.replace('mergeWadFile(&wadfile, &mcuwadfile);','')
            if src.name == 'wadprocessor.c':
                a, b = s.index('// process gba specific patches'), s.index('    int lumpNum = getLumpNumByName(wadfile, "MAP01")')
                s = s[:a] + '}\n' + s[b:]
            if src.name == 'wadfile.c':
                s = s.replace('fwrite(wadfile->lumps[i].data, 1, size, fp);',
                              'size_t n = wadfile->lumps[i].lump.size;\n'
                              '        if (n) fwrite(wadfile->lumps[i].data, 1, n, fp);\n'
                              '        while (n++ < size) fputc(0, fp);')
            s = re.sub(r'\bmalloc\(', 'calloc(1, ', s)
            (tmp/src.name).write_bytes(s.encode('latin1'))
        (tmp/'input.wad').write_bytes(raw)
        subprocess.run(['gcc','-O1','-fwrapv','-fno-strict-aliasing','-o','convert','main.c',
                        'wadfile.c','wadprocessor.c','-lm'],cwd=tmp,check=True)
        subprocess.run(['./convert','input.wad','prepared.wad'],cwd=tmp,
                       stdout=subprocess.DEVNULL,check=True,timeout=40)
        output = (tmp/'prepared.wad').read_bytes()
    verify(output)
    return output


if __name__ == '__main__':
    p = argparse.ArgumentParser()
    p.add_argument('source', type=Path)
    p.add_argument('output', type=Path)
    a = p.parse_args()
    prepared = convert(a.source.read_bytes())
    print(len(prepared), 'bytes,', verify(prepared), 'entries,', hashlib.sha256(prepared).hexdigest())
    with a.output.open('xb') as f:
        f.write(prepared)
