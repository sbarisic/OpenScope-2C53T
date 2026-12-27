"""Compare reference and candidate linked Cortex-M4 routines without USB."""
from argparse import ArgumentParser
import math
from pathlib import Path
import random
import struct
from unicorn.arm_const import UC_ARM_REG_S0, UC_ARM_REG_R0
from compare_display_fft import Engine, INPUT, RESULT


def evaluate(engine, samples, frac):
    u = engine.u
    u.mem_write(INPUT, samples)
    u.mem_write(INPUT + 2048, frac)
    u.mem_write(RESULT, bytes(128))
    engine.call("scope_measure_record", INPUT, len(samples), RESULT)
    record = bytes(u.mem_read(RESULT, 128))
    engine.call("scope_measure_refine", INPUT, INPUT+2048, len(samples), RESULT)
    refined = bytes(u.mem_read(RESULT, 128))
    u.mem_write(RESULT, bytes(32))
    u.reg_write(UC_ARM_REG_S0, struct.unpack("<I", struct.pack("<f", 1250000))[0])
    engine.call("scope_freq_estimate", INPUT, len(samples), RESULT)
    hz = bytes(u.mem_read(RESULT, 16))
    return record, refined, hz, u.reg_read(UC_ARM_REG_R0)


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    args = parser.parse_args()
    ref, new = Engine(args.reference), Engine(args.candidate)
    rng = random.Random(12345)
    n = 1024
    samples = [bytes([v])*n for v in (0, 1, 128, 254, 255)]
    samples += [bytes(rng.randrange(256) for _ in range(n)),
                bytes([128]*511+[255]+[128]*512)]
    for cycles in (0.25, 2, 8, 23.75, 120, 222, 480):
        wave = [math.sin(i*2*math.pi*cycles/n) for i in range(n)]
        samples += [bytes(int(128+100*x) for x in wave),
                    bytes(255 if x > 0 else 0 for x in wave)]
    samples.append(samples[9][:512] + samples[14][512:])
    accepted = 0
    for i, buf in enumerate(samples):
        frac = bytes(rng.randrange(256) for _ in range(n))
        a, b = evaluate(ref, buf, frac), evaluate(new, buf, frac)
        # This fixed noise fixture drops back below 10% repeatedly.
        # Only the last uninterrupted rise through 90% is a real edge.
        if i == 5:
            low, high = a[0][5:7]
            start = None
            for j, (v,w) in enumerate(zip(buf,buf[1:])):
                if v < low + .1*(high-low) <= w:
                    start = j + (low+.1*(high-low)-v)/(w-v)
                if start is not None and v < low+.9*(high-low) <= w:
                    expected = j + (low+.9*(high-low)-v)/(w-v) - start
                    break
            for old, updated in zip(a[:2], b[:2]):
                assert abs(struct.unpack_from("<f",updated,36)[0]-expected)<1e-5
                assert old[:36]+old[40:] == updated[:36]+updated[40:]
            print(f"Noise rise checked independently at {expected:.6f} samples")
            assert a[2:] == b[2:]
        else:
            assert a == b, (i, [k for k in range(4) if a[k] != b[k]])
        accepted += b[-1]
    assert 0 < accepted < len(samples)
    print(f"Verified ARM records, averaged levels and spectral decisions for {len(samples)} cases ({accepted} Hz answers)")


if __name__ == "__main__":
    main()
