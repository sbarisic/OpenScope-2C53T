#!/usr/bin/env python3
"""Dedicated 2C53T guest installer. 'prepare' and 'inspect' run entirely offline."""
import argparse
import hashlib
from pathlib import Path
import os
import re
import struct
import subprocess
import sys
import time
import zlib

import cdc_flash as cdc
import doom_wad
import test_ramfunc_isolated as ram

GAME, STATE, END = 0x340000, 0xc00000, 0xca0000
SECTOR = 4096
SLOTS = {'a':0xd00000, 'b':0xe00000}
SIGNATURE = b'OpenScope Doom E1'
CRC = zlib.crc32


def require(cond, msg):
    if not cond:
        raise ValueError(msg)


def geometry(image):
    require(len(image)==1<<24, 'incomplete 16 MiB flash dump')
    vol=image[0x200000:]
    require(vol[11:24]==bytes.fromhex('0010010100020002000ef80200') and
            vol[510:512]==b'\x55\xaa','unsupported volume geometry')
    fat=vol[4096:12288]
    require(fat==vol[12288:20480],'different FAT copies, inspect recovery journal')
    def link(i):
        return (int.from_bytes(fat[i*3//2:i*3//2+2],'little')>>((i&1)*4))&4095
    first=GAME//SECTOR-519
    stop=END//SECTOR-519
    reserved=range(first,stop)
    root=vol[5*SECTOR:9*SECTOR]
    container=False
    seen=set()
    def scan(directory, top=False):
        nonlocal container
        for offset in range(0,len(directory),32):
            item=directory[offset:offset+32]
            if not item[0]:
                break
            if (item[0]==229 or item==b'\xff'*32 or item[11]&8 or
                    item[:11] in (b'.          ',b'..         ')):
                continue
            start,size=struct.unpack_from('<HI',item,26)
            ours=top and item[:11]==b'SCOPEE1 DAT'
            if ours:
                require(not container and start==first and size==END-GAME and
                        item[11]==0x27 and SECTOR<=offset<2*SECTOR,'unexpected game entry')
                container=True
            if not start and not size:
                continue
            chain=[]
            while start<4088:
                require(2<=start<0xd00-519 and start not in seen,'cross-linked or reserved cluster')
                require((start in reserved)==ours, 'existing file overlaps game storage')
                seen.add(start)
                chain.append(start)
                start=link(start)
            require(len(chain)*SECTOR>=size,'truncated chain')
            if ours:
                require(chain==list(reserved), 'fragmented game storage')
            if item[11]&16:
                scan(b''.join(vol[(i+7)*SECTOR:(i+8)*SECTOR] for i in chain))
    scan(root,True)
    require(not any(link(i) for i in range(0xd00-519,0xf00-519)),
            'firmware slot overlaps allocated clusters')
    if not container:
        require(not any(link(i) for i in reserved),'allocated game clusters')
        require(image.count(b'\xff',GAME,END)==END-GAME,'game storage is not erased')
    return container


def validate_binary(data):
    errors=cdc.image_errors(data)
    require(not errors,' '.join(errors))
    require(cdc.image_build(data),'missing or ambiguous build stamp')
    if SIGNATURE in data:
        require(len(data)<=0x79000, 'game overlaps level cache')
    report=ram.check_raw_bin(data)
    require(not report.violations,str(report.violations))
    if not report.walked and os.name=='nt':
        # The installation PC can use the same cross tools as its WSL build.
        home=subprocess.check_output(['wsl.exe','-e','printenv','HOME'],text=True).strip()
        env=f'PATH={home}/.cache/fnirsi-2c53t-gcc13/usr/bin:/usr/bin:/bin'
        tool=['wsl.exe','--cd',str(Path(__file__).parent.resolve()),'-e','env',env]
        subprocess.run(tool+['which','arm-none-eabi-objdump'],check=True)
        check=('import sys,test_ramfunc_isolated as t; '
               'r=t.check_raw_bin(sys.stdin.buffer.read()); '
               'sys.exit(int(bool(r.violations) or not r.walked))')
        subprocess.run(tool+['python3','-c',check],
                       input=data,check=True)
    else:
        require(report.walked,'put arm-none-eabi-objdump on PATH for full installer check')


def slot_image(snapshot,slot):
    start=SLOTS[slot]
    magic,n,crc=struct.unpack_from('<4sII',snapshot,start)
    require(magic==b'FWC1' and 8192<=n<=cdc.SLOT_MAX,'invalid slot '+slot)
    data=snapshot[start+4096:start+4096+n]
    require(CRC(data)==crc,'bad slot CRC '+slot)
    return data


def identify(snapshot,running):
    slots={}
    for s in SLOTS:
        try:
            slots[s]=slot_image(snapshot,s)
        except ValueError:
            continue
    selected=[s for s,d in slots.items() if cdc.image_build(d)==running]
    require(running and len(selected)==1,'running build must match exactly one intact cache')
    current=selected[0]
    validate_binary(slots[current])
    return current,slots


def line(port,command,pattern=b'OK',seconds=4):
    port.write(command.encode('ascii')+b'\r')
    deadline=time.monotonic()+seconds
    reply=b''
    while time.monotonic()<deadline:
        reply+=port.read_until(b'\n')
        for row in reply.split(b'\n')[:-1]:
            if row.startswith(b'ERR'):
                raise ValueError(command+' refused')
            if row.startswith(pattern):
                return row.strip()
        require(len(reply)<8192,'unexpected response size')
    raise TimeoutError('no reply to '+command)


def dump(port,start,n):
    out=bytearray()
    for a in range(start,start+n,SECTOR):
        length=min(SECTOR,start+n-a)
        header=line(port,f'flash dump {a} {length}',b'FLASHDUMP ')
        require(header==f'FLASHDUMP {length}'.encode(),'unexpected flash header')
        packet=port.read(length)
        require(len(packet)==length,f'short flash read at {a:#x}, {len(packet)}/{length}')
        out.extend(packet)
    return bytes(out)


def connect(serial):
    matches=cdc.stream_ports(serial)
    require(len(matches)==1,'expected exactly one matching USB scope')
    name=matches[0]
    reply=cdc.query_version(name)
    stamp=cdc.parse_build(reply)
    require(stamp,'no build response, leave streaming or CAN first')
    print(name,serial,stamp)
    return name,stamp,SIGNATURE in reply


def maintenance(port):
    line(port,'maint',b'READY')
    time.sleep(.15)


def backup(port,serial,*,incremental=False,package=None):
    root=Path.home()/'OpenScope-backups'/serial
    root.mkdir(exist_ok=True,parents=True)
    # A previous dump is only a cache. Check the live CRC of every chunk
    # and fetch every changed chunk (including the new firmware slot).
    candidates=sorted(root.glob('*.bin'),key=lambda f:f.stat().st_mtime,reverse=True)
    data=None
    if incremental and candidates:
        ref=candidates[0].read_bytes()
        if len(ref)==1<<24 and hashlib.sha256(ref).hexdigest()==candidates[0].stem:
            data=bytearray(ref)
            for a in range(0,len(data),0x40000):
                reply=line(port,f'checksum {a} 262144',b'CRC ',15)
                # A header followed by its own CRC can have the same residual
                # across revisions. Fetch it and all mutable game state fresh.
                refresh = a==GAME or STATE<=a<END or a in SLOTS.values()
                if refresh or reply!=f'CRC {CRC(ref[a:a+0x40000]):08X}'.encode():
                    # A different packing can share whole aligned sectors.
                    # Validate each candidate against a fresh *device* CRC.
                    off=a-GAME
                    if not refresh and package and 0<off<=len(package)-0x40000:
                        candidate=package[off:off+0x40000]
                        if reply==f'CRC {CRC(candidate):08X}'.encode():
                            data[a:a+0x40000]=candidate
                            continue
                    data[a:a+0x40000]=dump(port,a,0x40000)
                    require(reply==f'CRC {CRC(data[a:a+0x40000]):08X}'.encode(),
                            f'flash changed during backup at {a:#x}')
            data=bytes(data)
    if data is None:
        data=dump(port,0,1<<24)
    digest=hashlib.sha256(data).hexdigest()
    filename=root/(digest+'.bin')
    if not filename.exists():
        with filename.open('xb') as f:
            f.write(data)
            f.flush()
            os.fsync(f.fileno())
    require(filename.read_bytes()==data,'backup verification failed')
    print('Verified local backup',filename)
    return data


def switch(serial,name,to,expected):
    with cdc.open_port(name) as port:
        port.write(f'fwswap {to}\r'.encode())
        require(cdc.watch_apply(port,name,True)=='dropped',cdc.RECOVERY)
    back=cdc.wait_for_return(name,set(),serial)
    require(back,cdc.RECOVERY)
    # The game verifies the WAD before servicing USB in its frame loop.
    for _ in range(4):
        stamp=cdc.parse_build(cdc.query_version(back))
        if stamp:
            require(stamp==expected,cdc.RECOVERY)
            print('Running',stamp,'on',back)
            return
    raise TimeoutError(cdc.RECOVERY)


def read_slots(port):
    """Read both manifests and just the cached application bytes."""
    snap=bytearray(1<<24)
    for slot,start in SLOTS.items():
        header=dump(port,start,SECTOR)
        magic,n=struct.unpack_from('<4sI',header)
        require(magic==b'FWC1' and 8192<=n<=cdc.SLOT_MAX,'invalid slot '+slot)
        snap[start:start+SECTOR]=header
        # A partial sector ending on a full 64-byte CDC packet may stay
        # buffered on Windows. Read complete sectors and CRC only the image.
        aligned=(n+SECTOR-1)//SECTOR*SECTOR
        snap[start+SECTOR:start+SECTOR+n]=dump(port,start+SECTOR,aligned)[:n]
        slot_image(snap,slot)
    return snap


def check_range(port,start,expected):
    # The guest computes the CRC over fresh SPI reads, independently of
    # transfer acknowledgements. Bound individual reads and watchdog work.
    for off in range(0,len(expected),1024*1024):
        chunk=expected[off:off+1024*1024]
        result=line(port,f'checksum {start+off} {len(chunk)}',b'CRC ',15)
        require(result==f'CRC {CRC(chunk):08X}'.encode(),f'readback at {start+off:#x} failed')


def send(port,data):
    crc=CRC(data)
    line(port,'alloc',seconds=45)
    line(port,f'begin {len(data)} {crc:08x}')
    for offset in range(0,len(data),SECTOR):
        block=data[offset:offset+SECTOR]
        line(port,f'block {offset} {len(block)} {CRC(block):08x}',b'DATA')
        port.write(block)
        require(port.read_until(b'\n').strip()==b'OK',f'block failed at {offset}, restart upload')
        if not offset%(512*1024):
            print('Transferred', offset+len(block), 'of', len(data),flush=True)
    check_range(port,GAME,data)
    line(port,'commit')
    require(line(port,'verify',b'FILE ',45)==f'FILE {len(data)} {crc:08X}'.encode(),
            'device verification failed')


def install_files(port,snap,wad,fallback):
    slot=SLOTS[fallback]
    check_range(port,slot,snap[slot:slot+0x100000])
    check_range(port,0,snap[:0xd00000])
    check_range(port,0xf00000,snap[0xf00000:])
    send(port,wad)
    meta=dump(port,0x200000,9*SECTOR)
    after=snap[:0x200000]+meta+snap[0x209000:]
    require(geometry(after),'game file missing')
    for start,end in ((0,0x201000),(0x202000,0x203000),(0x204000,0x206000),
                      (0x207000,GAME),(END,0xd00000),(slot,slot+0x100000),(0xf00000,len(snap))):
        check_range(port,start,snap[start:end])
    port.write(b'restart\r')


HEADER = 0xc85000


def committed(snapshot):
    magic,size,crc,check=struct.unpack_from('<4sIII',snapshot,HEADER)
    if magic!=b'ODM1' or CRC(snapshot[HEADER:HEADER+12])!=check:
        return None
    require(12<=size<=STATE-GAME,'file outside game allocation')
    data=snapshot[GAME:GAME+size]
    require(CRC(data)==crc,'committed game CRC mismatch')
    return data


def migrate(port, serial, stamp, target, original):
    """Replace only the physical representation of the same prepared game."""
    from doom_pack_game import unpack
    def logical(data):
        if data.startswith(b'DLK2'):
            return unpack(data)
        doom_wad.verify(data)
        return data
    require(32<=len(target)<=STATE-GAME,'invalid replacement length')
    canonical=logical(target)
    require(line(port,'link',b'link=').startswith(b'link=2 '),'requires link firmware')
    maintenance(port)
    live=backup(port,serial,incremental=True,package=target)
    current,slots=identify(live,stamp)
    require(geometry(live) and current=='a' and 'b' in slots and
            SIGNATURE not in slots['b'],'need game in A and OpenScope in B')
    validate_binary(slots['b'])
    old=committed(live)
    if old is None:
        require(original is not None,'use --resume-from with the verified pre-migration backup')
        saved=original.read_bytes()
        require(original.parent.name==serial and original.stem==hashlib.sha256(saved).hexdigest()
                and geometry(saved) and saved[STATE:HEADER]==live[STATE:HEADER]
                and saved[HEADER+SECTOR:END]==live[HEADER+SECTOR:END]
                and slot_image(saved,'b')==slots['b'],'backup identity or protected data mismatch')
        source=committed(saved)
    else:
        source=old
    require(source is not None and logical(source)==canonical,
            'replacement would change logical IWAD or save identity')
    crc=CRC(target)
    if old!=target:
        line(port,f'replace {CRC(old) if old else 0:08x} {len(target)} {crc:08x}')
        for offset in range(0,len(target),SECTOR):
            data=target[offset:offset+SECTOR]
            match=live[GAME+offset:GAME+offset+len(data)]==data
            cmd=f'{offset} {len(data)} {CRC(data):08x}'
            if match:
                line(port,'reuse '+cmd)
            else:
                line(port,'block '+cmd,b'DATA')
                require(port.write(data)==len(data),'short write')
                require(port.read_until(b'\n').strip()==b'OK',f'block failed at {offset}')
            if offset%(512*1024)==0:
                print(offset+len(data),'of',len(target),flush=True)
        check_range(port,GAME,target)
        line(port,'commit',seconds=45)
    require(line(port,'verify',b'FILE ',45)==f'FILE {len(target)} {crc:08X}'.encode(),
            'replacement verification failed')
    end=GAME+((len(target)+SECTOR-1)//SECTOR)*SECTOR
    for start,stop in [(0,GAME),(end,HEADER),(HEADER+SECTOR,len(live))]:
        check_range(port,start,live[start:stop])
    print('Verified game and protected flash ranges')
    port.write(b'restart\r')


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    sub=parser.add_subparsers(dest='operation',required=True)
    p=sub.add_parser('prepare')
    p.add_argument('source',type=Path)
    p.add_argument('output',type=Path)
    p=sub.add_parser('inspect')
    p.add_argument('backup',type=Path)
    for op in ('status','install','verify','switch','recover','benchmark','restart','panel','gpu','migrate'):
        p=sub.add_parser(op)
        p.add_argument('--serial',required=True,type=str.upper)
        if op=='gpu':
            p.add_argument('--link',action='store_true',help='include v2 link counters')
            p.add_argument('--mode',choices=['cpu','check','auto'],default='auto')
            p.add_argument('--detail',choices=['high','low'],default='high')
            p.add_argument('--route',choices=['busy','quiet'],default='busy')
            p.add_argument('--music',action='store_true')
            p.add_argument('--mixstat',action='store_true',help='include mixer counters on audio builds')
            p.add_argument('--status',action='store_true')
        if op=='migrate':
            p.add_argument('package',type=Path)
            p.add_argument('--resume-from',type=Path)
        if op=='switch':
            p.add_argument('target',choices=['doom','openscope'])
        if op=='recover':
            p.add_argument('original',type=Path)
        if op=='install':
            p.add_argument('--image',type=Path,required=True)
            p.add_argument('--wad',type=Path,required=True,help='converted Episode 1 file from prepare')
        if op in ('install','switch'):
            p.add_argument('--dry-run',action='store_true')
    args=parser.parse_args()
    op=args.operation
    if op=='prepare':
        prepared=doom_wad.convert(args.source.read_bytes())
        with args.output.open('xb') as f:
            f.write(prepared)
        print(len(prepared),hashlib.sha256(prepared).hexdigest())
        return
    if op=='inspect':
        print('Allocated' if geometry(args.backup.read_bytes()) else 'Free',hex(GAME),hex(END))
        return
    require(re.fullmatch('[A-F0-9]{12}',args.serial),'expected 12-digit USB serial')
    if op=='install':
        wad=args.wad.read_bytes()
        doom_wad.verify(wad)
        image=args.image.read_bytes()
        require(SIGNATURE in image,'expected dedicated game guest')
        validate_binary(image)
    name,stamp,game=connect(args.serial)
    with cdc.open_port(name) as port:
        port.timeout=3 if op in ('install','switch','recover') else 1
        if op=='migrate':
            require(game,'start on link guest')
            port.timeout=3
            migrate(port,args.serial,stamp,args.package.read_bytes(),args.resume_from)
            return
        if op=='status':
            print(line(port,'fwstat',b'cache:').decode())
            if game:
                print(line(port,'stats',b'ticks=').decode())
            return
        if op=='panel':
            require(game,'requires game firmware with panel readback')
            for _ in range(5):
                print(line(port,'panel',b'panel ').decode())
                time.sleep(.052)
            return
        if op=='gpu':
            require(game,'start on the GPU game title')
            def query(command, prefix):
                # Rebuilding the level cache can temporarily pause the shell.
                reply=line(port,command,prefix,14 if command=='benchstat' else 4).decode()
                print(reply,flush=True)
                return dict(pair.split('=') for pair in reply.split())
            initial=query('gpu',b'gpu=')
            if args.status:
                query('perf',b'dma=')
                return
            require(args.mode!='check' or initial['gpu']=='1','hardware unavailable')
            require(query('benchstat',b'bench=')['title']=='1','start at title')
            try:
                query('gpu '+args.mode,b'gpu=')
                low=int(args.detail=='low')
                line(port,f'route {low} {int(args.music)} {int(args.route=="quiet")}')
                deadline=time.monotonic()+42
                time.sleep(6)
                while time.monotonic()<deadline:
                    v=query('benchstat',b'bench=')
                    if v['bench']=='0' and v['title']=='1':
                        break
                    time.sleep(1)
                else:
                    raise TimeoutError('incomplete GPU benchmark')
                stats=query('gpu',b'gpu=')
                query('perf',b'dma=')
                query('profile',b'other=')
                if args.mixstat:
                    query('mixstat',b'gain=')
                    query('stats',b'ticks=')
                if args.link:
                    query('link',b'link=')
                require(int(v['ticks'])>=245 and int(v['ms'])>0 and int(v['frames'])>0
                        and int(v['low'])==low and int(v['sfx'])==15
                        and int(v['music'])==15*args.music, 'incomplete or mismatched run')
                if args.mode=='check':
                    require(stats['err']=='0' and all(int(stats[k]) for k in ('flat','wall','post')),
                            'forced validation did not complete all draw types')
                fps=1000*int(v['frames'])/int(v['ms'])
                rate=1000*(int(v['ticks'])-int(v['start']))/int(v['ms'])
                print(args.mode,args.route,args.detail,f'{fps:.2f} FPS, {rate:.2f} tics/s')
            finally:
                line(port,'gpu auto',b'gpu=')
            return
        if op=='benchmark':
            require(game,'start on the game title')
            for detail in ('high','low'):
                line(port,'bench '+detail)
                time.sleep(8)
                for _ in range(12):
                    report=line(port,'benchstat',b'bench=',8).decode()
                    if report.startswith('bench=0 ') and 'title=1' in report:
                        break
                    time.sleep(1)
                else:
                    raise TimeoutError('benchmark has not returned to title')
                values=dict(pair.split('=') for pair in report.split())
                require(int(values['ticks'])>=245 and int(values['ms'])>0 and
                        int(values['low'])==int(detail=='low'),'interrupted benchmark')
                fps=1000*int(values['frames'])/int(values['ms'])
                print(detail,f'{fps:.2f} FPS',report,flush=True)
            return
        if op=='restart':
            require(game,'requires game firmware')
            maintenance(port)
            port.write(b'restart\r')
            return
        if op=='switch':
            require(game!=(args.target=='doom'),'target already active')
        if game:
            if args.operation=='switch' and args.dry_run:
                print('Checking both cached images pauses play. Reset to resume.')
            maintenance(port)
        if op=='verify':
            require(game,'switch to the game guest first')
            print(line(port,'verify',b'FILE ',45).decode())
            return
        if op=='recover':
            require(game,'requires game maintenance mode')
            old=args.original.read_bytes()
            require(not geometry(old) and args.original.parent.name==args.serial and
                    args.original.stem==hashlib.sha256(old).hexdigest(),'mismatched backup')
            live=backup(port,args.serial)
            require(old[:0x201000]==live[:0x201000] and old[0x207000:GAME]==live[0x207000:GAME]
                    and old[END:0xd00000]==live[END:0xd00000] and old[0xf00000:]==live[0xf00000:],
                    'unrelated changes, refusing metadata recovery')
            original=b''.join(old[a:a+4096] for a in (0x203000,0x201000,0x206000))
            require(live[0xc80000:0xc83000]==original,'wrong transaction')
            line(port,f'repair {CRC(original):08x}')
            require(geometry(backup(port,args.serial)),'repair failed')
            return
        if op=='switch':
            snap=read_slots(port)
        else:
            snap=backup(port,args.serial)
            present=geometry(snap)
            print('Game area',hex(GAME),hex(END),'allocated',present)
        current,slots=identify(snap,stamp)
        other='b' if current=='a' else 'a'
        print('Running',current,'other',other)
        if op=='switch':
            require(other in slots and (SIGNATURE in slots[other])==(args.target=='doom')
                    and game!=(args.target=='doom'),'target already active or missing')
            validate_binary(slots[other])
        else:
            require(not present or snap[0xc85000:0xc85004]!=b'ODM1',
                    'committed game file exists, use switch instead')
            if game:
                require(slots[current]==image and other in slots and SIGNATURE not in slots[other],
                        'resume requires identical image and OpenScope fallback')
                validate_binary(slots[other])
            else:
                print('Will retain OpenScope in',current,'and replace',other,cdc.image_build(image))
            print('Install',len(wad),'bytes, CRC',hex(CRC(wad)))
        if args.dry_run:
            return
    if op=='switch':
        switch(args.serial,name,other,cdc.image_build(slots[other]))
        return
    fallback=other if game else current
    if not game:
        require(not cdc.run([str(args.image),'--slot',other,'--stream-serial',args.serial]),cdc.RECOVERY)
    name,stamp,game=connect(args.serial)
    require(game and stamp==cdc.image_build(image),'unexpected firmware')
    with cdc.open_port(name) as port:
        port.timeout=2
        maintenance(port)
        install_files(port,snap,wad,fallback)
    print('WAD and protected ranges verified. Check cold battery boot.')


if __name__=='__main__':
    try:
        main()
    except (ValueError,OSError,subprocess.CalledProcessError) as exc:
        sys.exit(str(exc))
