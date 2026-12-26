"""Check signed complex response and amplitude for the SDR SPI simulation."""
import cmath
from pathlib import Path
import sys

x = [complex(*map(int, row.split()[1:])) for row in
     Path(sys.argv[1]).read_text().splitlines() if row.startswith('IQ ')]
if len(x) != 254:
    raise SystemExit('expected two full SDR banks')
# Reference for a 90-count cosine, 31-count LO, CIC3 R=125, Q18 shift.
gain = (cmath.sin(cmath.pi*.1)/(125*cmath.sin(cmath.pi*.1/125))).real**3
want = 90*31/2 * (125**3/2**18) * gain
def component(direction):
    return abs(sum(v*cmath.exp(-direction*2j*cmath.pi*n/10)
                   for n,v in enumerate(x[:250])))/250
positive, negative = component(1), component(-1)
if abs(positive-want) > .03*want or negative > .02*want:
    raise SystemExit(f'SDR sideband mismatch {positive=} {negative=} {want=}')
print(f'SDR tone +10 kHz {positive:.1f}, image {negative:.1f}, model {want:.1f}')
# The same +10 kHz stimulus advances by 1/25 turn at 250 kIQ/s.
x = [complex(*map(int, row.split()[1:])) for row in
     Path(sys.argv[1]).read_text().splitlines() if row.startswith('FM ')]
gain = (cmath.sin(cmath.pi*.04)/(50*cmath.sin(cmath.pi*.04/50))).real**3
want = 90*31/2 * (50**3/2**14) * gain
positive, negative = component(.4), component(-.4)
if len(x) != 254 or abs(positive-want) > .03*want or negative > .02*want:
    raise SystemExit(f'FM sideband mismatch {positive=} {negative=} {want=}')
print(f'FM tone +10 kHz {positive:.1f}, image {negative:.1f}, model {want:.1f}')
