"""Exercise the built Thumb SRAM installer against a simulated AT32 bank.

Optional host test, requires Unicorn 2.1.4. No USB access. This exercises the
instructions and write ordering, not real erase timing or power integrity.
"""
import argparse
from pathlib import Path
import struct

from unicorn import (Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS,
                     UC_HOOK_MEM_WRITE, UC_HOOK_MEM_READ, UC_PROT_READ,
                     UC_PROT_WRITE, UC_PROT_EXEC)
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_SP

from check_gpu import BASE, check

RAM = 0x20000000
BANK = 0x08000000
PAGE = 2048
FLASH = 0x40022000
LIMIT = 120*1024


def model(sym, code, payload, fault='', src=None):
    if src is None:
        src = sym['storage']
    n = len(payload)
    u = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
    # No instruction fetch is possible from flash during programming.
    u.mem_map(BANK, 1 << 20, UC_PROT_READ | UC_PROT_WRITE)
    u.mem_map(RAM, 224*1024, UC_PROT_READ | UC_PROT_WRITE | UC_PROT_EXEC)
    u.mem_write(RAM, code)
    u.mem_write(sym['storage'], payload)
    u.reg_write(UC_ARM_REG_R0, src)
    u.reg_write(UC_ARM_REG_R1, n)
    u.reg_write(UC_ARM_REG_SP, 0x20037fe0)
    pages = (n+PAGE-1)//PAGE
    ctl, sts, addr, key, feeds, erased, writes = 128, 0, 0, 0, 0, 0, 0
    last, result, reads = None, None, 0

    def read(uc, off, size, data):
        assert size == 4 and off in (12, 16)
        return sts if off == 12 else ctl

    def write(uc, off, size, val, data):
        nonlocal key, ctl, sts, addr, erased
        assert size == 4
        if off == 4:
            assert val == (0x45670123, 0xcdef89ab)[key]
            key += 1
            if key == 2 and fault != 'locked':
                ctl = 0
            return
        assert not ctl & 128
        if off == 12:
            assert val == 0x34
            sts &= ~val
        elif off == 20:
            assert val == BASE+PAGE*erased and erased < pages
            addr = val
        else:
            assert off == 16 and val in (0, 1, 2, 66, 128)
            ctl = val & ~64
            if val == 66:
                assert addr == BASE+PAGE*erased and feeds > erased
                assert writes == max(0, erased * (PAGE//2) - 2)
                if fault == 'erase' and erased == 1:
                    sts = 4
                else:
                    uc.mem_write(addr, b'\xff'*PAGE)
                    erased += 1

    def accessory(uc, off, size, val, area):
        nonlocal feeds, result
        assert size == 4
        if area == 'watchdog':
            assert off == 0 and val == 0xaaaa
            feeds += 1
            return
        if area == 'reset':
            assert off == 0xd0c and val == 0x05fa0004 and ctl == 128
            result = 'reset'
        else:
            assert off == 0xc0c and val == 256
            result = 'blink'
        uc.emu_stop()

    def zero(uc, off, size, data):
        assert data == 'led' and off == 0xc0c and size == 4
        return 0

    def program(uc, access, a, size, val, data):
        nonlocal writes, last, sts
        assert ctl == 1 and size == 2 and BASE <= a < BASE+n
        # The two halfwords of the initial stack pointer must come last.
        assert a == BASE + (4+2*writes) % n
        assert a < BASE + erased*PAGE and reads == writes
        assert struct.unpack_from('<H', payload, a-BASE)[0] == val
        if fault == 'program' and writes == 7:
            sts = 16
        writes += 1
        last = a

    def verify(uc, access, a, size, val, data):
        nonlocal reads
        assert ctl == 0 and a == last and size == 2 and reads+1 == writes
        reads += 1
        if (fault == 'readback' and reads == 7) or (fault == 'vector' and a == BASE):
            u.mem_write(a, bytes(c ^ 1 for c in u.mem_read(a, 2)))

    u.mmio_map(FLASH, 4096, read, None, write, None)
    for address, name in [(0x40003000, 'watchdog'), (0x40010000, 'led'), (0xe000e000, 'reset')]:
        u.mmio_map(address, 4096, zero, name, accessory, name)
    u.hook_add(UC_HOOK_MEM_WRITE, program, begin=BANK, end=BANK+(1 << 20)-1)
    u.hook_add(UC_HOOK_MEM_READ, verify, begin=BANK, end=BANK+(1 << 20)-1)
    u.emu_start(sym['gpu_install'] | 1, 0, count=10000000)
    assert u.mem_read(sym['storage'], n) == payload
    if fault:
        assert result == 'blink', (fault, result)
        if fault in ('locked', 'size', 'address'):
            assert not writes and not erased
        elif fault == 'erase':
            assert erased == 1 and writes == PAGE//2-2
        elif fault == 'program':
            assert writes == 8 and reads == 7
        elif fault == 'readback':
            assert writes == 7
        elif fault == 'vector':
            assert writes == n//2-1
        assert u.mem_read(BASE, 4) != payload[:4]
    else:
        assert result == 'reset' and erased == pages and reads == writes == n//2
        assert u.mem_read(BASE, n) == payload
        assert u.mem_read(BASE+n, pages*PAGE-n) == b'\xff'*(pages*PAGE-n)
    print(f'PASS {fault or "install"} {n} bytes, {erased} pages, {writes} halfwords, {result}')


def run(image):
    if not __debug__:
        raise RuntimeError('assertions are required')
    binary = image.read_bytes()
    symbols = image.with_suffix('.elf.symbols').read_text()
    check(binary, symbols, image.with_suffix('.elf.ram').read_text())
    sym = {k:int(a,16) for a,_,k in (line.split(maxsplit=2) for line in symbols.splitlines())}
    code = binary[sym['_sidata']-BASE:]
    model(sym, code, binary)
    # Smaller test vectors exercise whole pages, partial pages and both bounds.
    for n in (512, PAGE, PAGE+4, LIMIT):
        model(sym, code, binary[:n].ljust(n,b'\x5a'))
    for fault in ('locked', 'erase', 'program', 'readback', 'vector'):
        model(sym, code, binary[:PAGE+4], fault)
    for n in (508, 513, LIMIT+4):
        model(sym, code, binary[:n].ljust(n,b'\x5a'), 'size')
    for src in (RAM-4, 0x20037fe0-508):
        model(sym, code, binary[:512], 'address', src)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('image', type=Path)
    run(parser.parse_args().image)
