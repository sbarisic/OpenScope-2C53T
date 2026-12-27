"""Cross-check the C boot reader against the original FPGA and splash bytes."""
import ctypes as c
from pathlib import Path
import random
import re
import subprocess
import sys
import tempfile
import zlib

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "scripts"))
from boot_asset import payload

with tempfile.TemporaryDirectory() as tmp:
    so = Path(tmp) / "assets.so"
    subprocess.run(["cc", "-Wall", "-Wextra", "-Werror", "-fPIC", "-shared", "-O2",
                    "-Isrc/dsp", "-Isrc/drivers", "src/drivers/boot_asset.c",
                    "src/dsp/shared_mem.c", "-o", so], cwd=root / "firmware", check=True)
    lib = c.CDLL(str(so))
    lib.boot_unpack.restype = c.c_void_p
    lib.boot_unpack.argtypes = [c.c_char_p, c.c_uint, c.c_uint]

    def check(buf, raw):
        assert not lib.boot_unpack(buf, 0, len(raw))
        assert not lib.boot_unpack(buf, len(buf) - 1, len(raw))
        assert not lib.boot_unpack(buf + b"\0", len(buf) + 1, len(raw))
        assert not lib.boot_unpack(buf, len(buf), len(raw) - 1)
        assert not lib.boot_unpack(buf, len(buf), len(raw) + 1)
        assert not lib.boot_unpack(buf, len(buf), 65537)
        p = lib.boot_unpack(buf, len(buf), len(raw))
        assert p and c.string_at(p, len(raw)) == raw
        assert not lib.boot_unpack(buf, len(buf), len(raw))
        lib.shared_mem_release()

    for raw in [payload(root / "firmware/src/ui/splash_image.h", False),
                random.Random(123).randbytes(65536), b"abc" * 200, bytes(65536)]:
        for level, strategy in [(0, zlib.Z_DEFAULT_STRATEGY), (9, zlib.Z_FIXED),
                                (9, zlib.Z_DEFAULT_STRATEGY)]:
            obj = zlib.compressobj(level, wbits=-15, strategy=strategy)
            check(obj.compress(raw) + obj.flush(), raw)
    src = (root / "firmware/src/drivers/can_payload.h").read_text()
    members = re.findall(r"packed\[\] = \{([^}]+)", src)
    assert len(members) == 2
    raw = payload(Path(sys.argv[1]), True)
    for i, member in enumerate(members):
        check(bytes(int(x, 16) for x in re.findall("0x(..)", member)), raw[i*65536:(i+1)*65536])
    print("Both CAN members and splash match, stored/fixed/dynamic and rejection tests passed")
