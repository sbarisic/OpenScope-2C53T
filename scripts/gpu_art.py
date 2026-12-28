"""Compile original procedural road materials into GPU2 texture words."""
import argparse
import hashlib
import math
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


def rally_tile(course, page):
    """Seamless, low-contrast aggregate and verge maps for the rally stages."""
    rng = Random(1347 + course * 17 + page)
    field = [rng.randrange(-7, 8) for _ in range(1024)]

    def noise(x, y):
        return field[(y % 32)*32 + x % 32]

    result = []
    for y in range(32):
        for x in range(32):
            grain = noise(x, y)
            # Directional wear runs with the track. Broader patches break
            # up individual stones and keep some shape in the mip levels.
            streak = sum(noise(x, y+j) for j in range(-2, 3))
            patch = sum(noise(x+i, y+j) for i in range(-2, 3) for j in range(-2, 3))
            if page == 2:
                # Clumps of heather, scree and snow-covered rock.
                value = 8 + patch//10 + grain//3
                if course == 0:
                    value += 3 if noise(x+1, y+1) > 5 else 0
                elif course == 1:
                    value += (noise(x, y+1)-noise(x, y-1))//4
                else:
                    value = 10 + patch//12 + grain//4
            elif course == 0:
                value = 8 + streak//8 + grain//4 + patch//24
                if grain == 7:
                    value += 3
                elif noise(x-1, y-1) == 7:
                    value -= 3
            elif course == 1:
                value = 8 + grain//5 + streak//10 + patch//20
                if x == 9 + noise(0, y//3)//5 and y < 14:
                    value -= 3
            else:
                value = 9 + patch//21 + streak//9 + grain//6
            result.append(max(1, min(15, value)))
    return result


def compile_pack(mesa, folder, rally=None):
    words = []
    for page in range(4):
        pixels = list(tile(page, mesa))
        if mesa==2:
            rng=Random(87+page)
            for i in range(1024):
                x,y=i%32,i//32
                n=rng.randrange(5)
                if page==0:
                    pixels[i]=max(1,7+n-4*(x in (5,8,21,24))-2*(x in (4,7,20,23))-(y==14))
                elif page>=2:
                    pixels[i]=min(15,3+n+(y//8%2)*2+4*(n==4 and (x+y)%3==0))
        if rally is not None and page in (0, 2):
            pixels = rally_tile(rally, page)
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
    if mesa==2:
        tones=["151820 565353","222127 706b65","303234 898179","575961 a39e90",
               "2a451d 9cad47","426120 ccca54","26442c 628542","394735 afa776"]
    # Aggregate the near asphalt in linear brightness space. Page one stores
    # a 16x16 and an 8x8 tile in separate quadrants with local wrap.
    base=[(w>>b)&15 for w in words[:256] for b in (0,4,8,12)]
    reduced=[0]*1024
    for side,offset in ((16,0),(8,16)):
        n=32//side
        for y in range(side):
            for x in range(side):
                t=sum(base[(n*y+j)*32+n*x+i] for i in range(n) for j in range(n))
                reduced[y*32+offset+x]=(t+n*n//2)//(n*n)
    words[256:512]=[sum(reduced[j+k]<<(k*4) for k in range(4)) for j in range(0,1024,4)]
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

    if mesa==2:
        colors="000000 f8f5e1 e4ede9 b5d8db 8bb4b9 6c9ba0 597c88 7da061 607f4a 405d44 243f32 203628 43632b 6c8833 b6b449 9ba73c"
        for x in range(512):
            a=math.tau*x/512
            sky=int(13+4*math.sin(5*a)+2*math.cos(17*a))
            if math.sin(7*a)+math.cos(3*a)>.1:
                box(x,sky,1,int(5+3*math.sin(5*a)),2)
                box(x,sky,1,3,1)
            top=int(26+5*math.sin(4*a)+3*math.cos(9*a)+rng.random()*2)
            box(x,top,1,34,4)
            box(x,top+3,1,34,5)
            hill=int(36+6*math.sin(3*a)+math.cos(18*a))
            box(x,hill,1,32,7)
            box(x,hill+3,1,32,8)
            box(x,50,1,6,14)
        for i in range(200):
            x=rng.randrange(512)
            y=rng.randrange(35,47)
            for j in range(y,51):
                w=1+(j-y)//4
                box(x-w,j,w*2,1,10+i%2)
                box(x-w,j,w,1,9 if j<y+3 else 12)
    elif not mesa:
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


def body(model, face):
    """64x32 original touring-car decals. Zero is keyed transparency."""
    accent, trim, paint = [
        ("dc1727","1f2332","f4f2ee"), ("11ccae","162341","2d56c4"),
        ("ff981d","15192b","fff5d4")][model]
    black, white, silver = "0e1119","fafcff","b2bccc"
    digit = ["111101101101111","010110010010111","111001111100111",
             "111001111001111","101101111001001","111100111001111",
             "111100111101111","111001010010010","111101111101111","111101111001111"]
    def number(x,y):
        if 0<=x<14 and 0<=y<10:
            d=("27","51","83")[model][x//8]
            return x%8<6 and digit[int(d)][y//2*3+x%8//2]=="1"
        return False
    rng=Random(601+face)
    for y in range(32):
        for x in range(64):
            c=paint
            h=abs(x-31.5)
            if face==0:  # roof, boot and bonnet
                if h>29 or 18<h<21: c=accent
                if 23<h<28 and 6<y<24: c=trim
                if 19<y<27 and 9<h<17 and y%2: c=black
                if number(x-25,y-9): c=trim
                if h<11 and 21<=y<24: c=accent
            elif face==1:  # flank
                u=x+y*1.35
                if 36<u<65 or y>22: c=accent
                if 35<u<38 or 55<u<63 or y>=28: c=trim
                if 43<u<45 or 65<u<66 or y==27: c=white
                if x in (21,43) or y==3: c="494455"
                if 23<x<41 and 5<y<21: c=white if 24<x<40 and 6<y<20 else trim
                if number(x-25,y-8): c=black
                if 22<=y<25 and x%7<4: c=white
                if y==1 and x in range(23,28): c=silver
                if any(((x-i)/7)**2+((y-28)/15)**2<1 for i in [12,52]): c=black
            elif face in (2,3):  # nose and tail
                if y>13: c=accent
                if y>26 or h>30: c=trim
                if 3<=y<13 and h<29:
                    c=black
                    if 13<h<28 and 4<=y<11:
                        c=("ffca39" if h>25 else "b50910" if y>8 else "fa3036") if face==3 else (
                            "ffba23" if h>25 else white if y<8 and int(h)%6 else silver)
                    if face==2 and h<11 and y%2: c="444453"
                    if h<3 and 5<y<10: c=accent
                if face==3:
                    if h<9 and 13<y<22: c=white if 15<y<20 else black
                    if y==17 and h<7 and x%3: c=black
                    if 22<h<28 and 26<y<31: c=silver if y==27 else black
                elif 17<y<26 and (h<14 or 17<h<26):
                    c="3c3b43" if y%3==0 else black
                if y==25 and h<24: c=trim
            elif face==4:  # dark wraparound glazing
                c="26344a" if y<24 else "131924"
                if h>27 or y<2 or y>29: c=black
                if 22<h<25 or 7<h<13 and y>18: c="445162"
                if y==3 and h<24: c=silver
            elif face==5:
                dx,dy=(x-31.5)*.5,y-15.5
                d=math.hypot(dx,dy)
                if d>=15.8:
                    yield 0
                    continue
                c=black if d>13 else "3e3d45" if d>11 else silver if d>10 else trim
                if d<10 and (d<3 or math.cos(8*math.atan2(dy,dx))>.4): c=white
                if d<1.6: c=black
            else:  # cylindrical reflection strip, moving with heading
                c=("b2d8e6" if y<10 else "6c96af" if y<14+4*math.sin(x*.31)
                   else "325458" if y<20 else "162337")
                if 12<x<25 and 6<y<9: c=white
                if x%19<2 and 12<y<23: c="182130"
            scale=1.0 if face>=4 else .97+.09*math.cos((y-3)*.2)+rng.random()*.04
            yield max(1,rgb(bytes(min(255,int(k*scale)) for k in bytes.fromhex(c)).hex()))



def tail_lens(u, y):
    """Return a lens colour at signed distance u from the seam, positive inboard."""
    if not -7 <= u <= 37:
        return None
    # A thin, clear upper strip starts at the swept tip on the side.
    # The red bowl opens under it and rounds over at the boot shut line.
    top = 5 + (u+7)//8 + max(0, u-26)**2//26
    bottom = 26 - max(0, 14-u)**2//21
    if y < top or y > bottom or u > 34 + (y-13)//4:
        return None
    if y == top or y == bottom or u == 34 + (y-13)//4:
        return 0x4106
    if y <= top+4:
        return 0xffff if y <= top+2 else 0xbdf7
    if y == top+5:
        return 0x8002
    return 0xe841 if y in (16, 21) else 0xb003 if y < bottom-2 else 0xa002


def coachwork(face):
    """128x64 hand-pixelled fascias, doors and arches for the 60E."""
    metal=ramp("28333c","ebf8ff")
    ink, rubber, steel, silver, ice, red, amber=map(rgb,
        "030713 0c111d 405062 abc4dc fffff9 a4091a ffac25".split())
    plate=(0x5b7d,0x7b6d,0x6bae,0,0x79ef,0x7b6f,0x79a7)
    for y in range(64):
        for x in range(128):
            h=min(x,127-x)
            c=metal[max(2,12-y//7)]
            if y in (8,9,38,53): c=metal[14 if y in (8,38) else 4]
            if face==1:
                # Rear lamp tip, swept front lens, sill, four doors and
                # small chrome air extractor aft of the front wheel.
                # Double highlight above the handles, dark lower door
                # reflection and sculpted lower sill in silver-grey.
                if 12<=x<=111:
                    c=metal[max(1,11-y//8)]
                    if y in (5,6,7): c=metal[15]
                    if y in (8,9): c=metal[6]
                    if 37<=y<=51: c=metal[7-(y-37)//3]
                    if 52<=y<57:c=metal[10 if y<55 else 5]
                if x<12:
                    # At the outer crease the side map reaches row 10
                    # where the tail reaches 13, then both reach 30.
                    v=round(y*1.3 if y<10 else 13+(y-10)*.85) if y<30 else y
                    lens=tail_lens(-x,v)
                    if y in (8,9):c=metal[11]
                    if lens is not None:c=lens
                if x>=111 and 5+(127-x)//3<=y<20-(127-x)//2:c=ice if y<=12 else steel
                if x in (36-max(0,y-30)//4,61,92-y//16) and y<54:c=metal[1]
                if x in (37-max(0,y-30)//4,62,93-y//16) and y<54:c=metal[10]
                if 9<=y<=12 and (39<=x<=46 or 67<=x<=74):c=silver if y<11 else ink
                if 92<=x+y//10<=99 and 11<=y<=20:c=ink if y%3 else silver
                if 93<=x<=98 and 13<=y<=14:c=(0x04bf,0x1091,0xe107)[(x-93)//2]
                if y>=56:c=ink if y>61 else metal[10]
                a=min(abs(x-24),abs(x-103))
                d=(a*3)**2+max(0,44-y)**2
                if d<1310:c=metal[13 if d>1150 else 6]
                if d<1025:c=rubber
                if y>48 and h<(y-48)//2:c=rubber
            elif face==2:
                # Outer corners sweep back. Inboard lamps and the twin
                # slatted intakes sit lower than the brows.
                if 1<=h<41 and 1+h//4<=y<=19+h//9:
                    c=silver if y<=2+h//4 else rubber
                    for a,b in ((13,13),(30,16)):
                        d=(h-a)**2+(y-b)**2
                        if d<=58:c=steel if d>44 else ice if d>=21 else ink if d>6 else ice
                    if h<6 and 7<=y<=10:c=amber
                if 41<=h<=62 and 8<=y<=29 and (h-41)+(29-y)>=5 and 62-h+29-y>=2:
                    c=silver if h<43 or h>60 or y<10 or y>27 or h-41+29-y<7 else steel if h%3==0 else ink
                if 35<=y<=55 and (h>35-(y-35)//3 or 5+(y-35)//5<=h<27):
                    c=rubber if (x+y)%3==0 else ink
                if y==56:c=metal[12]
                if y>=59:c=rubber
            else:
                if y in (8,9):c=metal[11]
                if y<3:c=metal[14-y]
                if 36<=h<=42 and h==36+max(0,y-16)//3 and y<34:c=metal[3]
                if h>=42 and y==33:c=metal[3]
                if h>=42 and 14<=y<=32:c=metal[3 if y<17 else 8]
                lens=tail_lens(h,y)
                if lens is not None:c=lens
                if 86<=x<98 and 5<=y<=8:c=(0x05df,0x0815,0xf105,ice)[(x-86)//3]
                if 41<=y<=43 and 5<h<23:c=red
                if y>=56-abs(h-25)//5:c=rubber
                if 46<y<52 and h>35:c=metal[8]
                d=min((h-19)**2,(h-30)**2)+(y-56)**2
                if d<=26:c=ink if d<14 else silver
            if face!=1:
                if (x-63)**2+(y-(4 if face==2 else 9))**2<=10:c=ice if (x<64)==(y<5) else metal[5]
                v=y-(29 if face==2 else 19)
                if 45<=x<83 and 0<=v<10:
                    u=x-50
                    c=0x0419 if x<49 else ice
                    if 0<=u<28 and u%4<3 and 2<=v<7 and plate[u//4]&(0x4000>>((v-2)*3+u%4)):c=ink
            yield c


def sedan(face):
    """WMB 60E panels. Local coordinates in 64 by 32 texels."""
    metal = ramp("242a32", "dfe8ef")
    ink, rubber, chrome, ice = map(rgb, ("080d16","1a2130","98b5d7","ecffff"))
    if face in (1,2,3):
        yield from coachwork(face)
        return
    for y in range(32):
        for x in range(64):
            h=min(x,63-x)
            c=metal[max(0,13-y//3)]
            if face==0:
                c=metal[10+h//7 if h<23 else 12-(y//12)]
                if h in (5+y//8,6+y//8,16+y//5): c=metal[15 if h==6+y//8 else 8]
                if h==2: c=metal[4]
                if y==31: c=metal[6]
            elif face==5:
                dx,dy=(x-31.5)*.5,y-15.5
                d=math.hypot(dx,dy)
                spoke=math.cos(5*math.atan2(dy,dx))
                c=0 if d>=16 else rubber if d>13 else ice if d>12 else metal[3]
                if 3<d<=12:
                    if dx>6 and abs(dy)<5:c=metal[4]
                    if .23<spoke<.90:c=metal[15 if spoke>.52 else 10]
                if d<=3:c=chrome if d>1.5 else ink
            elif face==6:
                # Side window, rear quarter kick, seats, belts and helmet.
                c=metal[4] if y<8 else ink
                if y<6:c=metal[7]
                if 7<y<30 and (9<x<23 or 34<x<48):c=metal[6-(y//6)]
                if 18<=y<30 and x>50:c=metal[4]
                if abs(x-45)<8 and 18<y<29:c=0x1252
                if (x-45)**2+(y-13)**2<38:c=ink if y<12 or x<42 else 0xc451
                if 46<x<61 and abs(y-21-(x-46)//4)<2:c=0xc451
                if x in (58,59) and 18<y<=28:c=ink
                if (x-17)**2+(y-15)**2<35:c=metal[5]
                if x<8 and y>10+(x*2):c=metal[11]
                if x in (12,13,28,29,30,31,62) or y<2 or y>29:c=ink
            else:
                c=ink if h<4 else metal[4-y//8]
                if abs(x-y*2)<2 or abs(63-x-y*2)<2: c=metal[5]
                if 8<y<29 and abs(h-17)<7: c=rubber
                if (h-17)**2+(y-15)**2<42: c=ink if 14<=y<=16 else chrome
                if y>25: c=ink
                if y<2 or h<2:c=rubber
                if y==3 and 25<h:c=0xc084
            yield c



def trackside(pack):
    """Place props and decking outside the two road mips on page one."""
    props = [
        # Brush, boulders, log stack, chalet
        "00000900 00a00990 0a909c90 079ac790 97797796 06767669 06655660 00545500",
        "00000000 00000000 00ee1000 0e111300 11113330 01133313 03333133 00333330",
        "00000000 03ee3ee3 03f13f13 03333333 3ee3ee33 3f13f1ee 333333f1 33333333",
        "000ee000 00eeee00 0ee11ee0 ee1111ee 33133133 3ff33ff3 3ff33ff3 33344333",
        # Left and right chevrons, racing sponsor, roadside post
        "eeeeeeee eeee22ee eee22eee ee22eeee eee22eee eeee22ee 00033000 00033000",
        "eeeeeeee ee22eeee eee22eee eeee22ee eee22eee ee22eeee 00033000 00033000",
        "eeeeeeee ee22e33e e22e33ee 22e33eee eeeeeeee 03000030 03000030 03000030",
        "000ee000 000ee000 00022000 00022000 000ee000 000ee000 000ee000 00044000"]
    def stamp(x0, y0, pattern):
        for j, c in enumerate(pattern.replace(' ', '')):
            x, y = x0+j%8, y0+j//8
            assert 0 <= x < 32 and 0 <= y < 32 and (y >= 16 or x >= 24 or (x >= 16 and y >= 8))
            pack[256+y*8+x//4] |= int(c,16) << (4*(x%4))

    for i, pattern in enumerate(props):
        stamp(i%4*8, 16+i//4*8, pattern)
    # The 16x16 and 8x8 road mips leave an L-shaped region. Use the tall
    # strip for two marshals and the last square for eight timber boards.
    stamp(24, 0, "0ff00000 033000ee 01100033 00200111 02220131 22223113 0eee0110 02220110 "
                 "02220110 03330330 03030330 03030330 03030330 03030330 03030303 03330303")
    stamp(16, 8, "995aaaa6 65666697 77778886 9a89aab9 55856667 88879987 66755665 9999a8a8")


def thicket(course):
    """Two 16x32 silhouettes share one page. Leave clear gaps between boughs."""
    rng = Random(601 + course)
    cells = [0]*1024
    for tree in range(2):
        trunk = 7 + tree*16
        for y in range(3, 32):
            cells[y*32+trunk] = 3
            if y > 24:
                cells[y*32+trunk+1] = 1
        if course == 1:
            # Scrub oak and cypress on the shoulder of Copper Pass.
            for x, y, rx, ry in ([(0, 10, 4, 9), (-3, 14, 4, 7), (3, 13, 4, 7),
                                   (0, 19, 5, 5)] if tree == 0 else [(0, 13, 3, 13)]):
                for v in range(-ry, ry+1):
                    for u in range(-rx, rx+1):
                        if (u/rx)**2+(v/ry)**2 < rng.uniform(.72, 1.15):
                            tone = 8 - (u*2//rx + v*2//ry) + rng.randrange(-1, 2)
                            cells[(y+v)*32+trunk+x+u] = min(13, max(4, tone))
        else:
            for tier, tip in enumerate(range(0, 25, 4 if tree else 5)):
                width = min(7, 1 + tier + (not tree))
                for u in range(-width, width+1):
                    start = tip + abs(u)*4//width + rng.randrange(2)
                    end = min(29, start + max(1, 5 - 4*abs(u)//width + rng.randrange(2)))
                    for y in range(start, end):
                        light = (u <= 0)*2 + rng.randrange(2)
                        tone = 5 + light + 2*(y == start) - (y == end-1)
                        if course == 2 and y-start < 2:
                            tone = 10 + light - (y-start)
                        cells[y*32+trunk+u] = tone
    return [sum(c<<(k*4) for k,c in enumerate(cells[i:i+4])) for i in range(0,1024,4)]


def alpine_sky(winter):
    """Wrap a layered alpine skyline at the 512-column yaw seam."""
    rng = Random(103 + winter)
    palette = ("000000 fff6ec d6e9e9 a8ced3 8bb7bc 799ea6 628b94 467575 "
               "65917b 4c7865 376050 264a41 203939 537938 709746 415e32")
    if winter:
        palette = ("000000 ffe2d7 ecbccd a68da9 827aa1 686693 51517b 414568 "
                   "787399 575980 41426a 32365c 22274b 8b99c1 a7b6dc 7684ae")
    art = [[0]*512 for _ in range(56)]

    def line(x, y, length, tone):
        if 0 <= y < 56:
            for i in range(length):
                art[y][(x+i)%512] = tone

    # Low, wind-stretched clouds. Leave the sun and moon visible.
    for cx, y in [(15, 16), (90, 9), (168, 19), (311, 12), (405, 20), (467, 7)]:
        for i in range(14):
            dx = rng.randrange(-33, 34)
            offset = abs(dx)//10 - rng.randrange(3)
            line(cx+dx, y+offset, rng.randrange(6, 20), 2 if offset <= 0 else 3)
    # A distant blue ridge with an uneven snowline and broken rock faces.
    for x in range(512):
        a = math.tau*x/512
        top = int(15 + (0 if winter else 6) + 10*abs(math.sin(4*a+.2))
                  + 5*math.sin(9*a) + 2*math.cos(26*a) + rng.random()*2)
        for y in range(top, 56):
            ridge = math.sin((x+y*.6)*math.tau/32) + .4*math.cos((x-y)*math.tau/8)
            lit = ridge > 0
            cap = (23 if winter else 19) + 3*math.sin(13*a) + rng.random()*2
            color = (1 if lit else 3) if y < cap else (4 if lit else 6)
            if y >= cap and abs(ridge) < .24:
                color += 1
            if y > 32 + 3*math.sin(5*a) + math.cos(11*a):
                color = 8 if y < 35 else 9
            art[y][x] = color
    # Foreground silhouette moves faster than the distant ridge.
    for x in range(512):
        top = 43 + int(3*math.sin(x*math.tau/128) + 2*math.sin(x*math.tau/64))
        for y in range(top, 56):
            art[y][x] = 10 if y < 50 else 13 + rng.randrange(3)
    for i in range(300):
        x = rng.randrange(512)
        base = rng.randrange(46, 53)
        height = rng.randrange(4, 11)
        for j in range(height):
            w = j//4
            line(x-w, base-height+j, 2*w+1, 11 + i%2)
            if w:
                line(x-w, base-height+j, w, 9+i%3)
    return [rgb(c) for c in palette.split()] + [
        sum(row[x+i] << (4*i) for i in range(4)) for row in art for x in range(0,512,4)]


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
             "static const uint16_t road_art[3][1152]={"]
    for course in range(3):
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
    lines.append("static const uint16_t panorama[3][7184]={")
    for course in range(3):
        data = skyline(course)
        assert len(data) == 7184
        record(f"sky{course}",struct.pack("<7184H",*data),width=512,height=56,colors=16)
        lines.append("    {")
        for i in range(0,len(data),16):
            lines.append("        "+",".join(f"0x{x:04x}" for x in data[i:i+16])+",")
        lines.append("    },")
    lines.append("};")
    lines.append("static const uint16_t verge[3][256]={")
    for course in range(3):
        data=compile_pack(course,args.tiles)[768:1024]
        data=[(w>>8)|(w&255)<<8 for w in reversed(data)]
        record(f"verge{course}",struct.pack("<256H",*data),width=32,height=32)
        lines.append("    {")
        for i in range(0,256,16):
            lines.append("        "+",".join(f"0x{x:04x}" for x in data[i:i+16])+",")
        lines.append("    },")
    lines.append("};")
    lines.append("static const uint16_t paintwork[15][2048]={")
    for idx in range(15):
        data=list(body(idx//4,idx%4) if idx<12 else body(0,idx-8))
        record(f"paint{idx}",struct.pack("<2048H",*data),width=64,height=32)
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
    lines.append("static const int8_t signs[3][74]={")
    for course,bends in enumerate(([120,-360,700,-900,1120,-1260],
                                   [-80,260,-500,620,-840,1080,-1240],
                                   [120,-300,480,-640,840,-1020,1160,-1300])):
        stations = [0]*74
        for bend in bends:
            j=abs(bend)//20
            for i in range(j-1,j+2):
                stations[i]=1 if bend>0 else -1
        record(f"sectors{course}", struct.pack("<74b",*stations),length_m=20)
        lines.append("    {"+",".join(map(str,stations))+"},")
    lines.append("};")
    from gpu_routes import bake
    bake(lines)
    lines.append('#ifdef GPU_RALLY')
    lines.append("static const uint16_t sedan_skin[4][2048]={")
    for face in (0,4,5,6):
        lines.append('{'+','.join(map(str,sedan(face)))+'},')
    lines.append("};")
    lines.append("static const uint16_t coach[3][8192]={")
    for face in range(1,4):
        lines.append('{'+','.join(map(str,sedan(face)))+'},')
    lines.append("};")
    lines.append("static const uint16_t rally_art[3][1152]={")
    for course, tones in enumerate((
        '37251c 895837 56361f a7764a 674526 c39666 937150 e3bc8c 24341f 697e37 304623 879a3b 364128 8f9237 47331e 938050',
        '191822 41414d 282732 62606b 3f3d47 807782 4f5362 afa699 6b392a d8945b 944728 f4b572 68362a e58046 804131 ffaa53',
        '344367 92add5 5e7293 b1c6ed 859eca e9efff adc1ec ffffff 58648b c5d1f6 7784b2 f3f6ff 626794 eeeeff 65638c d2dcec')):
        pack=compile_pack(1 if course==1 else 2,args.tiles,course)[:1024]
        trackside(pack)
        pack[768:]=thicket(course)
        colors=tones.split()
        for i in range(0,16,2):
            pack.extend(ramp(colors[i],colors[i+1]))
        foliage=("081e26 90ae4a","281823 c5a152","060f30 e0f1ff")[course].split()
        for level in (6,7):
            pal=ramp(*foliage)
            pal[1:4]=[rgb(v) for v in ("9f745b","ff440b","48312a")]
            pal[14:]=[rgb("f6f7ff"),rgb("ffdc6b")]
            if level==7:
                haze=bytes.fromhex(("b2b68b","e7a37e","b6bada")[course])
                pal=[rgb(bytes((v+2*q)//3 for v,q in zip(haze,((c>>8)&248,(c>>3)&252,(c<<3)&248))).hex()) for c in pal]
            pack[1024+16*level:1040+16*level]=pal
        record(f"rally{course}", struct.pack("<1152H", *pack), pages=4, width=32, height=32, ramps=8)
        lines.append('{'+','.join(map(str,pack))+'},')
    lines.append('};')
    for name in ("pine_sky", "copper_sky", "winter_sky"):
        # Keep the rally horizon independent of the legacy three-course
        # panorama array so linking Copper Pass does not retain unused art.
        sky = skyline(1) if name == "copper_sky" else alpine_sky(name == "winter_sky")
        record(name, struct.pack("<7184H", *sky), width=512, height=56, colors=16)
        lines.append('static const uint16_t '+name+'[]={'+','.join(map(str,sky))+'};')
    lines.append('#endif')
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
