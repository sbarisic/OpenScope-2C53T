"""Verify the actual guest binary, flash limits and both regenerated wire images."""
import argparse
import subprocess
import tempfile
from pathlib import Path
from compare_fpga_storage import pack, read_fs_bits

ROOT = Path(__file__).resolve().parents[1]
FIRMWARE = ROOT/"firmware"


def limits(length, end):
    if length > 0x080c0000-0x08007000:
        raise ValueError("CDC flash window exceeded")
    if end > 0x20037fe0:
        raise ValueError("DFU and stack reservation exceeded")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=FIRMWARE/"build-backports")
    parser.add_argument("--scope", type=Path, default=ROOT/"fpga/out/scope.fs")
    parser.add_argument("--stream", type=Path, default=ROOT/"fpga/out/streaming.fs")
    args = parser.parse_args()
    for fixture in ((0xb9001,0x20000000), (1,0x20037fe1)):
        try:
            limits(*fixture)
        except ValueError:
            continue
        raise AssertionError("oversized fixture accepted")
    image = (args.build/"firmware.bin").read_bytes()
    table = subprocess.check_output(["arm-none-eabi-objdump","-h",args.build/"firmware.elf"],text=True)
    sections = [row.split() for row in table.splitlines() if row.strip()[:1].isdigit()]
    high = max(int(r[3],16)+int(r[2],16) for r in sections if r[3].startswith("200"))
    limits(len(image),high)
    assert int.from_bytes(image[:4],"little")==0x20037fe0
    pc = int.from_bytes(image[4:8],"little")
    assert pc&1 and 0x08007000<pc<0x08007000+len(image)
    print("image",len(image),"bytes, CDC margin",0xb9000-len(image),
          "RAM margin after linker reservations",0x20037fe0-high)
    with tempfile.TemporaryDirectory() as temp:
        t = Path(temp)
        subprocess.run(["cc","-Wall","-Werror","-O2","-I",FIRMWARE/"src/drivers",
                        FIRMWARE/"tests/test_fpga_blocks.c","-o",t/"check"],check=True)
        for role, name in enumerate((args.scope,args.stream),1):
            wire = read_fs_bits(name)[0]
            encoded = pack(wire,role)
            assert image.count(encoded)==1 and wire not in image
            (t/"data").write_bytes(encoded)
            subprocess.run([t/"check",t/"data",str(role),t/"raw"],check=True)
            assert (t/"raw").read_bytes()==wire
            print(name,len(encoded),"bytes, full wire match")


if __name__=="__main__":
    main()
