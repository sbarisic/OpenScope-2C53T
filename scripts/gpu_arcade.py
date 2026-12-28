"""Build and install an ARC3 package. Only 'install' and 'provision' write flash."""
import argparse
import hashlib
from pathlib import Path
import secrets
import struct
import subprocess
import time
import zlib

import gpu_bench
import rs3_usb

FW = Path(__file__).resolve().parents[1] / "firmware"
BASE, LIMIT, STACK = 0x08008000, 436 * 1024, 0x200379C0
PREFIX = (0x33435241, 0x2C53, 3, 0, 0xA301, BASE)
COMMIT = 0x334B4F41
CRC = zlib.crc32


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def descriptor(image):
    require(8192 <= len(image) <= LIMIT and len(image) % 4 == 0, "Arcade size")
    sp, pc = struct.unpack_from("<II", image)
    require(sp == STACK and pc & 1 and BASE + 640 < pc < BASE + len(image), "Arcade vectors")
    payload = image[:512] + image[640:]
    build = hashlib.sha256(payload).hexdigest()[:24].encode()
    header = struct.pack("<8I24s60xI", *PREFIX, len(image), 0, build, CRC(payload))
    return header + struct.pack("<II", CRC(header), COMMIT)


def check(image):
    require(image[512:640] == descriptor(image), "wrong target or corrupt Arcade package")


def pack(raw):
    require(raw[512:640] == struct.pack("<6I104x", *PREFIX), "expected unsealed Arcade ELF")
    image = raw[:512] + descriptor(raw) + raw[640:]
    check(image)
    return image


def bootstrap():
    import test_ramfunc_isolated as ram

    folder = FW / "build-arcade-manager"
    binary = (folder / "firmware.bin").read_bytes()
    sp, pc = struct.unpack_from("<II", binary)
    require(sp == STACK and pc & 1 and
            BASE + LIMIT <= pc < 0x08007000 + len(binary) <= 0x08080000, "manager vectors")
    require(binary[4096:4096+LIMIT] == b"\xff" * LIMIT, "manager overlaps app")
    symbols = subprocess.check_output(["arm-none-eabi-nm", "--defined-only", folder / "firmware.elf"],
                                      text=True)
    table = {s[2]: int(s[0], 16) for line in symbols.splitlines() if len(s := line.split()) == 3}
    require(table["Reset_Handler"] + 1 == pc and b"ARC3 2C53T " in binary, "manager identity")
    # GCC 13 emits FLASH base + 4 for the lower-bank KEYR.
    report = ram.check_raw_bin(binary, registers=ram.KEYR_ADDRS + (0x40022000,))
    require(report.walked and not report.violations and report.functions and
            report.installer == table["fwl_ram_install"] and report.edata <= STACK,
            f"unsafe RAM installer {report.violations}")
    out = folder / "APP_2C53T_ARCADE.bin"
    out.write_bytes(binary)
    print(out, len(binary), "bytes, RAM installer verified", hashlib.sha256(binary).hexdigest())


def rpc(port, op, *args):
    packet = rs3_usb.message(op, *args)
    if port.write(packet) != len(packet):
        raise IOError("short write, inspect state before retrying")
    line = port.read_until(b"\n", 200)
    if not line.endswith(b"\r\n"):
        raise IOError(f"no complete reply for op {op}, inspect state before retrying")
    reply = line[:-2].decode("ascii")
    if op in (0, 8):
        return reply
    require(reply == ("APPLY" if op == 5 else "OK"), f"op {op} refused {reply!r}")


def inventory(port):
    fields = rpc(port, 0).split()
    require(len(fields) == 9 and fields[:2] == ["ARC3", "2C53T"], "expected Arcade manager")
    return tuple(map(int, fields[2:]))


def backup_ids(uid, backup, reference):
    import gpu_recovery as recovery

    recovery.verify(backup, reference)
    require((backup / "identity.txt").read_text().split()[0] == uid, "wrong device")
    a, b = [(backup / name).read_bytes() for name in recovery.SLOTS]
    require(recovery.inventory(a, 0)[0] > recovery.inventory(b, 1)[0],
            "newest verified OpenScope set must be in cache A")
    return CRC(a), CRC(b), CRC(b[-65536:]), CRC((backup / "internal.bin").read_bytes()[0x80000:])


def provision_guard(port, ids, resume):
    fields = rpc(port, 8).split()
    require(len(fields) == 5 and fields[0] == "BACKUP", "missing live inventory")
    live = tuple(int(v, 16) for v in fields[1:])
    require(live == ids or (resume and live[:1] + live[2:] == ids[:1] + ids[2:]),
            "cache or upper flash differs from backup")
    rpc(port, 9, 0, 0, 0, struct.pack("<4I", *live))


def stage(port, image, ids=None, resume=False):
    check(image)
    gen, good, phase, *_ = inventory(port)
    if ids is not None:
        require(not good, "already provisioned")
        require(not resume or (gen and phase in (1, 4, 8)), "no interrupted Arcade transaction")
        provision_guard(port, ids, resume)
    else:
        require(good and phase not in (2, 3, 4), "need a known good Arcade installation")
        rpc(port, 7)
    tx = secrets.randbelow(0xffffffff) + 1
    rpc(port, 2, tx, 1, gen, image[512:640])
    for offset in range(0, len(image), 512):
        rpc(port, 3, tx, 0, offset, image[offset:offset+512])
    rpc(port, 4, tx)
    require(inventory(port) == (gen+1, good, 1, 1, 0, tx, 0), "unexpected staged transaction")
    print("Verified", gen+1, "tx", tx, "applying once", flush=True)
    rpc(port, 5, tx, 1, gen+1)


def app(port):
    require(gpu_bench.query(port, "?").startswith("GPU1 240MHz "), "return to idle 240 MHz launcher")
    info = gpu_bench.query(port, "fw info").split()
    require(len(info) == 4 and info[0] == "ARC3" and int(info[3]) == LIMIT, "need managed Arcade")
    # USB appears before the first one-second battery sample. Only poll
    # read-only status while uninitialized. Never retry a write or ignore low voltage.
    for attempt in range(13):
        state = gpu_bench.status(port)
        require(not state["busy"] and not state["fault"], state)
        if state["mv"] or attempt == 12:
            break
        time.sleep(.25)
    require(state["mv"] >= 3500, state)
    return int(info[1]), int(info[2], 16)


def connect(uid):
    p = rs3_usb.connect(uid, 18)
    p.timeout = 8
    time.sleep(.35)
    p.reset_input_buffer()
    return p


def verify_trial(serial, expected):
    # During re-enumeration Windows can briefly reopen the old manager
    # port but reject the first WriteFile. Retry only read-only queries.
    for attempt in range(3):
        try:
            with connect(serial) as port:
                actual = app(port)
            break
        except OSError:
            if attempt == 2:
                raise
            time.sleep(2)
    require(actual == expected, f"Arcade differs after trial, possible rollback {actual}")
    print("Arcade verified", actual[0], f"{actual[1]:08x}")


def install(args):
    image = args.image.read_bytes()
    check(image)
    expected = len(image), CRC(image)
    ids = None
    if args.action == "provision":
        ids = backup_ids(args.serial, args.backup, args.reference)
    elif not args.manager:
        with connect(args.serial) as port:
            if app(port) == expected:
                print("Already installed")
                return
            require(gpu_bench.query(port, "fw service") == "SERVICE", "service refused")
        time.sleep(3)
    with connect(args.serial) as port:
        stage(port, image, ids, getattr(args, "resume", False))
    # Windows may still expose the stale manager port during re-enumeration.
    # Give the trial image time to start. Never retry a write on a lost ACK.
    time.sleep(9)
    verify_trial(args.serial, expected)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="action", required=True)
    commands.add_parser("bootstrap")
    verify = commands.add_parser("preflight")
    verify.add_argument("serial")
    verify.add_argument("--backup", required=True, type=Path)
    verify.add_argument("--reference", required=True, type=Path)
    packer = commands.add_parser("pack")
    packer.add_argument("raw", type=Path)
    packer.add_argument("output", type=Path)
    for name in ("install", "provision", "status"):
        p = commands.add_parser(name)
        p.add_argument("serial")
        if name != "status":
            p.add_argument("image", type=Path)
        if name == "provision":
            p.add_argument("--backup", required=True, type=Path)
            p.add_argument("--reference", required=True, type=Path)
            p.add_argument("--resume", action="store_true", help="allow interrupted cache B migration")
        else:
            p.add_argument("--manager", action="store_true", help="already in maintenance")
    args = parser.parse_args()
    if args.action == "bootstrap":
        bootstrap()
    elif args.action == "preflight":
        print("Backup CRCs", *(f"{v:08x}" for v in backup_ids(args.serial, args.backup, args.reference)))
    elif args.action == "pack":
        image = pack(args.raw.read_bytes())
        args.output.write_bytes(image)
        print(args.output, len(image), "bytes,", LIMIT-len(image), "free")
    elif args.action == "status":
        with connect(args.serial) as port:
            print(inventory(port) if args.manager else app(port))
    else:
        install(args)


if __name__ == "__main__":
    main()
