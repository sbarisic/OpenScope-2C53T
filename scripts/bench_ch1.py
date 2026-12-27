"""One short CH1 workload per invocation. Start in USB Streaming, idle."""
import argparse
import json
from pathlib import Path
import sys
import time
from types import SimpleNamespace

from check_ch1_recording import check
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools/openscope_host"))
from openscope import stream


def trial(device, serial, directory, source, divisor, seconds):
    info=stream.capabilities(device)
    if info["mode"]!=1:
        raise ValueError("Start in idle USB Streaming")
    stem=directory/f"s{source}-d{divisor}"
    args=SimpleNamespace(seconds=seconds,range=0,source=source,divisor=divisor,
                         ac=False,rate=None,v1=False,output=stem)
    start=time.monotonic()
    status=stream.collect(device,args,info,serial)
    elapsed=time.monotonic()-start
    # Keep partial wire and index files and explicitly account for
    # incomplete trials. An unknown tail cannot qualify a rate.
    result=dict(source=source,divisor=divisor,clock=stream.CLOCK,seconds=seconds,
                elapsed=elapsed,build=info["build"],serial=serial,ok=False)
    try:
        final=check(stem.with_suffix(".jsonl"))
        result.update(final)
        if not status:
            check(stem.with_suffix(".jsonl"),True)
            # Guard against very short but internally consistent replies.
            rate=(15000000 if source==3 else stream.CLOCK)/divisor
            result["ok"]=abs(final["samples"]-seconds*rate)<=max(1024,rate*.15)
    except ValueError as exc:
        result["verification_error"]=str(exc)
    return result


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("directory",type=Path)
    p.add_argument("--port",required=True)
    p.add_argument("--seconds",type=float,default=5)
    p.add_argument("--source",type=int,choices=range(7),default=1)
    p.add_argument("--divisors",nargs="+",type=int,choices=range(2,51),
                   default=list(range(50,1,-1)),metavar="2..50")
    a=p.parse_args()
    if not 1<=a.seconds<=45 or len(set(a.divisors))!=len(a.divisors):
        p.error("Use 1..45 seconds per rate and distinct divisors")
    import serial
    dev=stream.select(a.port)
    stream.decoder()
    a.directory.mkdir(parents=True,exist_ok=False)
    failed=False
    with serial.Serial(dev.device,115200,timeout=.025,write_timeout=1) as link, \
            (a.directory/"trials.jsonl").open("x",encoding="ascii") as log:
        for d in a.divisors:
            result=trial(link,dev.serial_number,a.directory,a.source,d,a.seconds)
            log.write(json.dumps(result)+"\n")
            log.flush()
            if not result["ok"]:
                failed=True
            if not result.get("stopped"):
                break
    return int(failed)


if __name__=="__main__":
    sys.exit(main())
