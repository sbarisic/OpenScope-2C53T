"""Receive-only DMA bench. Run only on a verified case wiring with the B8 FPGA."""
import argparse
from pathlib import Path
import sys
import time

import serial

sys.path.insert(0,str(Path(__file__).resolve().parents[2]/"openscope_host"))
from openscope.device import Device

def idle(scope):
    if (not scope.shell("ui dump").startswith("mode=0 ") or
            "probe=0 output=0" not in scope.shell("gen status") or
            " B8 69 80" not in scope.shell("spi3 opread 0e 36 dump")):
        raise RuntimeError("Need idle B8 FPGA in Oscilloscope with GEN off")

def request(port,cmd):
    port.write((cmd+"\n").encode())
    return port.readline().decode("ascii").strip()

def sweep(port,scope,cases,log):
    idle(scope)
    for count,(mhz,lanes,blocks,mode,matrix,duty,drive) in enumerate(cases,1):
        if request(port,"status")!="LINK1 idle faults=0":
            raise RuntimeError("ESP32 not ready")
        cmd=f"run {mhz} {lanes} {blocks} {mode} {matrix} {duty} {drive}"
        line=request(port,cmd)
        print(line,file=log,flush=True)
        if not line.startswith("RATE "):
            raise RuntimeError(line)
        values=dict(field.split("=") for field in line.split()[1:])
        v={k:int(s) for k,s in values.items() if k!="head"}
        if v["err"] or v["us"]<=0 or v["blocks"]<1 or v["bytes"]!=16380*v["blocks"]:
            raise RuntimeError(line)
        ok=v["bad"]==v["errors"]==0 and blocks==v["blocks"]
        print(f'{count:2}  {v["khz"]/1000:6.3f} MHz x{lanes}  mode {mode} matrix {matrix} duty {duty} drive {drive}  '
              f'{v["blocks"]}/{blocks} blocks  {v["errors"]} bit errors  '
              + (f'{v["bytes"]/v["us"]:.3f} MB/s' if ok else "FAIL"),flush=True)
        if request(port,"status")!="LINK1 idle faults=0":
            raise RuntimeError("ESP32 did not park")
        if " B8 69 80" not in scope.shell("spi3 opread 0e 36 dump"):
            raise RuntimeError("FPGA did not park")

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--scope",required=True)
    parser.add_argument("--esp",required=True)
    parser.add_argument("--log",required=True,type=Path)
    parser.add_argument("--case",nargs=7,type=int,action="append",metavar=("MHZ","LANES","BLOCKS","MODE","MATRIX","DUTY","DRIVE"))
    args=parser.parse_args()
    cases=args.case or [(m,l,max(2,m*l),0,0,128,2) for m in (1,5,10,16,20,27,40,80) for l in (1,2)]
    scope=Device.open(args.scope,timeout=2)
    try:
        p=serial.Serial(None,115200,timeout=4,write_timeout=1)
        p.dtr=p.rts=False
        p.port=args.esp
        with p, args.log.open('a') as log:
            time.sleep(.4)
            p.reset_input_buffer()
            sweep(p,scope,cases,log)
    finally:
        scope.close()

if __name__=="__main__":
    main()
