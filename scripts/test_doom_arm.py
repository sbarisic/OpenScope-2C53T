"""Run the linked guest against a local, converted WAD. No physical I/O."""
import sys
import hashlib
import os
import struct
from pathlib import Path


def exercise(image, wad, level, trace=None):
    from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS, UC_HOOK_CODE
    from unicorn.arm_const import (UC_CPU_ARM_CORTEX_M4, UC_ARM_REG_PC, UC_ARM_REG_SP,
        UC_ARM_REG_LR, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_C1_C0_2)
    from elftools.elf.elffile import ELFFile
    cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
    cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M4)
    cpu.reg_write(UC_ARM_REG_C1_C0_2, 0xf00000)
    for base, size in [(0x08000000, 0x100000), (0x20000000, 0x38000),
                       (0x40000000, 0x30000), (0x60000000, 0x30000),
                       (0xe0000000, 0x100000)]:
        cpu.mem_map(base,size)
    cpu.mem_write(0x08000000, b'\xff'*0x100000)
    with image.open('rb') as f:
        elf=ELFFile(f)
        syms={x.name:x['st_value'] & (~1 if x['st_info']['type']=='STT_FUNC' else -1)
              for x in elf.get_section_by_name('.symtab').iter_symbols()}
        for p in elf.iter_segments():
            if p['p_type']=='PT_LOAD' and p['p_filesz']:
                cpu.mem_write(p['p_vaddr'],p.data())
    r=cpu.reg_read
    w=cpu.reg_write
    pc,lr,sp=UC_ARM_REG_PC,UC_ARM_REG_LR,UC_ARM_REG_SP
    r0,r1,r2=UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2
    ret=0x08000100
    ticks=0
    peak=0
    def stub(name, code=b'\x00\x20\x70\x47'):
        if name in syms:
            cpu.mem_write(syms[name],code)
    def intercept(name, fn):
        a=syms[name]
        def do(uc,addr,size,ctx):
            result=fn(r(r0),r(r1),r(r2))
            if result is not None:
                w(r0,result)
                w(pc,r(lr))
        cpu.hook_add(UC_HOOK_CODE,do,begin=a,end=a)
    for name in ('watchdog_feed','lcd_clear','lcd_draw_string','lcd_set_window',
                 'lcd_fill_rect','lcd_draw_char','delay_ms','vTaskDelay','printf',
                 'pwm_audio_start','pwm_audio_stop','game_service','game_input',
                 'game_buttons','flash_unlock','flash_flag_clear','flash_lock'):
        if level!=-2 or name!='lcd_set_window':
            stub(name)
    spi=bytearray(b'\xff'*0xa0000)
    def save_write(a,d,n):
        assert 0xc00000<=a and a+n<=0xca0000
        spi[a-0xc00000:a-0xc00000+n]=cpu.mem_read(d,n)
        return 0
    def save_erase(a,*_):
        assert 0xc00000<=a<0xca0000 and not a%4096
        spi[a-0xc00000:a-0xc00000+4096]=b'\xff'*4096
        return 0
    # Optional deferred SPI2 peer. Leave old bytes in the alternating
    # column buffer until the engine explicitly fences the transfer.
    pending=None
    armed=False
    deferred=0
    direct=0
    if os.getenv('DOOM_TEST_PREFETCH'):
        assert wad[:4]==b'DLK2'
        base,pages=struct.unpack_from('<II',wad,12)
        tail=struct.unpack_from('<I',wad,32+base+4*pages)[0]
        assert wad[tail:tail+4]==b'RUN2'
        direct=0x340000+tail+20
        def arm(*_):
            nonlocal armed
            assert not armed and pending is None
            armed=True
            return 0
        def fence(*_):
            nonlocal pending,armed
            if pending:
                cpu.mem_write(*pending)
                pending=None
            armed=False
            return 1
        intercept('wad_prefetch',arm)
        intercept('wad_finish_column',fence)
    traffic=[]
    def read(a,d,n):
        nonlocal pending,deferred
        if traffic and 0x340000<=a<0xc00000:
            traffic[0]+=1
            traffic[1]+=n
        assert pending is None, 'SPI2 read overlaps a pending column'
        if armed and direct<=a<0xc00000 and 12<=n<=128:
            pending=(d,wad[a-0x340000:a-0x340000+n])
            deferred+=1
            return 0
        if 0xc00000<=a and a+n<=0xca0000:
            cpu.mem_write(d,bytes(spi[a-0xc00000:a-0xc00000+n]))
            return 0
        if 0x340000<=a and a+n<=0x340000+len(wad):
            cpu.mem_write(d,wad[a-0x340000:a-0x340000+n])
            return 0
        raise AssertionError(('read',hex(a),n))
    def erase(a,*_):
        assert 0x08080000<=a<0x080ff800 and not a%2048
        cpu.mem_write(a,b'\xff'*2048)
        return 3
    def prog(a,b,_):
        assert 0x08080000<=a<0x080ff800 and not a%4
        cpu.mem_write(a,struct.pack('<I',b))
        return 3
    def error(a,b,c):
        raise AssertionError((bytes(cpu.mem_read(a,80)).split(b'\0')[0],hex(b),hex(c),hex(r(lr))))
    def tick(*_):
        nonlocal ticks
        if advancing:
            ticks+=30
        return ticks
    advancing=False
    def count(a,n,_):
        nonlocal peak
        peak=max(peak,a+n)
    intercept('game_cache_guard',count)
    intercept('flash_fs_raw_read_bytes',read)
    intercept('flash_fs_raw_program',save_write)
    intercept('flash_fs_raw_sector_erase',save_erase)
    intercept('flash_sector_erase',erase)
    intercept('flash_word_program',prog)
    intercept('xTaskGetTickCount',tick)
    intercept('I_Error',error)
    intercept('game_fail',error)
    def call(name,*args,until=ret):
        w(sp,0x20037fe0)
        w(lr,ret|1)
        for reg,arg in zip((r0,r1,r2),args):
            w(reg,arg)
        if until!=ret:
            stop=cpu.hook_add(UC_HOOK_CODE,lambda cpu,*_:cpu.emu_stop(),begin=until,end=until)
            cpu.ctl_flush_tb()
        cpu.emu_start(syms[name]|1,until,timeout=30000000)
        if until!=ret:
            cpu.hook_del(stop)
            cpu.ctl_flush_tb()
        if r(pc)!=until:
            raise TimeoutError((name,hex(r(pc)),hex(r(lr))))
        return r(r0)
    if level==-4:
        # A deterministic nine-voice chord. Exercise all four waveforms,
        # additive and FM combinations, vibrato, feedback and release.
        call('OPL2_Reset',11025)
        def regwrite(a,v):
            call('OPL2_WriteRegister',a,v)
        regwrite(1,32)
        for ch,slot in enumerate((0,1,2,8,9,10,16,17,18)):
            for op in (slot,slot+3):
                regwrite(0x20+op,0x21+(op&3)+((ch&1)<<6))
                regwrite(0x40+op,(op*3)&31)
                regwrite(0x60+op,0xe5)
                regwrite(0x80+op,0x36)
                regwrite(0xe0+op,op&3)
            regwrite(0xc0+ch,(ch*5)&15)
            regwrite(0xa0+ch,36+ch*21)
            regwrite(0xb0+ch,0x31)
        samples=bytearray()
        for block in range(64):
            if block==40:
                for ch in range(9):
                    regwrite(0xb0+ch,0x11)
            call('OPL2_GenerateStream',0x40028000,64)
            samples.extend(cpu.mem_read(0x40028000,256))
        # Captured with the uncompressed 3072-entry table, GCC 13.
        digest=hashlib.sha256(samples).hexdigest()
        assert digest=='ac5578bd39d81964385f37d16baeee219504eec5bc62a2aaaf0742eff9878358',digest
        print('OPL2 4096',digest)
        return
    logical_size=len(wad)
    if wad[:4]==b'DLK2':
        import zlib
        from doom_pack_game import unpack
        logical_size=len(unpack(wad))
        intercept('game_crc',lambda seed,d,n: zlib.crc32(cpu.mem_read(d,n),seed))
        assert call('packed_open',len(wad),zlib.crc32(wad),0x40028000)
        assert struct.unpack_from('<I',cpu.mem_read(0x40028000,8))[0]==logical_size
    # The synthetic clock advances 30 ms per read during a wipe.
    # Do not let additional frame telemetry advance simulation time.
    if level>0:
        stub('game_video')
    # Optional independent SPI peer. Exercise the real compiled cache,
    # bounds, clipping, replay and scatter logic with deterministic ticks.
    peer=os.getenv('DOOM_TEST_PEER')
    if peer:
        from unicorn.arm_const import UC_ARM_REG_R3
        assert peer in ('gpu','drop','wire','bad-crc')
        textures=bytearray(4096)
        maps=bytearray(2048)
        out=0x40028000
        draws=0
        def submit(op,slot,p):
            nonlocal draws
            start=p
            step=r(UC_ARM_REG_R3)
            src,n=struct.unpack('<II',cpu.mem_read(r(sp),8))
            assert 0<n<=494
            if op in (0xd1,0xd2):
                mem=textures if op==0xd1 else maps
                assert slot+n<=len(mem)
                mem[slot:slot+n]=cpu.mem_read(src,n)
            else:
                assert op in (0xd3,0xd4)
                draws+=1
                result=bytearray()
                for _ in range(n):
                    offset=((p>>10)&63)*64+(p>>26) if op==0xd4 else (slot&4095)+(p>>25)
                    result.append(maps[(slot>>12)*256+textures[offset]])
                    p=(p+step)&0xffffffff
                cpu.mem_write(out,bytes(result))
            if trace:
                trace(op,slot,start,step,bytes(mem[slot:slot+n] if src else result))
            return 1
        if peer in ('wire','bad-crc'):
            from doom_link import WirePeer, crc
            crc_test=os.getenv('DOOM_TEST_CRC')
            if crc_test:
                # Only model the AT32 reset and whole-word data port.
                # Compare the real compiled probe and packet tail against
                # the independent, byte-at-a-time wire implementation.
                from unicorn import UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE
                assert crc_test in ('on','broken')
                words=bytearray()
                base=0x40023000
                def crc_write(uc,access,a,size,value,ctx):
                    assert size==4
                    if a==base+8 and value&1:
                        words.clear()
                    if a==base:
                        words.extend(value.to_bytes(4,'big'))
                def crc_read(uc,access,a,size,value,ctx):
                    assert size==4
                    value=crc(words) ^ int(crc_test=='broken')
                    uc.mem_write(base,struct.pack('<I',value))
                cpu.hook_add(UC_HOOK_MEM_WRITE,crc_write,begin=base,end=base+8)
                cpu.hook_add(UC_HOOK_MEM_READ,crc_read,begin=base,end=base)
                stub('crm_periph_clock_enable')
                call('crc_probe')
                assert int.from_bytes(cpu.mem_read(syms['gpu_hwcrc'],4),'little')==int(crc_test=='on')
            link=WirePeer()
            def dma(n,*_):
                nonlocal draws
                packet=bytes(cpu.mem_read(syms['mem'],n))
                answer=link.handle(packet)
                if peer=='bad-crc' and draws==8 and n>6:
                    answer[-1]^=1
                cpu.mem_write(syms['mem']+512,bytes(answer))
                draws=link.draws
                return 1
            intercept('link_dma',dma)
        elif 'gpu_pair' in syms:
            def pair(op,slot,p):
                previous=bytes(cpu.mem_read(out,320))
                prior=draws
                submit(op,slot,p)
                cpu.mem_write(out+512,previous)
                return 0 if peer=='drop' and prior==8 else out+512
            intercept('gpu_pair',pair)
        if peer in ('gpu','drop'):
            intercept('gpu_send',submit)
            intercept('gpu_receive',lambda *_: 0 if peer=='drop' and draws==8 else out)
        stub('gpu_lcd_init')
        stub('gpu_bus_init')
        call('gpu_boot')
        cpu.mem_write(syms['gpu_mhz'],struct.pack('<I',60))
        call('gpu_mode',2)
    try:
        if level==-2:
            from unicorn import UC_HOOK_MEM_WRITE
            cpu.mem_map(0xa0000000,4096)
            bus=[]
            def trace(uc,access,address,size,value,user):
                assert size==2
                bus.append((address==0x6001fffe,value))
            cpu.hook_add(UC_HOOK_MEM_WRITE,trace,begin=0x6001fffe,end=0x60020001)
            call('lcd_init')
            def reg(addr):
                return int.from_bytes(cpu.mem_read(addr,4),'little')
            assert (reg(0x40011404)>>12)&15==11, 'PD11 must drive A16'
            assert (reg(0x40011400)>>24)&15==3 and reg(0x40011410)&64, 'RESX'
            assert reg(0xa0000000)==0x5011
            assert bus==[(1,1),(1,17),(1,54),(0,160),(1,58),(0,85),(1,41)]
        call('doom_iwad_configure',0x340000,logical_size)
        assert call('doom_iwad_validate')
        if level==-3:
            import zlib
            dump=Path(os.environ['DOOM_TEST_BACKUP']).read_bytes()
            assert len(dump)==1<<24
            spi[:]=dump[0xc00000:0xca0000]
            canonical=unpack(wad) if wad[:4]==b'DLK2' else wad
            cpu.mem_write(syms['identity'],struct.pack('<I',zlib.crc32(canonical)))
            cpu.mem_write(syms['mounted'],b'\x01')
        initial=bytes(cpu.mem_read(0x20000000,0x38000))
        call('D_DoomMain',until=syms['TryRunTics'])
        cpu.mem_write(syms['mounted'],b'\x01')
        if level==-3:
            assert call('log_open')>32
            call('game_action',3)
            call('game_options')
            assert cpu.mem_read(syms['playing'],1)[0]
            print('Restored existing save, digest',hex(call('digest')))
            return
        if level==-2:
            for i in range(8):
                ticks+=29
                call('TryRunTics')
            bus.clear()
            advancing=True
            call('D_Display')
            assert (1,0x2c) in bus
            pixels=bus[bus.index((1,0x2c))+1:]
            assert len(pixels)==320*240 and not any(cmd for cmd,_ in pixels)
            assert len(set(pixels))>128, 'flat panel output'
            print('PD11, RESX, ST7789 startup and 76800 title pixels OK')
            return
        if level==-1:
            # Exercise the actual menu path before calling any gameplay helpers.
            mask=0
            intercept('game_buttons',lambda *_:mask)
            cpu.ctl_flush_tb()
            for key in (0,4096,4,4,4,0,0):  # title, MENU, New, Episode, skill
                for mask in (key,0):
                    for i in range(5):
                        ticks+=29
                        call('TryRunTics')
                advancing=True
                call('D_Display')
                advancing=False
                assert len(set(cpu.mem_read(syms['doom_framebuffer'],64000)))>16
            assert cpu.mem_read(syms['playing'],1)[0]
            print('MENU -> OK x3 started game')
            return
        if level==0:
            for i in range(8):
                ticks+=29
                call('TryRunTics')
            cpu.mem_write(syms['doom_framebuffer'],bytes(64000))
            advancing=True
            call('D_Display')
            advancing=False
            assert len(set(cpu.mem_read(syms['doom_framebuffer'],64000)))>128
            for low in (0,1):
                assert call('game_benchmark',low)
                for i in range(258):
                    ticks+=29
                    call('TryRunTics')
                    call('game_sample_frame',ticks)
                    if i in (50,135,210,257):
                        advancing=True
                        call('D_Display')
                        advancing=False
                msg=syms['doom_framebuffer']
                call('game_report',msg,170)
                report=bytes(cpu.mem_read(msg,170)).split(b'\0')[0]
                print(report)
                assert b'bench=0' in report and b'title=1' in report
            assert not call('log_open')
            return
        call('D_DoAdvanceDemo')
        call('G_InitNew',2,1,level)
        call('game_new')
        for _ in range(5):
            ticks+=29
            call('TryRunTics')
        if os.getenv('DOOM_TEST_MOTION'):
            # Compare two cache policies under identical inputs. Count
            # requests before the board driver's physical read cache.
            buttons=0
            intercept('game_buttons',lambda *_:buttons)
            cpu.ctl_remove_cache(syms['game_buttons'],syms['game_buttons']+4)
            advancing=True
            call('D_Display')
            advancing=False
            digests=set()
            frames=hashlib.sha256()
            traffic[:]=[0,0]
            for buttons in (40*[0x44]+20*[0x204]+20*[0x40]+20*[0x104]+20*[0x80]):
                ticks+=29
                call('TryRunTics')
                call('D_Display')
                frame=cpu.mem_read(syms['doom_framebuffer'],64000)
                digests.add(hashlib.sha256(frame).digest())
                frames.update(frame)
                assert pending is None and not armed
            assert len(digests)>10
            if peer in ('gpu','wire'):
                assert draws and not any(cpu.mem_read(syms['gpu_error'],4))
                print('accelerated draws',draws)
            print('motion',level,frames.hexdigest(),len(digests),*traffic)
            return
        stub('game_buttons',b'\x44\x20\x70\x47')  # forward + fire
        cpu.ctl_remove_cache(syms['game_buttons'],syms['game_buttons']+4)
        for i in range(35):
            ticks+=29
            call('TryRunTics')
        advancing=True
        call('D_Display')
        advancing=False
        pixels=cpu.mem_read(syms['doom_framebuffer'],320*200)
        assert len(set(pixels))>16, 'blank frame'
        if trace:
            for frame in range(3):
                trace(0,0,0,0,b'')
                if frame < 2:
                    for _ in range(6):
                        ticks+=29
                        call('TryRunTics')
                    call('D_Display')
            assert draws and not any(cpu.mem_read(syms['gpu_error'],4))
            return
        if direct:
            assert not armed and pending is None
            print('deferred',deferred)
        print('full',hashlib.sha256(pixels).hexdigest())
        cpu.mem_write(syms['low_detail'], b'\x01')
        call('D_Display')
        print('low',hashlib.sha256(cpu.mem_read(syms['doom_framebuffer'],64000)).hexdigest())
        if peer:
            error_code=int.from_bytes(cpu.mem_read(syms['gpu_error'],4),'little')
            assert draws>=8 and error_code=={'drop':8,'bad-crc':7}.get(peer,0),(draws,error_code)
            if peer=='wire':
                assert link.pairs and link.savings
                print('wire',link.bytes,'pairs',link.pairs,'saved',link.savings,
                      'forwarded',int.from_bytes(cpu.mem_read(syms['gpu_forwarded'],4),'little'))
            print('peer',peer,draws,flush=True)
        cpu.mem_write(syms['low_detail'], b'\x00')
        assert len(set(cpu.mem_read(syms['doom_framebuffer'],320*200)))>16
        ticks+=29
        call('TryRunTics')
        before=call('digest')
        call('game_action',2)
        call('game_options')
        assert call('log_open')>32
        def continue_play():
            nonlocal ticks
            base=ticks
            start=int.from_bytes(cpu.mem_read(syms['ticks'],4),'little')
            for i in range(1,351):
                ticks=base+(i*1000+34)//35
                call('TryRunTics')
            elapsed=int.from_bytes(cpu.mem_read(syms['ticks'],4),'little')-start
            assert elapsed==350,elapsed
            return call('digest')
        after=continue_play()
        assert before!=after
        # Cold boot with the same SPI contents. Restore only initialized
        # RAM and zeroes from before setup, keeping flash/cache intact.
        cpu.mem_write(0x20000000,initial)
        ticks=0
        call('D_DoomMain',until=syms['TryRunTics'])
        cpu.mem_write(syms['mounted'],b'\x01')
        # Normal campaigns always start on E1M1. For the other map
        # fixtures, start replay at the same isolated map as the baseline.
        if level != 1:
            intercept('G_InitNew',lambda *_: w(r2,level))
            cpu.ctl_flush_tb()
        call('game_action',3)
        call('game_options')
        assert before==call('digest')
        resumed=continue_play()
        assert after==resumed,(after,resumed)
        print('save/load OK',hex(before))
        print('map',level,'cache end',hex(peak),flush=True)
    except Exception:
        print('pc',hex(r(pc)),'lr',hex(r(lr)),'sp',hex(r(sp)), 'peak',hex(peak),flush=True)
        raise


if __name__=='__main__':
    data=Path(sys.argv[2]).read_bytes()
    for level in list(map(int,sys.argv[3:])) or range(1,10):
        exercise(Path(sys.argv[1]),data,level)
