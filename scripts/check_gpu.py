"""Validate standalone GPU guest artifacts. Check vectors and the SRAM installer."""
import hashlib
import re
from pathlib import Path
import struct
import sys

BASE = 0x08007000
LIMIT = 0x08080000 - BASE


def check_installer(disassembly, sym):
    """Reject direct branches and literal loads outside the SRAM installer."""
    functions = {'gpu_install', 'gpu_wait', 'gpu_program'}
    seen = set()
    start, end = min(sym[n] for n in functions), sym['_edata']
    live = False
    for line in disassembly.splitlines():
        label = re.match(r'^([0-9a-f]+) <([^>]+)>:', line)
        if label:
            name = label[2]
            live = name in functions
            if live:
                if int(label[1], 16) != sym[name]:
                    raise ValueError('installer disassembly mismatch')
                seen.add(name)
            continue
        if not live:
            continue
        m = re.search(r'\t([a-z]+)(?:\.[nw])?\s+(.*)', line)
        if not m:
            continue
        op, args = m.groups()
        if op == 'bx' and args.strip() == 'lr':
            continue
        if op in ('bx', 'blx', 'tbb', 'tbh') or re.match(r'pc,', args):
            raise ValueError('indirect branch in installer ' + line)
        if op in ('cbnz', 'cbz') or re.fullmatch(r'b(?:l|eq|ne|cs|cc|mi|pl|vs|vc|hi|ls|ge|lt|gt|le)?', op):
            addr = args.split(',')[-1].split()[0]
        elif '[pc,' in args:
            address = re.search(r'@\s*\(?([0-9a-f]+) ', args)
            if not address:
                raise ValueError('unknown installer literal ' + line)
            addr = address[1]
        else:
            continue
        if not start <= int(addr, 16) < end:
            raise ValueError('installer leaves SRAM ' + line)
    if seen != functions:
        raise ValueError('incomplete SRAM disassembly')


def check(image, symbols, disassembly=None):
    if not 512 <= len(image) <= LIMIT or len(image) % 4:
        raise ValueError('image length')
    sp, pc = struct.unpack_from('<II', image)
    if sp != 0x20037fe0 or not (pc & 1 and BASE < pc < BASE + len(image)):
        raise ValueError('invalid GPU vectors')
    sym = {}
    for line in symbols.splitlines():
        address, kind, name = line.split(maxsplit=2)
        sym[name] = int(address, 16)
        if name.startswith(('flash_', 'fw_loader', 'rs3_install', 'w25q_', 'dac_', 'signal_gen')):
            raise ValueError('unexpected driver ' + name)
    for name in ('main', 'USBFS_L_CAN1_RX0_IRQHandler', 'TMR3_GLOBAL_IRQHandler',
                 'power_boot_decide', 'rs_unpack', 'Reset_Handler', 'watchdog_init'):
        if not BASE <= sym[name] < BASE + len(image):
            raise ValueError(name)
    if pc != (sym['Reset_Handler'] | 1) or sym['_ebss'] > sp - 4096:
        raise ValueError('bad reset target or stack margin')
    if image[388:404] != b"2C53T-GPU1-SRAM\0" or sym["tag"] != BASE+388:
        raise ValueError("wrong GPU target")
    if len(image) != sym["_sidata"] - BASE + sym["_edata"] - sym["_sdata"]:
        raise ValueError("inconsistent readback length")
    for name in ("gpu_install", "gpu_program", "gpu_wait"):
        if not sym["_sdata"] <= sym[name] < sym["_edata"]:
            raise ValueError("installer outside RAM")
    if disassembly is not None:
        check_installer(disassembly, sym)
    print(len(image), hashlib.sha256(image).hexdigest())


if __name__ == '__main__':
    check(Path(sys.argv[1]).read_bytes(), Path(sys.argv[2]).read_text(),
          Path(sys.argv[3]).read_text() if len(sys.argv) > 3 else None)
