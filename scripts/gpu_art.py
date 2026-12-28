"""Compile original procedural road materials into GPU2 texture words."""
import argparse
import hashlib
import json
from pathlib import Path
from random import Random
import struct

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "firmware/build/arcade/gpu_road_art.inc"


def tile(page, mesa):
    rng = Random(23 + page + mesa * 100)
    for y in range(32):
        for x in range(32):
            n = rng.randrange(4)
            if page == 0:
                # The six wheel paths and the two longitudinal repairs
                # repeat exactly at the UV seam. Keep noise low contrast.
                tone = 6 + n
                if x in (4, 7, 14, 17, 24, 27):
                    tone -= 3
                if x in (1, 30):
                    tone += 4
                if x == 12 and y < 15 or y == 22 and 16 < x < 25:
                    tone = 2
                if x in (0, 31):
                    tone = 14 + (y // 8 % 2)
            elif page == 1:
                tone = 7 + n // 2 - (x % 10 in (4, 7))
            elif page == 2:
                if mesa:
                    tone = min(15, 3 + n + y // 6 + ((x + y * 3) % 17 < 2) * 4)
                else:
                    tone = 5 + n + (x // 8 & 1) - (y % 8 == 0) * 3
            else:
                if mesa:
                    tone = (x // 4 + y // 2 + n // 3) % 5 + 6
                    if y in (4, 17, 18, 27):
                        tone -= 3
                else:
                    tone = 2 + (x // 8 & 1)
                    if y % 4 < 2 and x % 4 < 3 and n:
                        tone = (9, 12, 13, 15)[rng.randrange(4)]
            yield tone


def rgb(c):
    r, g, b = bytes.fromhex(c)
    return (r >> 3) * 2048 + (g >> 2) * 32 + (b >> 3)


def ramp(a, b):
    lo, hi = bytes.fromhex(a), bytes.fromhex(b)
    return [rgb(bytes((x*(15-i)+y*i)//15 for x,y in zip(lo,hi)).hex()) for i in range(16)]


def small_levels(tiles):
    """Four 16x16 and four 8x8 tiles on two physical pages, with local UV bounds."""
    result = []
    for side in (16,8):
        out = [None]*1024
        bounds = []
        stride = 32//side
        for i,src in enumerate(tiles):
            if len(src)!=1024 or any(x<0 or x>15 for x in src):
                raise ValueError("invalid indexed mip source")
            left,top = (i%2)*16,(i//2)*16
            if top+side>32:
                raise ValueError("too many tiles for a mip page")
            # Leave a gutter around each 8x8 tile. Coordinates in the
            # manifest are inclusive texel centres, not repeating UVs.
            if side==8:
                left+=4
                top+=4
            bounds.append([left,top,left+side-1,top+side-1])
            for y in range(side):
                for x in range(side):
                    samples = [src[(y*stride+dy)*32+x*stride+dx]
                               for dy in range(stride) for dx in range(stride)]
                    pos=(top+y)*32+left+x
                    if out[pos] is not None:
                        raise ValueError("overlapping mip rectangles")
                    out[pos]=(sum(samples)+len(samples)//2)//len(samples)
        packed=bytes((a or 0) | ((b or 0)<<4) for a,b in zip(out[::2],out[1::2]))
        result.append((side,bounds,packed))
    return result


def compile_pack(mesa, folder):
    words = []
    for page in range(4):
        pixels = list(tile(page, mesa))
        if folder:
            from PIL import Image
            with Image.open(folder / f"{mesa}-{page}.png") as im:
                if im.size != (32, 32) or im.mode != 'P':
                    raise ValueError("expected indexed 32x32 PNG")
                pixels = list(im.getdata())
        if len(pixels) != 1024 or not all(0 <= p < 16 for p in pixels):
            raise ValueError("texel overflow")
        words.extend(sum(pixels[j+k] << (k*4) for k in range(4)) for j in range(0,1024,4))
    tones = (["242435 635866", "393342 8b7974", "514456 928078", "564b56 a49892",
              "804432 ffb65c", "be663a fff7a0", "7c352f e98149", "944139 ffbe65"] if mesa else
             ["0b0a24 2f3260", "100f29 424880", "171632 585585", "272044 8e72ad",
              "100c24 423473", "21174a 735ad8", "08072c 4262b5", "130a31 f88db5"])
    for i, t in enumerate(tones):
        row = ramp(*t.split())
        if not mesa and i < 4:
            row[14:] = [rgb("704087"), rgb("277ba1")]
        words.extend(row)
    assert len(words) == 1152
    return words


def skyline(mesa):
    """Two depth layers packed in one 512 x 56 strip. Index zero is sky."""
    rng = Random(501+mesa)
    art = [[0]*512 for _ in range(56)]

    def box(x,y,w,h,t):
        for j in range(max(y,0),min(56,y+h)):
            for i in range(w):
                art[j][(x+i)%512] = t

    if not mesa:
        for edge in (False, True):
            x = 0
            while x < 512:
                w = rng.randrange(9,24)
                y = rng.randrange(19,47) if edge else rng.randrange(4,38)
                t = rng.randrange(5,8) if edge else rng.randrange(1,4)
                box(x,y,w,56,t)
                box(x+w-4,y,4,56,t+1)
                box(x+3,y-3,w-7,3,t)
                box(x+5,y-7,1,7,5)
                box(x+5,y-8,1,1,13)
                if edge:
                    neon = rng.choice([9,10,12,13,14])
                    box(x,y,w,1,neon)
                    if w > 15:
                        box(x+2,y,1,56,neon)
                        box(x+3,y,1,56,8)
                for j in range(y+3,55,3):
                    for i in range(x+4,x+w-4,3):
                        if rng.random() < .47:
                            box(i,j,2,1,rng.choice([9,11,12,14,15]) if edge else 4)
                x += w+1
        colors = "000000 683e97 453484 312772 957ed2 211355 100e3c 241552 502583 34dff8 17a6da 7bc4ff ffbd58 ff487d ef65ee fff5a9"
    else:
        for band in range(3):
            for _ in range(16):
                x = rng.randrange(512)
                w = rng.randrange(9,32)
                y = rng.randrange(3,30)+band*12
                for j in range(y,56):
                    flank = (j-y)//3 + max(j-y-10,0)
                    q = w//2+flank+rng.randrange(2)
                    t = 1+4*band
                    box(x-q,j,q*2,1,t+int((j-y)%13<2))
                    box(x+w//6,j,q-w//6,1,t+2)
                    if j-y < 14:
                        box(x-w//4,j,2,1,t+1)
                        box(x+w//5,j,1,1,t+3)
        for i in range(10):
            x = rng.randrange(512)
            box(x,50,2,6,14)
            box(x-2,52,6,2,13)
            box(x+3,50,1,3,14)
        colors = "000000 eac5a0 f1c999 d4a392 d89087 d88a69 fca870 ba6f68 ab6564 c06643 e68948 8d413e 743036 59363e 412c3c ffba70"
    return [rgb(x) for x in colors.split()] + [
        row[x] + (row[x+1]<<4) + (row[x+2]<<8) + (row[x+3]<<12)
        for row in art for x in range(0,512,4)]


def mesh(path):
    vertices, faces = [], []
    material = None
    for line in path.read_text().splitlines():
        words = line.split('#')[0].split()
        if not words:
            continue
        op, *args = words
        if op == 'v' and len(args) == 3:
            point = [round(float(s)*100) for s in args]
            if any(abs(x)>3200 for x in point) or abs(point[2])>200:
                raise ValueError("mesh outside projection bounds")
            vertices.append(point)
        elif op == 'usemtl' and len(args) == 1:
            material = ['metal','panel','reflector'].index(args[0])
        elif op == 'f' and len(args) == 3 and material is not None:
            indices = [int(x)-1 for x in args]
            if len(set(indices)) != 3 or min(indices)<0 or max(indices)>=len(vertices):
                raise ValueError("bad triangle indices")
            faces.append(indices+[material])
        else:
            raise ValueError(line)
    if not 3<=len(vertices)<=32 or not 1<=len(faces)<=16:
        raise ValueError("mesh exceeds racing prop budget")
    return vertices, faces


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--tiles", type=Path)
    parser.add_argument("--mips", action="store_true", help="also export packed mip pages for asset review")
    parser.add_argument("--out", type=Path, default=OUT)
    args = parser.parse_args()
    manifest = {}
    def record(name,data,**meta):
        manifest[name] = dict(sha256=hashlib.sha256(data).hexdigest(), bytes=len(data), **meta)
    lines = ["// Generated by scripts/gpu_art.py. Four packed tiles and eight RGB565 ramps.",
             "static const uint16_t road_art[2][1152]={"]
    for course in range(2):
        data = compile_pack(course, args.tiles)
        if args.mips:
            pixels = [(w>>shift)&15 for w in data[:1024] for shift in range(0,16,4)]
            for size,bounds,packed in small_levels([pixels[i:i+1024] for i in range(0,4096,1024)]):
                name = f"course{course}-mip{size}"
                record(name,packed,uv=bounds,side=size)
                target = args.out.with_suffix('.'+name+'.bin')
                if args.check:
                    if target.read_bytes() != packed:
                        raise SystemExit("stale mip page")
                else:
                    target.parent.mkdir(parents=True,exist_ok=True)
                    target.write_bytes(packed)
        record(f"road{course}",struct.pack("<1152H",*data),pages=4,width=32,height=32,ramps=8)
        lines.append("    {")
        for i in range(0,len(data),12):
            lines.append("        "+",".join(f"0x{x:04x}" for x in data[i:i+12])+",")
        lines.append("    },")
    lines.append("};")
    lines.append("static const uint16_t panorama[2][7184]={")
    for course in range(2):
        data = skyline(course)
        assert len(data) == 7184
        record(f"sky{course}",struct.pack("<7184H",*data),width=512,height=56,colors=16)
        lines.append("    {")
        for i in range(0,len(data),16):
            lines.append("        "+",".join(f"0x{x:04x}" for x in data[i:i+16])+",")
        lines.append("    },")
    lines.append("};")
    points, faces = mesh(ROOT/"assets/racer/chevron.mesh")
    for name,ctype,array in [('points','int16_t',points),('faces','uint8_t',faces)]:
        lines.append(f"static const {ctype} marker_{name}[][{len(array[0])}]={{")
        lines.extend("    {"+",".join(map(str,row))+"}," for row in array)
        lines.append("};")
    record("chevron",b''.join(struct.pack("<hhh",*v) for v in points)+
           b''.join(bytes(f) for f in faces), triangles=len(faces),
           bounds=[[min(x),max(x)] for x in zip(*points)],max_row_words=4*len(faces))
    # One station per 20 metres. The warm and cool courses have different bends.
    lines.append("static const int8_t signs[2][74]={")
    for course,bends in enumerate(([120,-360,700,-900,1120,-1260],
                                   [-80,260,-500,620,-840,1080,-1240])):
        stations = [0]*74
        for bend in bends:
            j=abs(bend)//20
            for i in range(j-1,j+2):
                stations[i]=1 if bend>0 else -1
        record(f"sectors{course}", struct.pack("<74b",*stations),length_m=20)
        lines.append("    {"+",".join(map(str,stations))+"},")
    lines.append("};")
    text = "\n".join(lines)+"\n"
    meta = args.out.with_suffix('.json')
    info = json.dumps(manifest,sort_keys=True,indent=2)+"\n"
    if args.check:
        if args.out.read_text() != text or meta.read_text() != info:
            raise SystemExit("stale road art")
    else:
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_bytes(text.encode())
        meta.write_bytes(info.encode())


if __name__ == "__main__":
    main()
