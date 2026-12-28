"""Verify read-only RS3 captures and prepare a per-unit lower-bank restore.
No device writes. Require a known, matching rs3.py pack directory.
"""
import argparse
import hashlib
import re
import struct
import time
from pathlib import Path
import rs3

START, END, PAGE = 0x7000, 0x80000, 2048
LIMIT = END - START
SLOTS = ("backup-d00000.bin", "backup-e00000.bin")


def require(ok, why):
    if not ok:
        raise ValueError(why)


def save(path, data):
    if not path.exists():
        with path.open("xb") as f:
            f.write(data)
    require(path.read_bytes() == data, str(path) + " differs")


def sha(data):
    return hashlib.sha256(data).hexdigest()


def capture(out, uid):
    import sys
    sys.path.insert(0, str(rs3.ROOT / "tools/openscope_host"))
    import flash_backup
    import rs3_usb
    from openscope.device import Device

    with rs3_usb.connect(uid, 5) as p:
        port = p.port
        time.sleep(.35)
        p.reset_input_buffer()
        _, info = rs3_usb.control(p, "info")
        m = re.search(r'app=scope gen=(\d+) ', info)
        require(m and "mode=1" in info.split(), "return to OpenScope Meter")
    dev = Device.open(port, timeout=2)
    try:
        gen = dev.shell("gen status")
        require({"probe=0", "output=0"} <= set(gen.split()), "turn off GEN")
    finally:
        dev.close()
    with rs3_usb.connect(uid, 5) as p:
        p.timeout = .1
        time.sleep(.35)
        p.reset_input_buffer()
        for slot, filename in enumerate(SLOTS):
            base = 0xd00000 + (slot << 20)
            data = b''.join(flash_backup.read_chunk(p, base + i, 4096)
                            for i in range(0, 1 << 20, 4096))
            save(out / filename, data)
        # A binary dump returns once the announced bytes arrive. A prompt
        # can follow the final payload, before the next ASCII request.
        time.sleep(.2)
        p.reset_input_buffer()
        full = bytearray()
        for i in range(4096):
            addr = 0x08000000 + i * 256
            p.write(f'mem read 0x{addr:08x} 64\r'.encode())
            buf = bytearray()
            end = time.monotonic() + 2
            while not buf.endswith(b'> ') and time.monotonic() < end:
                buf.extend(p.read(p.in_waiting or 1))
            for a, row in re.findall(rb'0x([0-9A-Fa-f]{8}):((?: [0-9A-Fa-f]{8}){4})', buf):
                require(int(a, 16) == 0x08000000 + len(full), "unexpected address")
                full.extend(struct.pack('<4I', *(int(v, 16) for v in row.split())))
            require(len(full) == (i + 1) * 256, "short read")
        save(out / 'internal.bin', full)
        save(out / 'identity.txt', f'{uid} {m[1]}\n'.encode())


def inventory(data, slot):
    require(len(data) == 1 << 20, "cache length")
    require(data[:4096] == data[4096:8192], "journal copies differ")
    last = None
    for j in range(32):
        row = data[128*j:128*j+128]
        if row == b'\xff' * 128:
            continue
        r = struct.unpack('<32I', row)
        require(r[0] == rs3.MAGIC and r[2] == slot and r[5] == j+1 and r[6]
                and r[30] == rs3.CRC(row[:120]) and r[31] == rs3.COMMIT, "bad record")
        require(not last or (last[1], last[6]) == (r[1], r[6]), "mixed records")
        last = r
    require(last and last[4] == 6 and last[1], "need two verified GOOD sets")
    parts = {}
    for i in rs3.ORDER:
        start = rs3.CACHE[i]
        n, = struct.unpack_from("<I", data, start + (512 if i in rs3.APP else 0) + 24)
        part = data[start:start+n]
        rs3.check(i, part)
        require(rs3.CRC(part) == last[8+i], "journal digest")
        parts[i] = part
    return last[1], parts


def recovery_model(full, lower, guest=None):
    """Simulate bank boundaries, sequential erases and last-word publication.

    This does not model analog failures or the factory updater's flag.
    """
    require(len(full) == 1 << 20 and len(lower) == LIMIT, "invalid baseline")
    require(full[START:END] == lower, "return file must match original")
    trial = bytearray(full)
    erased = b'\xff' * PAGE

    def protected():
        require(trial[:START] == full[:START] and trial[END:] == full[END:],
                "write outside guest")

    def restore(disk):
        for offset in range(0, LIMIT, PAGE):
            dest = START+offset
            disk[dest:dest+PAGE] = erased
            disk[dest:dest+PAGE] = lower[offset:offset+PAGE]
        require(disk == full, "lower restore failed")

    if guest is not None:
        size = len(guest)
        require(512 <= size <= 120*1024 and size%4 == 0, "guest size")
        require(guest[388:404] == b"2C53T-GPU1-SRAM\0", "guest target")
        sp, pc = struct.unpack_from("<II", guest)
        require(sp == 0x20037fe0 and pc&1 and 0x08007194 <= pc < 0x08007000+size,
                "guest vectors")
        for offset in range(0, size, PAGE):
            dest = START+offset
            trial[dest:dest+PAGE] = erased
            protected()
            restore(trial.copy())
            for i in range(max(offset,4), min(offset+PAGE,size), 2):
                trial[START+i:START+i+2] = guest[i:i+2]
                require(trial[START:START+4] == b'\xff'*4, "early MSP write")
            restore(trial.copy())
        trial[START:START+2] = guest[:2]
        require(trial[START:START+4] != guest[:4], "MSP published too early")
        restore(trial.copy())
        trial[START+2:START+4] = guest[2:4]
        require(trial[START:START+size] == guest, "guest readback")
        padded = ((size+PAGE-1)//PAGE)*PAGE
        require(trial[START+size:START+padded] == b'\xff'*(padded-size),
                "last page not erased")
        require(trial[START+padded:] == full[START+padded:], "oversized guest write")
        protected()

    # Start an interrupted return from an entirely different lower bank.
    trial[START:END] = b'\x00'*LIMIT
    for offset in range(0,LIMIT,PAGE):
        dest = START+offset
        trial[dest:dest+PAGE] = erased
        restore(trial.copy())
        trial[dest:dest+PAGE] = lower[offset:offset+PAGE]
    require(trial == full,"incomplete return")


def verify(out, reference, guest=None):
    serial, gen = (out / 'identity.txt').read_text().split()
    captures = {name: (out/name).read_bytes() for name in (*SLOTS, "internal.bin", "identity.txt")}
    sets = [inventory(captures[name], i) for i, name in enumerate(SLOTS)]
    require(sets[0][0] != sets[1][0], "ambiguous generation")
    current, parts = max(sets, key=lambda x:x[0])
    require(current == int(gen), "unexpected generation")
    full = captures["internal.bin"]
    require(len(full) == 1 << 20, "wrong internal size")
    manifest = dict(row.split()[::-1] for row in (reference/'SHA256SUMS').read_text().splitlines())
    for i, part in parts.items():
        name = f"set/{rs3.NAME[i]}.rs3"
        a = rs3.BASE[i] - 0x08000000
        require(sha(part) == manifest[name] and full[a:a+len(part)] == part, name)
    name = "APP_2C53T_RS3.bin"
    boot = (reference/name).read_bytes()
    require(sha(boot) == manifest[name] and 0x6e000 < len(boot) <= LIMIT, "bootstrap")
    lower = full[START:END]
    require(lower[:4096] == boot[:4096] and lower[0x6e000:len(boot)] == boot[0x6e000:],
            "entry or manager")
    recovery_model(full,lower,guest)
    if guest:
        print("Guest model", len(guest), sha(guest), "MSP last and interrupted restores verified")
    captures['APP_2C53T_RS3_RETURN.bin'] = lower
    captures['calibration.bin'] = full[0x6000:0x6800]
    captures['settings.bin'] = full[-2048:]
    for name in SLOTS:
        captures[name+'.gen'] = captures[name][-20480:]
    for name, blob in captures.items():
        save(out / name, blob)
    save(out/'SHA256SUMS', ''.join(f"{sha(v)}  {k}\n" for k,v in captures.items()).encode())
    print(serial, "RS3", gen, "both caches, eight roles, entry, manager verified")
    print("Restore", len(lower), sha(lower), LIMIT//PAGE, "boundaries")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("out", type=Path)
    p.add_argument("reference", type=Path)
    p.add_argument("--capture", metavar="SERIAL")
    p.add_argument("--check-guest", type=Path, help="offline simulation only")
    args = p.parse_args()
    if args.capture:
        args.out.mkdir(parents=True, exist_ok=False)
        capture(args.out, args.capture)
    verify(args.out, args.reference, args.check_guest.read_bytes() if args.check_guest else None)
