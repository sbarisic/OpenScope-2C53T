"""Run the linked guest against a local, converted WAD. No physical I/O."""
import sys
import hashlib
import os
import struct
from pathlib import Path


def exercise(image, wad, level):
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
    def read(a,d,n):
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
    # The synthetic clock advances 30 ms per read during a wipe.
    # Do not let additional frame telemetry advance simulation time.
    if level>0:
        stub('game_video')
    # Optional independent SPI peer. Exercise the real compiled cache,
    # bounds, clipping, replay and scatter logic with deterministic ticks.
    peer=os.getenv('DOOM_TEST_PEER')
    if peer:
        from unicorn.arm_const import UC_ARM_REG_R3
        assert peer in ('gpu','drop')
        textures=bytearray(4096)
        maps=bytearray(2048)
        out=0x40028000
        draws=0
        def submit(op,slot,p):
            nonlocal draws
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
            return 1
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
        call('doom_iwad_configure',0x340000,len(wad))
        assert call('doom_iwad_validate')
        initial=bytes(cpu.mem_read(0x20000000,0x38000))
        call('D_DoomMain',until=syms['TryRunTics'])
        cpu.mem_write(syms['mounted'],b'\x01')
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
        print('full',hashlib.sha256(pixels).hexdigest())
        cpu.mem_write(syms['low_detail'], b'\x01')
        call('D_Display')
        print('low',hashlib.sha256(cpu.mem_read(syms['doom_framebuffer'],64000)).hexdigest())
        if peer:
            error_code=int.from_bytes(cpu.mem_read(syms['gpu_error'],4),'little')
            assert draws>=8 and error_code==(8 if peer=='drop' else 0),(draws,error_code)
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
