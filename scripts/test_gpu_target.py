"""Run actual guest Thumb code under Unicorn 2.1.4 and compare with native C."""
import argparse
import hashlib
from pathlib import Path
import struct
from unicorn import (Uc, UcError, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS,
                     UC_PROT_READ, UC_PROT_WRITE, UC_PROT_EXEC)
from unicorn.arm_const import (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_LR,
                               UC_ARM_REG_PC, UC_ARM_REG_SP, UC_CPU_ARM_CORTEX_M4)
from check_gpu import BASE, check

SHIM = 0x08100000
RAM = 0x20000000
OUTPUT = 0x30000000
IMAGE = 16 + 320*240*2
WIRE = IMAGE + 4
SIZE = (WIRE + 259*321*2 + 3) & ~3
CASES = 40


def machine(folder,name):
    if not __debug__:
        raise RuntimeError('assertions are required')
    # Never run a stale jump table against a newer target.
    managed = folder.name == 'arcade'
    files = ["arcade.arc3","arcade.elf.symbols"] if managed else ["guest-gpu.bin","guest-gpu.elf.symbols"]
    if name=='target':
        files.append('target.frames')
    files += [name+'.entry',name+'.shim']
    hashes = (folder/(name+'.sha256')).read_text().splitlines()
    assert len(hashes)==len(files)
    for filename,row in zip(files,hashes):
        assert row.split()==[hashlib.sha256((folder/filename).read_bytes()).hexdigest(),filename]
    binary = (folder/files[0]).read_bytes()
    symbols = (folder/files[1]).read_text()
    base = BASE
    if managed:
        import gpu_arcade
        gpu_arcade.check(binary)
        base = gpu_arcade.BASE
    else:
        check(binary, symbols, (folder/'guest-gpu.elf.ram').read_text())
    sym = {k:int(a,16) for a,_,k in (line.split(maxsplit=2) for line in symbols.splitlines())}
    if managed:
        # A larger car pushed the encoder through the fast flash boundary.
        # Check the final addresses even if an object path stops matching.
        for hot in ('encode_line', 'compact_bar', 'race_scene', 'race_tick',
                    'engine_fill', 'TMR6_GLOBAL_IRQHandler', 'city_column'):
            assert base <= sym[hot] < sym['_efast'] <= 0x08020000, hot
    entry = int((folder/(name+'.entry')).read_text().split()[0],16)
    shim = (folder/(name+'.shim')).read_bytes()
    assert SHIM<=entry<SHIM+len(shim)<=SHIM+4096
    m = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
    m.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M4)
    for start, data in ((base,binary),(SHIM,shim)):
        m.mem_map(start,(len(data)+4095)&~4095,UC_PROT_READ|UC_PROT_EXEC)
        m.mem_write(start,data)
    m.mem_map(RAM,224*1024,UC_PROT_READ|UC_PROT_WRITE)
    m.mem_write(sym['_sdata'],binary[sym['_sidata']-base:sym['_sidata']-base+sym['_edata']-sym['_sdata']])
    return m, sym, entry


def invoke(m, sym, entry, a, b, c):
    stack = sym['_estack']
    for reg, value in ((UC_ARM_REG_R0,a),(UC_ARM_REG_R1,b),(UC_ARM_REG_R2,c),
                       (UC_ARM_REG_SP,stack),(UC_ARM_REG_LR,SHIM+4095)):
        m.reg_write(reg,value)
    try:
        m.emu_start(entry|1,SHIM+4094,count=100000000)
    except UcError as e:
        raise RuntimeError(f"PC={m.reg_read(UC_ARM_REG_PC):08x}") from e
    assert m.reg_read(UC_ARM_REG_PC)==SHIM+4094 and m.reg_read(UC_ARM_REG_SP)==stack
    return m.reg_read(UC_ARM_REG_R0)


def cdc(folder):
    m,sym,entry = machine(folder,'cdc')
    m.mem_map(0x40005000,0x3000,UC_PROT_READ|UC_PROT_WRITE)
    m.mem_map(0xe000e000,4096,UC_PROT_READ|UC_PROT_WRITE)
    m.mem_map(OUTPUT,4096,UC_PROT_READ)
    m.mem_write(OUTPUT,struct.pack('<2I',sym['cdc_setup_spy']|1,sym['gpu_event']|1))
    for n in range(1,65):
        m.reg_write(UC_ARM_REG_R3,OUTPUT)
        error = invoke(m,sym,entry,sym['usb_core_dev'],sym['xTickCount'],n)
        assert not error, f'CDC length {n}, gpu_cdc.c line {error}'
    print("PASS compiled CDC receive, lengths 1..64, missing and pending completion, tick wrap, rearm, DTR, suspend, reset and drain")


def run(folder, count_columns=False):
    m,sym,entry = machine(folder,'target')
    host = (folder/'target.frames').read_bytes()
    assert len(host)==CASES*SIZE
    m.mem_map(OUTPUT,(SIZE+4095)&~4095,UC_PROT_READ|UC_PROT_WRITE)
    stack = sym['_estack']
    total = peak = packets = 0
    recording = bytearray()
    column_instructions = 0
    if count_columns:
        from unicorn import UC_HOOK_CODE
        start = sym.get('city_column') or sym['voxel_column']
        end = min(address for address in sym.values() if address > start)

        def visit(uc, address, size, data):
            nonlocal column_instructions
            column_instructions += 1

        # Count only instructions inside the function. Excludes out-of-line
        # callees, pipeline stalls and setup. This is not a cycle estimate.
        m.hook_add(UC_HOOK_CODE, visit, begin=start, end=end-1)
    for i in range(CASES):
        m.mem_write(OUTPUT,b'\xA5'*SIZE)
        m.mem_write(stack-16384,b'\xA5'*16384)
        error = invoke(m,sym,entry,sym['storage'],i,OUTPUT)
        assert error==0, (i,error)
        left = m.mem_read(stack-16384,16384)
        used = len(left.lstrip(b'\xA5'))
        assert 0<used<16384
        peak = max(peak,used)
        arm = m.mem_read(OUTPUT,SIZE)
        pc = host[i*SIZE:(i+1)*SIZE]
        result = struct.unpack_from('<4I',arm)
        wanted = struct.unpack_from('<4I',pc)
        assert result==wanted and result[2]<=316,(i,result,wanted)
        indexed, = struct.unpack_from('<I',arm,IMAGE)
        assert indexed==(18 if i<24 else 4 if i>=32 else 0)
        first = WIRE+((18-indexed)*642)
        last = WIRE+259*642
        assert arm[first:last]==pc[first:last], ('packet mismatch',i)
        recording += arm[16:IMAGE] + arm[IMAGE:WIRE] + arm[first:last]
        packets += 241+indexed
        diff = sum(a!=b for a,b in zip(memoryview(arm)[16:IMAGE].cast('H'),memoryview(pc)[16:IMAGE].cast('H')))
        assert diff==0, (i,diff)
        total += diff
        print(f'{i:2} ticks={result[0]} progress={result[1]} peak={result[2]} changed={diff} stack={used}')
    (folder/'target.capture').write_bytes(recording)
    if count_columns:
        assert column_instructions > 0
        print(f'{column_instructions} column instruction hooks in eight secondary fixtures')
    print(f'{packets} ARM packets identical to native')
    print(f'{CASES} ARM scenes, {total} pixels differ from native, deepest stack write {peak} bytes')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder',type=Path,nargs='?',default=Path('firmware/build/gpu-index'))
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--count-columns',action='store_true',help='count column instruction hooks')
    mode.add_argument('--cdc',action='store_true',help='test the USB receive handler instead')
    args=parser.parse_args()
    if args.cdc:
        cdc(args.folder)
    else:
        run(args.folder, args.count_columns)
