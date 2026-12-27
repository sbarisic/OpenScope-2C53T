#!/usr/bin/env python3
"""Audit one GNU Arm build. Pass the .elf beside its .bin and .map."""
import argparse
from bisect import bisect_right
from collections import defaultdict
from dataclasses import asdict, dataclass
from hashlib import sha256
import json
from pathlib import Path
import re
import struct
import subprocess
import zlib

from fs2header import read_fs_bits

ROOT = Path(__file__).resolve().parents[1]
HEADER = ROOT / "firmware/src/drivers"
SOURCES = {
    "stream": (ROOT / "fpga/out/scope.fs", "openscope-instrument"),
    "bitmap": (ROOT / "fpga/out/streaming.fs", "openscope-stream"),
    "debugclk": (ROOT / "firmware/fpga/debugclk_hw_top.fs", "debugclk_hw_top"),
    "own": (HEADER / "fpga_bitstream_own.h", "openscope-scope"),
    "stock": (ROOT / "fpga_bitstream/scope_bitstream_2c53t_v120.fs", None),
}


def payload(kind):
    path, label = SOURCES[kind]
    if path.suffix == ".fs":
        data = read_fs_bits(path)[0]
    else:
        source = path.read_text(encoding="utf-8")
        array = source.split("fpga_h2_cal_table[", 1)[1].split("};", 1)[0]
        data = bytes.fromhex(" ".join(re.findall(r"0x([0-9a-fA-F]{2})", array)))
        if sha256(data).hexdigest() != re.search(r"sha256: (\w+)", source)[1]:
            raise ValueError(f"{path}: stale header digest")
    if len(data) != 115638 or data[22:32] != bytes.fromhex("a5c3060000000120681b"):
        raise ValueError(f"{path}: wrong length, sync or GW1N-2 ID")
    return data, label


@dataclass(frozen=True)
class Symbol:
    addr: int
    size: int
    name: str
    section: str
    owner: str


def duplicates(symbols, raw, base):
    """Only live objects. Coalesce aliases, skip padding and intra-object runs."""
    groups = defaultdict(list)
    unique = {}
    for sym in symbols:
        if sym.section in (".rodata", ".fast", ".text") and sym.size >= 16:
            unique.setdefault((sym.addr, sym.size), sym)
    for sym in unique.values():
        off = sym.addr - base
        data = raw[off:off + sym.size]
        if len(data) == sym.size and len(set(data)) >= 3:
            # Dict bytes keys compare actual contents even on a hash collision.
            groups[sym.section == ".rodata", data].append(sym)
    seeds = {}
    for (readonly, data), items in groups.items():
        first = items[0]
        if len(items) > 1:
            yield dict(match="object" if readonly else "code-review",
                       bytes=len(data), sha256=sha256(data).hexdigest(),
                       potential=len(data) * (len(items) - 1) if readonly else 0,
                       symbols=list(map(asdict, items)))
        if not readonly or len(data) < 128:
            continue
        # Probe each byte against prior objects' 64-byte aligned seeds.
        # Any 128-byte overlap contains a complete seed. Extend both ways.
        i = 0
        while i <= len(data) - 64:
            other = seeds.get(data[i:i+64])
            if not other:
                i += 1
                continue
            sym, src, j = other
            lo, hi = 0, 64
            while i+lo and j+lo and data[i+lo-1] == src[j+lo-1]:
                lo -= 1
            while i+hi < len(data) and j+hi < len(src) and data[i+hi] == src[j+hi]:
                hi += 1
            if hi-lo >= 128:
                yield dict(match="subrange-review", bytes=hi-lo, potential=0,
                           offsets=[j+lo, i+lo], symbols=[asdict(sym), asdict(first)])
            i += hi
        for j in range(0, len(data)-63, 64):
            seed = data[j:j+64]
            if len(set(seed)) >= 8:
                seeds.setdefault(seed, (first, data, j))


def owners(link_map):
    live = link_map.split("Linker script and memory map", 1)[1]
    matches = re.finditer(r"^ +(?:\.\S+\s+)?(0x\w+) +(0x\w+) +(\S+\.o(?:\))?) *$", live, re.M)
    return sorted((int(m[1], 16), int(m[2], 16), m[3]) for m in matches)


def inspect(elf):
    raw = elf.with_suffix(".bin").read_bytes()
    obj = elf.read_bytes()
    ranges = owners(elf.with_suffix(".map").read_text(errors="replace"))
    starts = [r[0] for r in ranges]
    dump = subprocess.check_output(["arm-none-eabi-objdump", "-h", "-t", elf], text=True)
    sections = {}
    symbols, addresses = [], {}
    image = bytearray([0xff]) * len(raw)
    base = None
    lines = dump.splitlines()
    for i, line in enumerate(lines):
        cols = line.split()
        if len(cols) == 7 and cols[0].isdigit() and cols[1].startswith("."):
            flags = lines[i+1]
            if "ALLOC" not in flags:
                continue
            n, addr, load, off = (int(s, 16) for s in cols[2:6])
            sections[cols[1]] = dict(size=n, addr=addr, load=load)
            if "LOAD" in flags and n:
                if base is None:
                    base = load
                start = load - base
                if start < 0 or start+n > len(raw):
                    raise ValueError("load section outside binary")
                image[start:start+n] = obj[off:off+n]
            continue
        if not re.match(r"^[0-9a-f]{8} ", line) or len(cols) < 4 or not re.fullmatch(r"[0-9a-f]{8}", cols[-2]):
            continue
        addr, section, size, name = int(cols[0], 16), cols[-3], int(cols[-2], 16), cols[-1]
        addresses[name] = addr
        if size and section in sections and ("O" in cols or "F" in cols):
            k = bisect_right(starts, addr) - 1
            owner = ranges[k][2] if k >= 0 and addr < starts[k] + ranges[k][1] else "unknown"
            symbols.append(Symbol(addr, size, name, section, owner))
    if raw != image or base is None or max(s["load"] + s["size"] for s in sections.values()
                                          if s["load"] < 0x08100000) != base + len(raw):
        raise ValueError("ELF and binary disagree")
    return raw, base, sections, symbols, addresses


def check_payload(raw, base, data, label, symbols, addresses, copies=1, array="fpga_h2_cal_table", descriptor="fpga_payload"):
    retained = [s for s in symbols if s.name == array]
    if raw.count(data) != copies or len(retained) != copies:
        raise ValueError(f"expected {copies} {label or 'stock'} FPGA image(s)")
    if not copies:
        return
    sym = retained[0]
    if (sym.addr != base + raw.index(data) or sym.size != len(data)
            or Path(sym.owner).name != "fpga_payload.o"):
        raise ValueError(f"incorrect FPGA owner or extent: {sym}")
    ptr = addresses[descriptor] - base
    if struct.unpack_from("<II", raw, ptr) != (sym.addr, len(data)):
        raise ValueError("incorrect payload descriptor")
    if label and not raw.startswith(label.encode() + b"\0", addresses["fpga_payload_name"] - base):
        raise ValueError("incorrect USB payload label")


def check_boot_assets(raw, base, symbols, addresses):
    """Verify the actual linked streams, independent of zlib encoder version."""
    from boot_asset import payload as source
    sizes = {}

    def unpack(name, expected):
        found = [s for s in symbols if s.name == name]
        if len(found) != 1:
            raise ValueError(f"expected exactly one {name}")
        pos = found[0].addr - base
        data = raw[pos:pos + found[0].size]
        if not data or raw.count(data) != 1:
            raise ValueError(f"missing or repeated asset {name}")
        reader = zlib.decompressobj(-15)
        decoded = reader.decompress(data, expected + 1)
        if len(decoded) != expected or not reader.eof or reader.unused_data:
            raise ValueError(f"invalid length or trailing data in {name}")
        sizes[name] = len(data)
        return decoded

    if "splash_packed" in addresses:
        original = source(ROOT / "firmware/src/ui/splash_image.h", False)
        if original in raw or unpack("splash_packed", len(original)) != original:
            raise ValueError("splash changed or retained in two formats")
    if "can_image_0_packed" in addresses or "can_image_1_packed" in addresses:
        can = unpack("can_image_0_packed", 65536) + unpack("can_image_1_packed", 115638 - 65536)
        header = (HEADER / "can_payload.h").read_text(encoding="utf-8")
        digest = re.search(r"Source SHA256\s+\* ([a-f0-9]{64})", header)
        if not digest or can in raw or sha256(can).hexdigest() != digest[1]:
            raise ValueError("CAN image changed or retained in two formats")
    if sizes:
        for name in ("twiddleCoef_2048", "armBitRevIndexTable2048", "twiddleCoef_rfft_4096"):
            if name in addresses:
                raise ValueError(f"compact resident build retained redundant {name}")
    return sizes


def audit(elf, kind=None):
    raw, base, sections, symbols, addresses = inspect(elf)
    report = dict(sha256=sha256(raw).hexdigest(), bytes=len(raw), base=base, sections=sections)
    if kind == "resident":
        from resident import region, SP, seal, MAP, read_fs_bits
        role = 0 if base==region(0)[0] else 3
        end = sections["._user_heap_stack"]
        margin = SP - end["addr"] - end["size"]
        if (base!=region(role)[0] or margin<0 or (not role and addresses["_efast"]>0x08020000)
                or addresses["running_app"]!=base+512 or
                struct.unpack_from("<II",raw)!=(SP,addresses["Reset_Handler"]|1)):
            raise ValueError("resident vector, header or memory boundary")
        seal(role,raw)
        if role == 0:
            report["boot_assets"] = check_boot_assets(raw, base, symbols, addresses)
        for stem in ("scope","streaming","sdr"):
            if read_fs_bits(ROOT/"fpga/out"/(stem+".fs"))[0] in raw:
                raise ValueError("resident guest embeds FPGA data")
        for sym,i in ([("fpga_payload",4)] if role else [("fpga_payload",1),("fpga_stream_payload",2)]):
            if struct.unpack_from("<II",raw,addresses[sym]-base)!=(region(i)[0]+128,115638):
                raise ValueError("resident payload descriptor")
        report.update(selection=MAP[role][0],slot_free=region(role)[1]-len(raw),ram_free_below_handoff=margin)
    elif base == 0x08007000:
        end = sections["._user_heap_stack"]
        margin = 0x20037FE0 - end["addr"] - end["size"]
        report.update(slot_free=757760-len(raw), ram_free_below_handoff=margin)
        if margin < 0 or addresses["_efast"] > 0x08020000 or len(raw) > 757760:
            raise ValueError("guest exceeds stack, hot-code or slot boundary")
        if struct.unpack_from("<II", raw) != (0x20037FE0, addresses["Reset_Handler"] | 1):
            raise ValueError("guest vector mismatch")
    if kind and kind!="resident":
        data, label = payload("stock" if kind == "none" else kind)
        check_payload(raw, base, data, label, symbols, addresses, int(kind != "none"))
        if kind == "stream":
            second, _ = payload("bitmap")
            if second == data:
                raise ValueError("the two FPGA images must be different")
            check_payload(raw, base, second, None, symbols, addresses,
                          array="fpga_bitmap_bytes", descriptor="fpga_stream_payload")
            report["streaming_sha256"] = sha256(second).hexdigest()
        elif "fpga_stream_payload" in addresses:
            raise ValueError("streaming payload in another target")
        report.update(selection=kind, payload_sha256=sha256(data).hexdigest() if kind != "none" else None)
        for name in ("fuse_tables", "fuse_type_names", "font_ascii_map"):
            if sum(s.name == name for s in symbols) > 1:
                raise ValueError(f"duplicate {name}")
        for s in symbols:
            if s.name.startswith(("twiddleCoef", "armBitRevIndexTable")) and s.name not in (
                    "twiddleCoef_2048", "twiddleCoef_rfft_4096", "armBitRevIndexTable2048"):
                raise ValueError(f"unneeded CMSIS table {s.name}")
    report["findings"] = list(duplicates(symbols, raw, base))
    report["ram"] = [asdict(s) for s in sorted(symbols, key=lambda a: -a.size)
                     if 0x20000000 <= s.addr < 0x20038000]
    return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("--expect", choices=[*SOURCES, "none","resident"])
    args = parser.parse_args()
    print(json.dumps(audit(args.elf, args.expect), indent=2))
