"""Run ARC3 client and C manager together without opening a serial port."""
import argparse
from pathlib import Path
import subprocess
import tempfile
from unittest.mock import patch

import gpu_arcade as arc


class Pipe:
    def __init__(self, process):
        self.p = process

    def write(self, data):
        n = self.p.stdin.write(data)
        self.p.stdin.flush()
        return n

    def read_until(self, delimiter, count):
        assert delimiter == b"\n"
        return self.p.stdout.readline(count)


def refused(function, *args):
    try:
        function(*args)
    except ValueError:
        return
    raise AssertionError("unexpected acceptance")


def check_startup():
    def read(_port, cmd):
        return {"?": "GPU1 240MHz ready", "fw info": f"ARC3 121032 114734b8 {arc.LIMIT}"}[cmd]

    def sample(mv):
        return {"mv": mv, "fault": 0, "busy": 0}

    with patch.object(arc.gpu_bench, "query", read), patch.object(arc.time, "sleep"):
        with patch.object(arc.gpu_bench, "status", side_effect=[sample(0), sample(4019)]):
            assert arc.app(None) == (121032, 0x114734b8)
        with patch.object(arc.gpu_bench, "status", return_value=sample(0)):
            refused(arc.app, None)
        with patch.object(arc.gpu_bench, "status", side_effect=[sample(3499), sample(4019)]):
            refused(arc.app, None)


    with patch.object(arc, "connect") as conn, patch.object(arc.time, "sleep"), patch.object(arc, "app") as identity:
        good = (121032, 0x114734b8)
        identity.side_effect = [OSError("stale handle"), good]
        arc.verify_trial("fixture", good)
        assert conn.call_count == 2
        identity.side_effect = [(120000, 1), good]
        refused(arc.verify_trial, "fixture", good)
        assert conn.call_count == 3


def run(backup=None):
    check_startup()
    folder = arc.FW / "build/arcade"
    package = folder / "arcade.arc3"
    image = package.read_bytes()
    arc.check(image)
    for index in (0, 7, 512, 520, 536, 636, 640, len(image) - 1):
        damaged = bytearray(image)
        damaged[index] ^= 1
        refused(arc.check, damaged)
    refused(arc.check, image[:-4])
    refused(arc.check, image.ljust(arc.LIMIT + 4, b"\xff"))

    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        exe = tmp / "test"
        subprocess.run(["gcc", "-O2", "-Wall", "-Werror", "-DRS3", "-DRS3_MANAGER",
                        "-DRS3_ARCADE", "-Isrc/drivers", "-Isrc/dsp",
                        "tests/test_rs3.c", "-lz", "-o", exe], cwd=arc.FW, check=True)
        files = []
        for name in ("backup-d00000.bin", "backup-e00000.bin", "internal.bin"):
            path = (backup or tmp) / name
            if backup is None:
                path.write_bytes(b"\xff" * (1 << 20))
            files.append(path)
        a, b, full = [p.read_bytes() for p in files]
        ids = (arc.CRC(a), arc.CRC(b), arc.CRC(b[-65536:]), arc.CRC(full[0x80000:]))
        subprocess.run([exe, package, *files[:2]], check=True)
        with subprocess.Popen([exe, package, *files, "--pipe"],
                              stdin=subprocess.PIPE, stdout=subprocess.PIPE) as p:
            port = Pipe(p)
            assert arc.inventory(port) == (0,) * 7
            refused(arc.stage, port, image)
            refused(arc.stage, port, image, (ids[0]^1, *ids[1:]))
            refused(arc.stage, port, image, ids, True)
            refused(arc.rpc, port, 2, 1, 1, 0, image[512:640])
            arc.stage(port, image, ids)
            assert arc.inventory(port)[:3] == (1, 1, 6)
            refused(arc.stage, port, image, ids)
            # Use a distinct payload beyond the SRAM ceiling. Never install
            # this synthetic test fixture on a device.
            larger = image.ljust(arc.LIMIT, b"\xa5")
            larger = larger[:512] + arc.descriptor(larger) + larger[640:]
            arc.stage(port, larger)
            assert arc.inventory(port)[:3] == (2, 2, 6)
            arc.stage(port, image)
            assert arc.inventory(port)[:3] == (3, 3, 6)
            arc.rpc(port, 7)
            p.stdin.close()
            assert p.wait(timeout=5) == 0
    print("ARC3 host/manager protocol, CRCs, provisioning guard, replacement and shrink OK")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--backup", type=Path)
    run(parser.parse_args().backup)
