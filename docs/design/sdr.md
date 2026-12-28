# Standalone SDR for the FNIRSI 2C53T

For the two resident applications, see [resident layout and service](resident.md). The cache installation and switching instructions below apply only to legacy paired guests.

The receiver runs on the handheld. CH1 feeds a dedicated FPGA downconverter. The MCU handles the spectrum, waterfall, AM and FM audio, and two time decoders. The PC can query receiver status over USB. There is one tuner, so leaving the clock stops time-signal reception.

| Band Scan | Clock (firmware preview) |
| --- | --- |
| ![Full sweep from 0 to 6.25 MHz](../screenshots/sdr-scan.png) | ![ALS162 seconds and HGA22 date and time](../screenshots/sdr-clock-dual.png) |

These USB screenshots show the earlier control layout. The screenshot palette approximates the LCD colors.

## Operating the receiver

For a resident installation follow the [resident switching guide](resident.md). The following flash progress bar applies only to a legacy pair. Open **MENU → SDR** in a legacy paired instrument build. Remove all leads and the antenna before switching applications. Keep power connected. Release OK and press it again to confirm within 30 seconds. MENU cancels. The bar advances after each group of flash pages passes readback. A switch rewrites internal flash and reboots the device. Use **OpenScope** on the Radio menu to go back.

Once Radio reports **CH1 / AC coupled**, connect a passive receiving antenna to CH1. The input is AC coupled. Arrow keys move the highlight, OK opens a view and MENU goes back.

The four cells along the bottom line up with the buttons below the screen. Press a button to open its choices or run its action. In a picker, the top right shows the current value. Move the highlight with the arrows, press **OK** to apply or **MENU** to cancel. Browsing choices leaves reception running. Close the picker before changing settings from USB. Status, screenshots and FM audio remain available.

| Screen | MOVE | SELECT | TRIGGER | PRM |
| --- | --- | --- | --- | --- |
| Spectrum and waterfall | Tune step | Span | CH1 range | Listen in AM |
| AM Radio | Tune step | Volume | Filter | View spectrum |
| FM Radio | Tune step | Volume | CH1 range | Seek or cancel |
| Band Scan | Zoom | Repeat sweep | Peak snap | Tune in Spectrum |
| Clock | Time or details | — | — | Radio menu |

- **Spectrum and AM** share a frequency. Left/right tune and OK cycles steps from 1 Hz to 100 kHz, including 9 and 10 kHz. Up/down changes Spectrum span (50, 10 or 2 kHz) or AM volume. The spectrum edges show offsets from the center frequency.
- **FM** uses a nominal 87.50–108.00 MHz dial. Left/right tune, OK cycles 100, 50 and 10 kHz steps, and up/down adjusts USB audio volume. Seek looks for the next stereo pilot. Cancel returns to the starting frequency.
- **Band Scan** uses left/right to move the cursor and up/down to zoom and rescan. OK also tunes the selected frequency. MENU returns from Spectrum or AM to the survey.
- **Clock** listens to ALS162 and HGA22 together. Switching between Time and Details preserves decoding progress. Allow at least 30 seconds for HGA22 and several minutes for ALS162.
- **Settings** uses the same controls as OpenScope. Select CH1 range, peak snap, AM filter or volume with UP/DOWN. Press OK to open the choices, use the arrows to browse and press OK to apply or MENU to cancel. Choose **Save** to keep these four values on the [resident build](resident.md#saving-preferences). Open **Diagnostics** below the divider for counters including cumulative lost blocks and audio misses.

The baseband tuning ceiling is 6.25 MHz. This is the digital Nyquist limit. The analog passband still needs measurement. Strong signals outside the band can alias. Levels are relative. A sweep combines successive windows, so a short burst can be missed. The scan currently takes one transform per window. The 4,096 buckets cover the entire range even when zoomed, so high zoom exposes empty columns. Peak snapping selects the strongest nearby bin and can select noise. Increasing the ADC rate and qualifying reception up to 31.25 MHz are future work.

## Reading the clock

Open **Radio → Clock**. Both readings come from the same CH1 stream centered on 162 kHz. Each decoder maintains its own time. The three bars show decoding progress. A dash means that field is unknown. **Holdover** means the local timer is advancing an earlier reading.

### HGA22 · Hungary

The [HGA22 decoder](../../firmware/src/sdr/hga22.c) shifts the 135.6 kHz channel to baseband and processes the two FSK tones at 2,000 complex samples per second. It scores 200-baud characters with even parity and combines three consecutive time telegrams spaced ten seconds apart. **Checked** requires a valid calendar and weekday and at least two matching checksums. The first reading normally takes 21–31 seconds with continuous reception. A missing telegram or sample gap restarts collection. After 25 seconds without another accepted reading the display switches to holdover.

The decoder uses the end of the telegram as its approximate time reference. This is a display clock with uncalibrated latency. Time changes around midnight or daylight saving transitions can require three new telegrams. USB status reports the HGA22 timestamp, summer flag and cumulative burst and acceptance counts separately from the French fields.

### ALS162 · France

A carrier alone gives no time. The receiver searches for a residual frequency within ±8 Hz and uses phase modulation to align the seconds. It can show seconds while hour and minute remain unknown. A single valid frame can give tentative fields. The receiver searches for second positions at 80 Hz and measures the second pulse of each symbol with a 400 Hz complex matched filter. A parabolic fit to the timing peak locates the pulse between 80 Hz bins. The matched filter interpolates 400 Hz I/Q samples using that correction. The moving two-second carrier reference supplies local phase and amplitude. It ignores erased data windows.

On weak signals the receiver accumulates up to sixteen minutes of soft decisions. The first pass checks each field with individual minutes omitted. The minute needs one complete matching codeword or two near matches. The hour requires two complete matches unless the sequence check below supports it.

Once five frames and enough calendar and count bits are available, the decoder ranks all 1,440 possible local times. It groups legal dates from 2000 through 2099 by the number of set bits, including weekday and calendar parity. It then scores the four transmitted count bits for each group and time sequence. The best time must also win without the calendar or count bits. Close alternatives stay unresolved. An unstable minute requires a sixth frame and wider margins. The sequence check defers estimates across midnight to the independent rollover-aware time path. This is a bounded implementation of the offline ranking algorithm. It uses a moving reference instead of filtering the entire capture, and it does not use holiday flags or force a fixed frequency correction.

The search is split into 80 steps between the end of data bit 58 and the next minute. Twenty steps cover five calendar years each and sixty steps each score one minute across the 24 possible hours. At 400 samples/s the search spans 200 ms, allowing the acquisition task and queue consumer to run between steps.

Contradictory frames can withdraw a tentative value. The screen distinguishes seconds-only sync, estimated fields and verified time. The USB parity counter counts frames with any failed field parity check. It includes partial frames. A missing date does not suppress usable time fields. Only consecutive, internally consistent full frames can produce a verified date and time. The checks include BCD ranges, parity, weekday, seasonal flags, bit count and minute rollover.

The local timer advances the last decoded value while reception is unavailable or another view owns the tuner. USB status reports the age of that value. Holdover is volatile, can drift and cannot predict a seasonal change. No PC timestamp sets the clock. Weak reception can yield an incorrect estimate or no estimate at all.

The [position symbols](../../firmware/src/sdr/als_codes.h) are derived from [gr_ALS162_Receiver](https://github.com/henningM1r/gr_ALS162_Receiver/blob/34c8e6ca982308b64e51da38c3fa767f212f8a5a/python/ALS162_codes.py) under GPL-3.0.

## Legacy pair build and verification

Follow the [streaming toolchain setup](ch1_streaming.md#reproduce-the-build) first. Use separate make invocations for the two guest targets. The ordinary `guest-stream` build does not enable the launcher. Build from the repository root on Linux or WSL.

```sh
bash fpga/build.sh
bash fpga/build.sh --sdr
make -C firmware guest-instrument DISPLAY_PIPELINE=1 CAN_LISTEN=1
make -C firmware guest-sdr
python3 scripts/test_sdr.py
python3 scripts/test_sdr_client.py
python3 scripts/test_sdr_pair.py firmware/build-instrument/firmware.bin firmware/build-sdr/firmware.bin
```

The FPGA build checks tuning direction and amplitude, partial reads, sequence numbers, timing and the packed image. The host tests need NumPy, a C compiler and GNU Arm tools. To exercise a weak recording, add `--capture <directory>` to `test_sdr.py` with the original box.npz and fir.npz fixtures. The pair test checks the keypad startup in the ELF, the RAM installers in both actual images and acceptance/rejection in both directions. A host test cannot confirm antenna reception or that physical buttons work.

Both guests run at `0x08007000`. The W25Q holds copies in the two 1 MiB caches at `0xD00000` and `0xE00000`. A 44-byte descriptor at image offset 512 distinguishes the board, role, ABI, FPGA and build. The switch validates the cached copy of the running image against internal flash and validates its peer before programming. CRC detects accidental damage. Install only trusted images. Keep a verified backup of both caches and a working guest binary outside the device. Read [factory recovery](../install.md) before installation.

For an existing OpenScope CDC installation, disconnect inputs, close PC acquisition and supply stable USB power. These commands overwrite **both** caches. The first installs the launcher. The second stages the receiver without applying it. Replace SERIAL with the serial of your instrument.

```sh
python3 scripts/cdc_flash.py firmware/build-instrument/firmware.bin --stream-serial SERIAL --slot a
python3 scripts/cdc_flash.py firmware/build-sdr/firmware.bin --stream-serial SERIAL --slot b --stage-only
```

Do not attempt a second switch if either cache fails verification. If the receiver cannot return, hold MENU through a recessed RESET with USB connected. Keep MENU pressed for several more seconds until Firmware Upgrade appears. Use the factory IAP procedure with a known-good **guest** instrument image. Re-stage a matching pair before switching again.

## Broadcast FM

![FM Radio tuned to 105.40 MHz with a stereo pilot and RDS PI C023](../screenshots/sdr-fm.png)

Open **Radio → FM Radio**. The first dial setting is 105.40 MHz (5,400 kHz alias). Tune manually for mono stations. Seek tests the 100 kHz grid for a persistent 19 kHz pilot and mutes audio during the search. If no pilot qualifies in one sweep the previous dial setting returns. FM audio goes to the PC only. The handheld piezo stays silent. The stereo pilot indicates reception, and playback is mono.

The dial folds a nominal frequency around multiples of 12.5 MHz. For example, 92.90, 94.60, 105.40 and 107.10 MHz all select the same samples. The analog input attenuates VHF, and strong signals can overlap. Near 0 or 6.25 MHz the two sidebands can fold onto one another. The receiver flags these edges. A pilot identifies stereo modulation, not a particular broadcaster. The RDS decoder looks for repeated programme identification (PI) and an eight-character ASCII service name (PS). Weak or disturbed reception can leave either field blank.

Update the resident **sdr** FPGA component first and **radio** second, using a complete matching set for each step. The sixth D0 byte advertises wide mode. The original D0 prefix and modes remain compatible with earlier Radio builds. With a legacy FPGA the FM screen prompts for an update.

### Windows listening

Close other serial clients and open the handheld Radio menu. Run from the repository root with the receiver's USB serial number.

```powershell
python -m pip install pyserial numpy scipy sounddevice
python scripts/fm_radio.py --serial SERIAL
```

The player selects FM if needed and follows handheld tuning. The PC slider adjusts local gain independently of the handheld volume. A handheld volume of zero sends silence. Close the window to release the port. The receiver stays tuned.

Each `sdr audio` request pulls 2,500 little-endian signed 16-bit mono samples at 50 kHz. A DATA header gives the CRC, audio epoch, first sample index, dial in kHz, pilot score, PI and receiver volume. The 5,000-byte body terminates in a short packet. No status flush is needed. The 8,192-sample rolling buffer discards the oldest samples if the reader falls behind. A new epoch clears PC filter history. The player rejects the pilot and converts audio to 48 kHz with a continuous 24/25 polyphase filter. It buffers three packets before playback.

## Receiver data path

CH1 → 12.5 MS/s ADC → 32-bit NCO and quadrature mixer → third-order CIC ÷125 → 100,000 signed I/Q pairs/s → SPI3 → MCU.

FM alone uses D1 mode 5, CIC ÷50 and 250,000 signed I/Q pairs/s. The phase difference between consecutive pairs feeds the pilot detector, differential biphase RDS decoder and mono path. The mono path applies 50 µs de-emphasis, three moving-average stages, 5:1 decimation and DC removal before USB delivery. FM borrows the inactive display and clock storage for a 95-block input queue and the audio ring.

The FPGA uses four 512-byte banks. Each starts with a little-endian 32-bit tag (generation in bits 31–24, clipping in bit 23, sequence in bits 22–0), followed by 127 little-endian signed 16-bit I,Q pairs. D0 identifies the receiver, D1 tunes and D2 reads a complete bank. Old generations are discarded. A gap resets DSP history. The clock branch decimates to 400 complex samples/s and the AM branch produces 8 kHz mono. The 2,048-point FFT uses the central half of the spectrum for display.

## USB diagnostics and remote control

Install pyserial and Pillow for the PC utility. It requests SDR identity before changing a view. A remote command cannot enter the installer or confirm a local prompt.

```sh
python scripts/sdr.py --serial SERIAL status
python scripts/sdr.py --serial SERIAL view spectrum
python scripts/sdr.py --serial SERIAL tune 162000
python scripts/sdr.py --serial SERIAL span 2000
python scripts/sdr.py --serial SERIAL screen -o spectrum.png
python scripts/sdr.py --serial SERIAL iq -o samples.iq
python scripts/sdr.py --serial SERIAL view clock
# After one second of reception, save overlapping 400 Hz trace packets
python scripts/sdr.py --serial SERIAL --seconds 12 -o clock.trace trace
# After at least four seconds of continuous reception
python scripts/sdr.py --serial SERIAL baseband -o clock.f32
```

Send one ASCII command per line, prefixed with `sdr `. The utility supplies that prefix. Replies are a status ending in the cache line, an ERR line or a DATA header followed by binary bytes. Status reports the requested center and the epoch applied by the producer. Poll until the new epoch is active and blocks are advancing after tuning. Screenshots show the last rendered display with a 16-color approximation. The physical display uses RGB565. The cumulative `pixels` counter measures pixels submitted to the LCD and wraps at 32 bits. The Radio menu draws all seven tiles on entry and updates only the two affected tiles on selection. A stable menu should keep the same pixel count even while USB status is polled.

| Command | Values or result |
| --- | --- |
| `view` | home, spectrum, am, fm, scan, clock, settings |
| `audio` | FM only. One 50 ms packet for the live player. |
| `dial`, `seek` | FM only. Set dial in kHz (87500–108000) or toggle seek. `center` is the actual digital tune in Hz. `pilot` scores 0–8 with lock at 5. `mr` measures pilot deviation in milliradians per sample, `pcm` counts audio samples generated in the current run, `pi` and `ps` report RDS. |
| `status` | Tuning, transfer counters, key scans, receiver lock, time, cache IDs. Ignore zero time if both estimated and verified are zero. |
| `tune`, `span` | 1–6,249,999 Hz in Spectrum or AM. Spectrum span 50000, 10000 or 2000 Hz. |
| `range`, `volume`, `filter` | 0–9, 0–10, 0–2 respectively |
| `cursor`, `zoom`, `snap`, `pick` | Frequency in the scan, zoom 0–7, snap 0 or 1, select from completed scan |
| `screen` | 16 RGB565 little-endian colors then 320×240 packed indices, left pixel in high nibble |
| `bins` | 320 relative levels from the latest Spectrum row. The rate field gives span in Hz. |
| `iq` | 32 consecutive banks without tags, 4,064 complex pairs, signed little-endian int16 at 100 kS/s or 250 kS/s on FM |
| `history` | Clock only. Same prefix as `symbols` plus 15 pairs of little-endian u32 values giving the boundary tick (ms) and sequence identifier for each row. 3,736 bytes total. |
| `profile` | Clock only. Schedule a full 16-row search for timing. Empty rows count as zero. Results are discarded. A real frame preempts a pending benchmark. |
| `symbols` | Clock only. Four little-endian u32 values give the epoch, total completed frames, stored rows and tick in ms. Then 15 rows of 60 float32 soft decisions, oldest first, zero-padded. Excludes the row in progress. |
| `baseband` | Latest four seconds in Clock, 1,600 complex pairs of little-endian float32 at 400 S/s |

A DATA header gives byte count, hexadecimal CRC-32, epoch, center in Hz, rate and first sequence (for raw I/Q). The client follows a snapshot request with a status query to flush full USB packets and verifies the length and CRC. Snapshot memory is separate from the live input ring. A retune or gap invalidates an in-progress raw capture. There is no continuous USB subscription or Windows GUI in this version.

To investigate a wrong estimate without waiting for it to repeat, save the recent symbol rows with `python scripts/sdr.py --serial SERIAL -o rows.bin history` while the clock is still open. Replay with `python scripts/test_sdr.py --symbols rows.bin` on a host with a C compiler. A value of -1 indicates an unresolved field. Replay starts a new group when the sequence identifier changes or the interval is outside 58–62 seconds. Older `symbols` dumps cannot signal such breaks and assume consecutive minutes.

FM uses 95 queued banks and reports the peak per-bank processing time in `slice_us`. In Clock the counter `frames` counts all completed rows in the current Clock session, `kept` counts the last 15 stored rows and `window` counts consecutive rows used in ranking (up to 16 including the row being committed). Losing synchronization clears only the working sequence. Leaving Clock, restarting or reconfiguring the receiver starts a new session. The status includes the sequence ID (`run`), completed searches (`ranks`), diagnostic searches (`profiles`), peak queue occupancy (`queue`, capacity 31 blocks) and longest observed search step (`slice_us`, including preemption). The replay starts with empty history and cannot certify a complete frame because the snapshot omits marker continuity.

### ALS162 trace format

Each saved record starts with the little-endian length and CRC32 of the payload (two u32). The payload is 3908 bytes. The first 13 u32 fields are epoch, first sample index, tick, frames, rejected frames, parity errors, window length, usable bits, instability, signed drift and three field evidence ticks. Four float32 values follow for the best and runner-up sync scores and the minute and hour margins. The next 60 float32 values hold soft symbols from the preceding row. The last 3600 bytes contain 400 complex samples, each two float32 values and one flag byte. Bit 0 marks clipping and bit 1 marks missing or settling input. Use `scripts/sdr.py:trace_samples` to validate the CRC and skip overlaps. Keep missing intervals and epoch changes separate.

## Hardware checks

[Listen to the isolated pilot and inspect the six tuning intervals](../validation/fm/README.md).

The FM bench run used CH1 with a passive cable. At the 105.40 MHz dial setting the 5.400 MHz alias produced a stereo pilot and PI C023. The receiver delivered 150 consecutive CRC-checked 50 ms audio packets with no missing samples. The receiver counters stayed at zero gaps and drops through screenshot readback. Separate checks covered mute, seek from 105.30 MHz and switching between Clock (100 kIQ/s) and FM (250 kIQ/s). The PS name has passed a synthetic test only.

The standalone receiver passed both startup ramp banks, a live 162 kHz carrier and second-position lock, and screenshot, spectrum, I/Q and baseband readback. Short bench checks covered 50/10/2 kHz spans, the full sweep, cursor zoom, peak selection and AM playback counters. Check intelligibility on a known AM station separately. A weak signal can take several minutes to resolve. A locked second marker by itself does not verify the date or minute.

The legacy bench launcher used instrument revision `5fc7cf4`. The [resident build](resident.md) includes the optional meter interlock. The Radio menu writes only the old and new selections when moving the highlight. Two USB snapshots of the idle menu 2.7 seconds apart returned identical pixels and an unchanged LCD write counter.

On the earlier build the queue overran by four blocks at the observed minute boundary. On the revised receiver, five timing probes exercised the 16-row search loop, including two with live position lock. There were no dropped blocks. Queue depth peaked at 15 of 31 blocks during the probes, then reached 24 by the first partial frame boundary with no gaps. The longest observed search slice took 2.613 ms. These probes included zero-filled empty slots and did not publish results. Longer live reception remains a separate check.

Both boxcar and FIR versions of the same six-minute CH1 recording gave a tentative 25 December 2026 at 23:31 after five completed frames. The PC analysis inferred the initial 23:26 announcement by counting back. Neither recording path produced a verified frame sequence. These are two processing paths for one capture. Separate tests cover an earlier wrong minute, a false hour from near matches, midnight rollover and synthetic full verification. Live verification with the passive CH1 cable remains open.
