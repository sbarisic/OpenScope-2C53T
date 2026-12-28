# Resident firmware generation 3

RS3 runs OpenScope, SDR and CAN Monitor on one 2C53T. Only one application runs at a time. OpenScope owns the instrument and USB Streaming designs. SDR and CAN have separate vector tables, RAM layouts and FPGA packages. See the [generated flash map](rs3_map.md) for addresses and update masks.

**Experimental migration from [RS2](resident.md).** Use this procedure only on the 1 MiB flash, 224 KiB RAM 2C53T with a known working RS2 installation, both cache backups and stable USB power. A factory install replaces the lower application. The new manager can recover independently of the three apps, but replacing the manager itself still requires the factory updater. Keep the PC recovery set.

## Using the handheld

- Power up into OpenScope. Its startup preference selects Meter or Oscilloscope. MENU offers CAN Monitor, USB Streaming and SDR. Finish recording and turn GEN off before switching.
- Enter SDR with the usual local confirmation. Select OpenScope in the Radio menu to return. Exit CAN to the instrument picker. Expect a restart and USB reconnection on each change.
- Open **System settings** from OpenScope Settings, Radio Settings or SAVE in CAN. Pick a theme, key volume or alert volume with OK. Save commits the changes. Back discards an unsaved preview. Radio listening volume remains separate.
- A software switch carries the theme and battery history in retained RAM. For the first 30 seconds the displayed percentage blends from the last visible value toward the new reading. A low-battery flag or a reading at or below 5% bypasses smoothing. The previous runtime is provisional while two new 30-second windows establish the new load. On USB, the discharge estimate is unavailable. Voltage and low-battery decisions always use fresh readings. A cold boot discards the handoff.

## Architecture

The fixed entry and manager have their own recovery USB code. A normal switch writes a one-use request, its complement and checksum to reserved SRAM. After validating the reset reason and package set the manager starts the selected vector table. Each client configures the FPGA from internal flash using the shared decoder and its own scratch space. Normal switching writes neither internal flash nor external cache records.

The [service directory](../../firmware/src/drivers/rs3_exports.def) at library offset 128 exports 31 calls through fixed Thumb slots. Append only. ABI 1 uses the Cortex-M4 hard-float calling convention. The six font descriptors, character map, themes, text, softkeys, battery math, system menu, mixer, command lookup and unpacker are common. The application supplies LCD and formatting callbacks. Each boot zeroes the library workspace before binding. The library uses 520 bytes of zero-initialized RAM. The manager has its own decoder to validate packages with a missing library.

Each app owns its interrupts, DMA, ADC sampling, scheduler, flash operations and USB transport. CAN uses the existing 520-byte bank geometry. Its receiver, DMA and scheduler hot paths run in RAM. The Radio RAM copy includes DMA, USB completion, FFT kernels and FM processing. The 16,384-byte SDR twiddle table and 7,616-byte bit reversal table remain local. The compact oscilloscope FFT uses different indexing. No FFT table substitution is assumed safe on the receiver.

Settings retain the OSC2 prefix, tagged per-app preferences, guard reserve, full-charge reference and audio records. RS3 appends startup and display quality changes as a two-bit boot preference. A full, foreign or damaged page can refuse a save. The firmware never erases a populated page for compaction. Older readers may reject the new tag, so keep the original settings backup for downgrade. A theme and volume save spans two records and can be interrupted between them.

## Build and rehearse

Use the [Linux build environment](ch1_streaming.md#reproduce-the-build), GCC 13, host GCC, zlib development headers and Python 3. Run from the repository root. Start with a matched set of five verified RS2 packages, both complete external flash caches, the old IAP-compatible lower image and readbacks of internal flash, settings and calibration. Store these locally, outside Git. Verify all five installed payloads, the working cache and the USB serial before proceeding.

~~~sh
set -e
for role in manager library scope radio can; do
    target=guest-instrument
    if [ "$role" = radio ]; then target=guest-sdr; fi
    make -C firmware "$target" RESIDENT=1 DISPLAY_PIPELINE=1 CAN_LISTEN=1 RS3="$role"
done
python3 scripts/rs3.py pack --reference "$RS2_SET"
python3 scripts/test_rs3.py --cache "$BACKUP/backup-d00000.bin" "$BACKUP/backup-e00000.bin"
(cd firmware/build-rs3 && sha256sum -c SHA256SUMS)
~~~

The reference option reuses the known instrument, streaming and SDR wire images. CAN comes from the checked-in packed payload. Without that option the builder reads locally generated FPGA files. Qualify those independently. Run `python3 scripts/rs3.py map` only when intentionally regenerating the checked-in map and link scripts.

The host rehearsal maps simulated flash at the MCU addresses, loads both cache copies and executes the manager's actual staging and recovery logic. The verifier checks vectors, memory limits, hard-float ABI, service targets, RAM timing paths, flash writer isolation, corruption handling and rollback. It produces `manifest.json`, `SHA256SUMS`, the eight files under `set/` and a single bootstrap. A CRC or digest checks integrity. Only install trusted builds.

## First install and recovery

1. Close all other USB clients. Remove probes and external connections. Check GEN is off. Verify backups and rehearse on copies first.
2. Hold MENU, press and release recessed RESET, then keep MENU held for five seconds. Verify the device serial and IAP volume. Copy **only** `firmware/build-rs3/APP_2C53T_RS3.bin` to that volume. Its erased gap places the manager above the future scope region. Never send an individual RS3 package or concatenated set to IAP.
3. Wait for the same USB serial to return. Maintenance has no display dependency. Inspect the inventory and stage a complete set. The example assumes an initial generation of zero.

~~~sh
SET=firmware/build-rs3/set
rs() { python3 scripts/rs3_usb.py --serial "$SERIAL" "$@"; }
rs list
rs stage --folder "$SET" --generation 0 --roles scope library radio can instrument streaming canfpga sdr
rs list
~~~

4. Check the staged generation, mask and transaction against the printed values. Apply with `rs apply --generation 1 --mask 255 --tx "$TX"`. Keep power stable through multiple restarts. Wait for a stable port before running `rs info`. Transient ports during trials can disappear.
5. The manager preserves the last verified RS2 cache during first provisioning. A failed initial trial has no RS3 generation to restore. Inspect maintenance and restage a corrected **complete** set using the latest generation if the surviving RS2 copy validates. If the manager is unavailable, return to MENU + RESET. The original lower image alone cannot restore overwritten upper regions. Retain all matching recovery files and avoid further writes if either cache has unknown ownership.

## Subsequent updates

From an idle instrument use `rs service`, wait for reconnection, then `rs list` and `rs verify`. The inventory fields after the board name are latest generation, committed generation, phase, mask, reason, transaction and attempt bits. Phases 1–7 mean staged, installing, trial, restoring, rejected, good and preparing. Attempt bits 0–7 indicate programming and 8–15 indicate restoration. The low reason byte distinguishes install failure (1), trial failure (2) and cache corruption (3).

Use a complete local folder with unchanged peers exactly matching the installed packages. For a Radio update, replace only `radio.rs3` there and run `rs stage --folder "$SET" --generation "$LATEST" --roles radio`. Review the returned arguments before applying. The manager copies unchanged peers to the inactive cache, rechecks all eight payloads and programs only changed roles. Masks can be combined. A library change tests all four hardware paths. Use `rs exit` to leave maintenance without applying a staged set.

A failed trial restores the previous validated set and records a rejection. An interrupted or ambiguous operation can stop in maintenance. Inspect the inventory before taking any action. Never automatically repeat an apply after losing the reply. The manager and the 20 KiB of generator presets at each cache end are outside normal component updates.

## USB control

Run `rs info` to identify the application, session, mode, builds, free heap and generation. Use `rs battery`, `rs settings`, `rs menu`, `rs back`, `rs up`, `rs down`, `rs left`, `rs right`, `rs ok` and `rs screen --output screen.raw`. Instrument and CAN captures contain 38,400 bytes of indexed pixels. SDR prefixes its 32-byte palette. The host checks length and CRC. System settings open from the top of instrument Settings, SDR Home or the CAN list.

Use `rs sdr` or `rs can` from idle Oscilloscope. Radio must be on Home to leave it remotely. Stop CAN before a remote switch. Use `rs scope` to return. Reconnect by serial after a reset and inspect the new session. Legacy instrument, `sdr` and `can` commands remain available to their own applications. Do not mix console text with acquisition packets.

Application frames use a versioned ASCII prefix, opcode, request ID, session, a zero length and CRC32. Discovery accepts session zero. Responses carry the current session and a bounded payload. A NATIVE response introduces the application's existing protocol. The manager has a separate polling transport, even with no working library. Maintenance frames encode four little-endian 32-bit fields, up to 1,024 payload bytes and CRC32 as a hex line. A complete announcement is 1,044 binary bytes.

While USB Streaming owns CDC, use the existing binary stream reader. A 0x36 command carries session, version 3, operation and request ID. The 0xA7 reply echoes them and includes result, mode, drops, faults and CRC32. Only status is served live. A screenshot request returns busy. Stop first, drain the stream and leave its waiting screen before using the shell. Run `python3 scripts/test_rs3_stream.py --serial "$SERIAL" --exit` from the waiting screen with inputs disconnected for a short live test.

## Bench record

One FNIRSI 2C53T, USB powered with all external inputs disconnected. The original five RS2 packages occupied 988,090 bytes. The generation 12 packages total 817,458 bytes. The bootstrap file is 482,552 bytes including a 446,464-byte gap that becomes the scope region. Counting that region only once gives 853,546 bytes, a saving of 134,544 bytes (13.6%). Space is partitioned by role. Spare bytes in separate regions are not a contiguous allocation.

| Component | Bytes | Spare bytes | RAM margin after linker reservations |
|---|---:|---:|---:|
| OpenScope | 423,252 | 23,212 | 4,608 |
| Library | 42,472 | 51,736 | 440 in library workspace |
| SDR | 129,788 | 17,668 | 3,944 |
| CAN Monitor | 103,508 | 11,180 | 27,112 |
| Instrument FPGA | 39,210 | 14,038 | — |
| Streaming FPGA | 37,986 | 15,262 | — |
| CAN FPGA | 11,918 | 4,466 | — |
| SDR FPGA | 29,324 | 13,684 | — |
| Manager including entry allocation | 36,088 | 13,064 | 67,432 |

After the generation 12 bench run, the SDR battery display moved to the upper-right corner. It shows a charge bar and adds runtime when the estimate is available on battery. The new SDR build occupies 130,084 bytes with 17,372 bytes spare. The revised set uses 853,842 bytes including the manager. Host tests verified header layout and incremental redraws across themes. The updated header awaits a hardware check.

The four compressed FPGA packages occupy 118,438 bytes including headers for 462,552 decoded bytes. Each uses two raw DEFLATE members, expanding to 65,536 and 50,102 bytes under a single chip-select interval. RAM margins above describe static link placement. They do not measure interrupt stack high-water usage.

| Hardware check | Observed result |
|---|---|
| Initial migration | Stable OpenScope USB returned about 71 seconds after APPLY. Full readback matched the bootstrap outside the gap and every package. The previous working RS2 cache remained byte-identical until the next update. |
| Ordinary switching | OpenScope → USB Streaming → OpenScope → SDR → CAN → OpenScope. Full 1 MiB internal flash and four external journal sectors matched before and after. |
| Compatibility rejection | Changed required library ABI with valid header and packet CRCs. BEGIN refused it, leaving the reported transaction unchanged. |
| Independent app changes | Radio alone advanced generation 1 to 2. CAN alone advanced 2 to 3. |
| Failed CAN trial | In a separate test build, the ready path requested a normal reset instead of returning the challenge. Generation 4 was rejected, reason 2050, attempt bits 0x4040. Generation 3 returned automatically. All eight headers, calibration, settings and both GEN tails matched. |
| Independent restaging | Generations 5 through 10 restaged instrument, streaming, SDR FPGA, CAN FPGA, library and OpenScope in turn. Identical payloads skipped internal programming. Changed versions of these six roles were tested in simulation. |
| SDR timing | First build dropped FM samples. After restoring RAM placement, a short Spectrum, Clock, AM, FM, Scan and Home pass reported zero gaps, drops and underruns. Ten FM audio packets returned 50,000 bytes. |
| CAN timing | First live screenshot timed out. With RAM placement, repeated screenshots including System settings passed at 27,416 quiet banks, queue high-water 1, zero gaps and zero rejected banks. |
| Combined app update | Generations 11 and 12 each replaced the three applications (mask 0x49). For generation 12 the stable port returned about 53 seconds after programming started. The manager, library and all four FPGA packages stayed identical. |
| Final generation 12 readback | Read the entire 1 MiB in 31.3 seconds. The entry, manager and eight payloads matched the build byte for byte. The factory region, calibration, settings and both external generator preset regions matched their pre-migration backups. |
| Battery handoff on USB | Before smoothing a switch from OpenScope to SDR showed 34% → 47%. The generation 12 run showed 35% → 36% on entry to SDR, 39% before leaving SDR and 40% on CAN entry. History advanced from 11 to 52 seconds through SDR, CAN, OpenScope, USB Streaming and back to Meter. This tests display continuity only. |
| USB Streaming | Generation 12 returned 424,448 samples each at 250 kS/s for v1 and v2, then 849,408 at 500 kS/s for v2. Each short run answered status, returned busy for screenshot and passed sequence, CRC, drop and fault checks. |

The final SDR run visited Spectrum, Clock, AM, FM, Scan and Home with about 1.2 seconds per view. At Home the counters showed 6,729 blocks, zero gaps, zero drops and zero underruns. CAN reported 10,238 encoded banks, queue high-water 1 and zero gaps or rejects on the disconnected inputs. Free heap snapshots were 7,336 bytes in OpenScope, 15,752 in SDR and 14,720 in CAN.

Offline tests cover interrupted first provisioning, stale handshakes, all eight independently changed packages, interrupted programming and recovery, conflicting or torn records and the generator storage boundaries. Regression checks cover CAN decoder fixtures, Radio themes, battery runtime and history, AWG, stream slots, framing and the older resident installer.

Real signal quality, CAN traffic including FD and SWCAN, battery discharge after an app change, physical key feel, audible mixing, power loss during programming and sustained maximum-rate streaming still need separate bench qualification. No settings were deliberately saved on the live unit.
