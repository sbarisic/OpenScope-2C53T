# Our own FPGA design for the 2C53T

The 2C53T's FPGA (a Gowin GW1N-2) is loaded by the firmware at every boot. This
folder holds a design we wrote ourselves and the open-source build for it. It
replaces FNIRSI's bitstream, and it does things stock's doesn't:

- **Edge trigger in the FPGA.** It captures the edge you asked for. Stock fires
  on both edges and the firmware throws the wrong ones away.
- **Whole records without a trigger.** When the level misses the signal, AUTO asks
  for a record instead of reading the memory while it is being written.
- **No pause after a capture.** Stock waits about 200 ms each time.
- **Peak detect.** At slow settings it keeps the lowest and highest of every ADC
  reading, so short pulses stay visible and can trigger.
- **Averaging.** Each sample can be the mean of 64 to 4,096 ADC readings, sent with
  8 more bits, so signals smaller than one ADC count become visible.

- **Up to 125 MS/s.** A second recorder with its own clock and memory handles the
  four fastest rates, on both channels at once. `scripts/speed_bench.py` checks
  every rate on the bench. FNIRSI clocks the converters at 125 MHz too.

It is **experimental** and tested on one unit. The normal firmware still uses
stock's bitstream.

New to this? Start with the [guide](../docs/fpga_guide.md): how the hardware
works, what misled us, and ideas to pick up.

## Build

Linux x86-64. On Ubuntu 24.04:

```bash
sudo apt install git curl build-essential cmake python3-dev python3-venv libboost-all-dev libeigen3-dev
cd fpga
./setup.sh      # once: fetches and builds the pinned tools into .toolchain/
./build.sh      # simulates, builds, checks; writes out/scope.fs and out/streaming.fs
```

No Gowin software or licence is needed. The tools are Yosys, nextpnr and
[Apicula](https://github.com/YosysHQ/apicula), pinned to exact versions, with
the two patches in `patches/` that add this chip. `build.sh` runs the
testbenches beside the build and leaves no bitstream if one fails.

The pinned build produced these SHA-256 checksums for the two ASCII files.

```
30c14e83d167d7e65541ac87e9b9cfba288ee5b0ab80ea0a415e09f84ff5f45f  out/scope.fs
40fa438b60927602bba07a35fc31f5be380949090caf6b60405d21bfee767ca6  out/streaming.fs
```

For integrated USB streaming, run `make -C ../firmware guest-stream`
from this directory. Both images are embedded in that guest. During
development `./build.sh --stream-only` leaves the existing instrument
image alone and validates the streaming path. Rebuild both for release.

For an instrument-only test image:

```bash
cd ../firmware
make ownfpga-header              # copies ../fpga/out/scope.fs into a C header
make guest-ownfpga-coldtrace
```

The [guide](../docs/fpga_guide.md#try-it) covers flashing.

## What's here

| Path | |
|---|---|
| `rtl/cap3_top.v` | the design |
| `tb/` | testbench, and a stand-in for the PLL |
| `cap3.cst` | pin map |
| `tools/stock_pll.py` | copies stock's PLL settings into ours and checks the result |
| `tools/check_timing.py` | refuses a build whose clocks are too slow, whose paths went untimed, or whose data pins' registers are far from their pins |
| `clocks.sdc` | what each clock must reach |
| `tools/stockshape.py` | gives the file the exact layout of the stock image |
| `patches/`, `chipdb/` | GW1N-2 support for Apicula and nextpnr |

The build reads stock's bitstream from `fpga_bitstream/` for the PLL settings
and for the fixed configuration bits we don't understand yet.

## Registers

The firmware talks to the design over SPI, one register byte and one or two data
bytes.
Stock's own registers keep their meaning; the rest are ours.

| Write | Meaning |
|---|---|
| `01 xx` | sample rate code, see below |
| `06 xx` | bit 0: trigger source, 0 = CH1, 1 = CH2 |
| `08 cc ff` | trigger level: raw ADC code `cc`, plus bits 7..4 of `ff` in sixteenths of a code. `ff` is optional; `08 cc` alone clears the sixteenths. Only averaged samples have fractions to compare |
| `09 xx` | bits 1..0: 0 either edge, 1 rising, 2 falling. Bits 7..4: hysteresis in ADC counts, or in eighths of a count while averaging |
| `0A xx` | bit 0: peak detect. Bit 1: send records in time order. Bit 2: averaging. Changing bit 0 or 2 restarts the fill |
| `0B hh ll` | trigger position: samples from the trigger to the end of the record, even, 2 to 65534, boots 512. The trigger is at index 1024 minus this; above 1024 the record starts after the trigger. Restarts the fill |
| `0C xx` | no trigger came: fire as soon as the fill is long enough. The record is whole and held as usual, but byte 2 of its `04`/`05` reads has bit 7 set. A trigger that came first wins |
| `0F xx` | fast rates only, boots 03. Bits 0 and 1: take CH1 / CH2 on the falling clock edge |
| `0D xx` | bits 2..0: ADC clock, 0 = 12.5 MHz at the slow rates, 4 = 125 MHz always, 3 = stopped. Bit 3: raw capture. Bit 4: stock's ~200 ms pause |

Resident OpenScope uses a separate [CAN monitor](../docs/design/can_monitor.md)
image. Build with `bash fpga/build.sh --can`, then follow the monitor guide
to regenerate the compressed header and verify it against the wire bytes.
The diagnostic signature at offsets 16–17 is CA 02. Legacy guests still use
CA 01 from the instrument image, which shares the two CH1 stream banks.

While stopped (30 00), write low and high comparator thresholds to 32 and
33. Register 34 selects differential on bit 0, CH2 on bit 1 and inversion
on bit 2. Start with 30 05 for 12.5 MS/s. Opcode 31 reads a 520-byte bank.
Bytes 1–3 are C3 31 D3, 4–5 hold the little-endian sequence number, and
bit 0 of byte 6 flags ADC clipping. A short read leaves the bank pending.

- CA 01 and uncompressed CA 02 banks carry 4,096 decisions, earliest in
  the MSB of byte 8. The remaining flags and byte 7 are zero.
- CA 02 sets bit 1 of byte 6 for run coding. Bit 2 followed by byte 7
  gives a 9-bit count from 1 to 511. Each run byte has the decision in
  bit 7 and its duration minus one in bits 6–0. Durations must sum to
  4,096. Unused bytes are zero. At 512 runs or more the packed copy wins.
- CA 02 self-test (30 07) returns 55 hex throughout the body. The first
  two tags are 5555 and AAAB hex to check complementary header bits.

The instrument image reserves 30 03 and 30 01 for its boot check and
refill. These produce the ramp or a single ADC sample per group at fixed
D=12. Only the dedicated streaming image implements variable D and
averages every conversion in the group. Scope record averaging is separate.

The instrument image also accepts `30 81` for Waterfall. Use the plain
slow recorder with timebase 0E through 14 and issue `30 00` before
changing owners. This path uses the same bank tags and release handshake
as CAN. Each 512-byte body contains 256 simultaneous CH1, CH2 byte pairs
in time order. The sample divider runs across bank boundaries, independent
of the trigger. A partial read retains the same bank. A missed bank advances
the tag, allowing firmware to rebuild a contiguous FFT window.

Opcodes `04` and `05` read the two channels. With averaging on, `14` and `15` read
the fractions of those samples, in 1/256 counts; read them before the `05`, which
ends the handover. `03` reads a status, and `0E` reads
diagnostics. The header of `rtl/cap3_top.v` has the details.

## Gated CH1 edge counter

The instrument image counts rising transitions on ADC A before record
decimation. It requires the fast ADC clock (codes 00–06 or 08) and CH1
routing. On the scope, set the CH1 trigger level between the low and high
states. The comparator arms below the four-code bucket containing register
08 and fires above the bucket. An edge that never crosses both limits
will not count. Ringing may add edges. A valid zero means no qualifying
crossings. This is a threshold counter, independent of the FFT estimator.

Read `fpga counter` over the instrument shell. One gate is 2^20 ticks at
nominal 25 MHz, or 41.94304 ms. One count corresponds to about 23.84 Hz.
The MCU also reports a [rolling average](../docs/design/ch1_streaming.md#fast-ch1-and-the-frequency-counter)
with `fpga counter avg`. This uses the same physical gates and does not
change FPGA timing. Absolute accuracy also depends on the oscillator.
Diagnostic opcode 0E
returns C1 at offset 30, identical stamps at 20 and 31, and a big-endian
24-bit running total at 21–23. The low seven stamp bits increment each
gate. Bit 7 means the fast clock was enabled and the comparator bucket
stayed stable. Difference consecutive totals modulo 2^24. Reject torn
reads, missed gates and old settings. The previous oscillator loopback
counter could only measure the oscillator against itself.

## Sample rates

| Code | Rate | Recorder |
|---|---|---|
| `00`-`04` | 125 MS/s | fast |
| `05` | 62.5 MS/s (stock: 50) | fast |
| `06` | 25 MS/s | fast |
| `07` | 12.5 MS/s | slow |
| `08` | 5 MS/s | fast |
| `09`-`14` | 2.5 MS/s down to 500 S/s, as stock | slow |

The slow recorder takes every ADC reading at 12.5 MS/s from the 25 MHz
oscillator. It has peak detect, and averaging from `0B` (500 kS/s) down. The
fast one has neither. It runs on the PLL's CLKOUTD, which stock sends to the
converters; it measured 125 MHz (2026-12-19, within 0.02%). CLKOUTD3, the clock stock records with,
measured 62.5 MHz on the bench (2026-12-18): stock records on both of its edges.

Both converter clocks leave through the output register beside their pin, as
stock's do, and in antiphase: IOR1A clocks CH1, IOL5B clocks CH2. The register at
IOR1A was missing from Apicula's database; `patches/` adds it.

Before this, the design knew only codes `0D` to `12` and ran every other one at
12.5 kS/s while the firmware showed the rate it had asked for.
`scripts/test_ownfpga_rates.py` now compares the two.

## Size

The legacy streaming guest uses two independently routed configurations. The
instrument image contains the fast capture engine and CAN. The streaming
image trades fast capture for eight raw and eight encoded 512-byte banks
and four lossless predictors. The MCU reloads the FPGA over a controlled
restart when entering or leaving streaming.

| Configuration | LUTs / 2304 | Flip-flops / 1728 | Block RAMs / 4 | SPI timing | Slow clock timing |
| --- | ---: | ---: | ---: | ---: | ---: |
| Instrument | 1777 | 1059 | 4 | 83 MHz | 61 MHz |
| Streaming | 1823 | 822 | 4 | 75 MHz | 56 MHz |
| Dedicated CAN (resident only) | 378 | 240 | 2 | 91 MHz | 66 MHz |

These are routed timing estimates. The bus operates at 60 MHz. The fast
instrument clock passes at 166 MHz and the dedicated CAN design at 274 MHz against a 150 MHz timing requirement.
Diagnostic bytes 18–19 identify the active configuration. See the
[streaming contract](../docs/design/ch1_streaming.md).

The upstream design without streaming uses
1725 of 2304 LUTs (75%), 1133 of 1728 flip-flops, and all 4 block RAMs.

## Open questions

- **Carry chains.** Built with the FPGA's carry chains, the design simulates
  correctly but answers every SPI command with the same bytes on the chip.
  `build.sh` avoids them with `-noalu`. We don't know the cause.
- **The PLL's frequencies.** Our on-chip measurements weren't trustworthy, so
  only the fast recorder uses the PLL. `scripts/speed_bench.py` measures its rate
  from a known signal.

## Licence

GPL v3, like the rest of the repository. The patches apply to Apicula (MIT) and
nextpnr (ISC).
