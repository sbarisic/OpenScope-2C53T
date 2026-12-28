"""Offline release checks. No serial port access, even if a device is attached."""

import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
import zlib

import rs3 as r
import rs3_usb as usb
import test_ramfunc_isolated as ram

OUT = r.FW / "build-rs3"


def symbols(role):
    path = r.FW / f"build-rs3-{role}" / "firmware.elf"
    text = subprocess.check_output(["arm-none-eabi-nm", "--defined-only", path], text=True)
    return {s[2]: int(s[0], 16) for line in text.splitlines() if len(s := line.split()) == 3}


def check_sections():
    # Reject accidental hard/soft float ABI mismatches and RAM overlays.
    for role in ("manager", "scope", "library", "radio", "can"):
        elf = r.FW / f"build-rs3-{role}" / "firmware.elf"
        attrs = subprocess.check_output(["arm-none-eabi-readelf", "-A", elf], text=True)
        assert "Tag_ABI_VFP_args: VFP registers" in attrs, role
        sections = subprocess.check_output(["arm-none-eabi-size", "-A", elf], text=True)
        end = 0x20000000
        for line in sections.splitlines():
            cols = line.split()
            if len(cols) != 3 or not cols[2].isdigit():
                continue
            name, size, base = cols[0], int(cols[1]), int(cols[2])
            if not size or not 0x20000000 <= base < 0x20100000:
                continue
            if role == "library":
                assert name == ".bss" and 0x20037A00 <= base and base + size <= 0x20037DC0
            else:
                assert base + size <= r.STACK, (role, name)
                end = max(end, base + size)
        if role == "library":
            assert not subprocess.check_output(["arm-none-eabi-nm", "-u", elf])
            names = subprocess.check_output(["arm-none-eabi-nm", elf], text=True).splitlines()
            assert {s[2] for line in names if len(s := line.split()) == 3 and s[1] in ("b", "B")} == {
                "current_theme_id",
                "font_band",
                "panel",
            }
        else:
            print(role, "RAM margin after linker reservations", r.STACK - end)


def check_manager():
    path = r.FW / "build-rs3-manager/firmware.bin"
    data = path.read_bytes()
    sp, pc = struct.unpack_from("<II", data)
    assert sp == r.STACK and pc & 1
    assert r.BASE["manager"] <= pc < r.BASE["entry"] + len(data) <= r.BASE[5]
    assert set(data[4096 : r.BASE["manager"] - r.BASE["entry"]]) == {255}
    assert len(data) < 0xC0000 - 0x7000
    syms = symbols("manager")
    assert pc == syms["Reset_Handler"] + 1
    assert not {"theme_get", "lcd_init", "rs_bind", "fpga_init", "running_app"}.intersection(syms)
    # GCC 13 derives the KEYR address from the nearby status register.
    # Require the exact ELF installer and walk the actual release bytes.
    report = ram.check_raw_bin(data, registers=ram.KEYR_ADDRS + (0x4002200C, 0x4002204C))
    assert report.walked and not report.violations and report.installer == syms["fwl_ram_install"]
    assert report.functions and report.edata <= r.STACK
    print("Bootstrap", len(data), "bytes with erased gap, RAM functions checked", len(report.functions))
    return data


def check_images():
    names = [
        s[7:-1]
        for s in (r.FW / "src/drivers/rs3_exports.def").read_text().splitlines()
        if s.startswith("RS_API(")
    ]
    lib = symbols("library")
    for addr, name in zip(
        (512, 544, 576, 608, 704, 736, 768),
        ("small", "medium", "large", "ascii_map", "xlarge", "huge", "unit"),
    ):
        assert lib["font_" + name] == r.BASE[5] + addr
    for i in r.ORDER:
        data = (OUT / "set" / (r.NAME[i] + ".rs3")).read_bytes()
        r.check(i, data)
        if i == 5:
            assert list(struct.unpack_from(f"<{len(names)}I", data, 144)) == [lib[n] | 1 for n in names]
        if i in r.APP:
            sym = symbols(r.NAME[i])
            assert sym["_estack"] == r.STACK and sym["running_app"] == r.BASE[i] + 512
            assert sym["font_small"] == r.BASE[5] + 512
            assert not {"fwl_ram_install", "can_image_0_packed"}.intersection(sym)
            assert ("cm_store" in sym) == (i == 6)
            if i == 0:
                assert sym["_efast"] <= 0x08020000
            else:
                hot = ["DMA1_Channel1_IRQHandler", "PendSV_Handler", "xTaskGetTickCount"]
                if i == 3:
                    hot += [
                        "fm_sample",
                        "radio_read",
                        "spi3_receive_body",
                        "radio_gap",
                        "usb_debug_raw_write",
                        "usbd_irq_handler",
                        "arm_cfft_f32",
                    ]
                else:
                    hot += ["cr_bank", "cl_poll", "cl_ready_irq", "EXINT0_IRQHandler", "span"]
                for name in hot:
                    assert 0x20000000 <= sym[name] < sym["_edata"], (r.NAME[i], name)
        # Reject malformed images regardless of where a byte was lost.
        for bad in (data[:-1], bytes([data[0] ^ 1]) + data[1:], data[:-2] + bytes([data[-2] ^ 1, data[-1]])):
            try:
                r.check(i, bad)
            except ValueError:
                continue
            raise AssertionError("bad package accepted")


def check_console():
    seq = 0x456789AB
    f = usb.frame("info", 0, seq).strip()
    assert len(f) == 30 and int(f[-8:], 16) == zlib.crc32(f[:-8])
    reply = b"!3456789ab1234567802OK"
    reply += f"{zlib.crc32(reply):08x}".encode()
    assert usb.parse(reply, seq, 0) == (0x12345678, "OK")
    for b, n, s in ((reply, seq, 7), (reply, seq + 1, 0), (reply[:-1], seq, 0)):
        try:
            usb.parse(b, n, s)
        except ValueError:
            continue
        raise AssertionError("bad response accepted")
    assert len(usb.message(2, 1, 255, 1, bytes(1024))) == 2089
    return f


def main():
    if not __debug__:
        raise RuntimeError("assertions required")
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--cache", nargs=2, type=Path, required=True, metavar=("SLOT_A", "SLOT_B"))
    args = p.parse_args()
    subprocess.run([sys.executable, r.ROOT / "scripts/rs3.py", "verify"], check=True)
    check_sections()
    data = check_manager()
    check_images()
    f = check_console()
    settings = OUT / "check-settings"
    subprocess.run(
        [
            "gcc",
            "-O2",
            "-Wall",
            "-Wextra",
            "-Werror",
            "-DRS3",
            "-Isrc/drivers",
            "-Isrc/ui",
            "tests/test_menu_store.c",
            "-o",
            settings,
        ],
        cwd=r.FW,
        check=True,
    )
    subprocess.run([settings], check=True)
    exe = OUT / "check"
    subprocess.run(
        [
            "gcc",
            "-O2",
            "-Wall",
            "-Werror",
            "-DRS3",
            "-DRS3_MANAGER",
            "-Isrc/drivers",
            "-Isrc/dsp",
            "tests/test_rs3.c",
            "src/drivers/boot_asset.c",
            "-lz",
            "-o",
            exe,
        ],
        cwd=r.FW,
        check=True,
    )
    subprocess.run(
        [exe, *args.cache, *(OUT / "set" / (r.NAME[i] + ".rs3") for i in range(8)), f.decode()], check=True
    )
    files = sorted((OUT / "set").glob("*.rs3"))
    # Fail before blessing stale packages left over from an older link.
    for i in (*r.APP, 5):
        binary = (r.FW / f"build-rs3-{r.NAME[i]}" / "firmware.bin").read_bytes()
        assert (OUT / "set" / (r.NAME[i] + ".rs3")).read_bytes() == r.seal(i, binary), r.NAME[i]
    assert len(files) == 8
    bootstrap = OUT / "APP_2C53T_RS3.bin"
    bootstrap.write_bytes(data)
    (OUT / "SHA256SUMS").write_text(
        "".join(
            f"{hashlib.sha256(path.read_bytes()).hexdigest()}  {path.relative_to(OUT).as_posix()}\n"
            for path in [bootstrap, *files]
        )
    )
    manifest = []
    for i in r.ORDER:
        image = (OUT / "set" / (r.NAME[i] + ".rs3")).read_bytes()
        manifest.append(
            dict(
                id=i,
                name=r.NAME[i],
                mask=1 << i,
                base=r.BASE[i],
                capacity=r.SIZE[i],
                used=len(image),
                abi=r.ABI[i],
                sha256=hashlib.sha256(image).hexdigest(),
                wire_sha256=hashlib.sha256(r.check(i, image)).hexdigest() if i in r.FPGA else None,
            )
        )
    (OUT / "manifest.json").write_text(json.dumps(dict(layout=3, roles=manifest), indent=2) + "\n")
    print("Verified", bootstrap)


if __name__ == "__main__":
    main()
