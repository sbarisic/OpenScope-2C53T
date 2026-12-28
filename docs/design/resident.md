# Resident OpenScope and SDR on the 2C53T

This page covers **RS2**. See [RS3](rs3.md) for the three-application build, its independent manager and migration procedure.

OpenScope and Radio each have their own vector table, program and RAM layout. The instrument, streaming and SDR FPGA designs each occupy one internal flash region. Normal switching resets the processor and loads the requested design into volatile FPGA memory. It does not install firmware or change a cache.

With CAN Monitor enabled, a fourth design is embedded in **scope.rs2**. It uses two independent raw DEFLATE streams and the shared scratch pool at boot. Entering and leaving CAN uses one-shot reset requests and reloads the volatile FPGA. The five-component installer layout stays unchanged. Update **scope** to replace the CAN design. Updating **instrument** alone changes the oscilloscope design. See [CAN build and validation](can_monitor.md#reproduce-the-offline-checks).

Use **MENU → SDR → OK**, release, then confirm with OK. Return with **Radio → OpenScope** and a second OK. The display goes dark during reset. A normal power-on starts OpenScope and respects its startup screen preference. A one-use SRAM request plus its complement can select Radio on a software reset. The lower application checks the receiver and its FPGA before transferring control. A new boot cannot preserve the receiver clock.

The [receiver guide](sdr.md) describes the screens. The [meter interlock](live_voltage_interlock.md) is off by default. Local current and capacitance confirmations remain mandatory. Enabling experimental voltage checks inhibits entry into protected functions until qualification. This build has no independent reference validation.

## Saving preferences

OpenScope and Radio each have a **Save** row in Settings. A square marks the active value in a choice menu. Press **OK** to apply or **MENU** to cancel. The divider below Save separates tools and actions from preferences.

- OpenScope saves the theme, auto shutdown, softkey behavior, math, trace, both channels' coupling and probe ratios, trigger mode and trigger edge. Startup and rendering still save immediately. Sound and interlock retain their automatic saves.
- Radio saves CH1 range, peak snap, AM filter and volume. The tuning frequency, live receiver state and clock are temporary.

Both apps share the existing 2 KiB OSC2 page. Each new menu record has a tag, a packed value and a final check word. Save reads back each programmed word. Radio can initialize a completely erased page and append records. Only OpenScope compacts a full page. An armed voltage interlock prevents compaction and reserves space for turning it off.

If Radio reports **Save failed** because the page is full, use Save in OpenScope and retry in Radio. A damaged or unrecognized page blocks writes. Do not erase the page to clear an error.

**Version compatibility.** Update both applications together before using Save. Older builds can reject the new record tags, block further preference writes and report an interlock configuration fault. Keep a backup of the settings page before downgrading.

## Internal layout

All sizes include the 128-byte component header. End addresses are exclusive. The header starts 512 bytes into each application and at byte zero in an FPGA package.

| File | Start | End | Capacity | Tested build | Free |
| --- | --- | --- | ---: | ---: | ---: |
| scope.rs2 | 0x08007000 | 0x08087000 | 524288 | 461128 | 63160 |
| instrument.rs2 | 0x08087000 | 0x080A3800 | 116736 | 115766 | 970 |
| streaming.rs2 | 0x080A3800 | 0x080C0000 | 116736 | 115766 | 970 |
| radio.rs2 | 0x080C0000 | 0x080E3000 | 143360 | 140900 | 2460 |
| sdr.rs2 | 0x080E3000 | 0x080FF800 | 116736 | 115766 | 970 |

The first 28 KiB and last 2 KiB remain outside the installer. Preserve the factory updater, unit-specific calibration, option bytes and settings. The resident links need 224 KiB SRAM. The [OpenScope link audit](firmware_memory.md) found 4,520 bytes free below the handoff after reservations. This does not measure runtime stack use. The receiver runs in upper flash with wait states. Its capture, DSP and drawing loops are copied into RAM at startup.

Each of the three separately installable FPGA packages contains the original 115638 wire bytes exactly once. Offline 1 KiB LZ4 blocks measured 60435, 57717 and 47145 bytes including headers. DEFLATE with a 2 KiB window measured 40091, 37919 and 29258. Those are storage experiments, excluding target decoder and workspace. Neither codec has qualified configuration timing. The fixed regions already fit raw payloads and reject other codecs. A smaller package would reclaim no application pages without a new layout.

## Build and validate

Use the [streaming build environment](ch1_streaming.md#reproduce-the-build) on Linux or WSL. Run from the repository root. Keep the two links separate.

```sh
bash fpga/build.sh
bash fpga/build.sh --sdr
make -C firmware guest-instrument RESIDENT=1 DISPLAY_PIPELINE=1 CAN_LISTEN=1
make -C firmware guest-sdr RESIDENT=1 DISPLAY_PIPELINE=1 CAN_LISTEN=1
python3 scripts/resident.py pack
SET=firmware/build-resident/set
python3 scripts/test_sdr_pair.py "$SET/scope.rs2" "$SET/radio.rs2"
python3 scripts/audit_firmware_memory.py firmware/build-resident/firmware.elf --expect resident
python3 scripts/audit_firmware_memory.py firmware/build-radio/firmware.elf --expect resident
python3 scripts/test_sdr.py
python3 scripts/test_sdr_client.py
python3 scripts/test_resident_usb.py "$SET"
```

[resident.py](../../scripts/resident.py) owns the map. Only regenerate the checked-in C and linker definitions with `map` for a deliberate layout change. Keep a copy of the exact five sealed files for each device generation. A fresh rebuild can change the application timestamps. To update just one FPGA, build the new bitstream, seal the corresponding raw bytes with the matching role and replace only that file in a copy of the installed set. The host checks all files. The device requires every unchanged header to match.

## Initial migration

This operation changes storage ownership. Use stable USB power and close all serial clients. Remove probes and test leads. Identify the board and USB serial, back up calibration, settings, upper internal flash, both full 1 MiB caches and a bootable OpenScope recovery image. Verify readbacks and inspect both filesystem allocation tables and any user data before reusing storage. Stop if anything else owns these ranges. The external flash must have a supported JEDEC ID and the 2C53T layout.

1. Install only the sealed **scope.rs2** bytes at the normal guest address via the legacy installer or [factory updater](../install.md) as a BIN file. Never concatenate the regions. Never submit radio.rs2 or an FPGA package as a bootable guest.
2. With no matching committed set the new guest starts USB maintenance. Run the service commands below with role **provision**. Provision is only for first installation or re-pairing after the factory updater changed the lower application. It can replace both legacy caches over the first two generations.
3. Allow the device to restart several times. It checks the complete staged set, skips matching components and programs one remaining region per restart. Keep power connected. Confirm the normal OpenScope console, calibration and settings. Verify the committed set before testing Radio.

## USB service

Install PySerial. Use the actual USB serial in place of SERIAL. In resident Radio go to the idle home screen before requesting the return. In OpenScope, only an idle oscilloscope accepts the exact shell command `rsradio confirm`. These restart commands change no firmware.

```sh
python scripts/sdr.py --serial SERIAL view home
python scripts/sdr.py --serial SERIAL return confirm
```

Wait for the port after each restart. Enter from idle OpenScope. Skip the first command if already on the USB maintenance screen. Here **radio** means the upper MCU application. **sdr** means its FPGA.

```sh
python scripts/resident_usb.py --serial SERIAL enter
python scripts/resident_usb.py --serial SERIAL list
python scripts/resident_usb.py --serial SERIAL verify
python scripts/resident_usb.py --serial SERIAL --set SET_DIRECTORY --role radio stage
python scripts/resident_usb.py --serial SERIAL list
python scripts/resident_usb.py --serial SERIAL --role radio --confirm TRANSACTION apply
```

Substitute the transaction ID printed by stage. Verify checks the active committed cache against internal flash and only succeeds once a complete matching set exists. It is unavailable during initial migration. The other roles are **instrument**, **streaming**, **sdr**, **scope** and **provision**. Replacing **scope** also requires `--replace-dispatcher` on apply. This changes the very code used for recovery. A broken or interrupted lower MCU update can require the factory updater, even with an intact backup. Keep a working sealed guest and its matching set on the PC.

After a successful update the instrument returns to OpenScope. Re-enter maintenance, list the generation, run verify and then run `python scripts/resident_usb.py --serial SERIAL exit`. A USB disconnect immediately after applying is possible. Check status before taking any further action. Never automatically repeat an apply.

### Interpreting status and recovery

The seven numbers after `RS2 2C53T` are latest generation, committed generation, phase, role ID, failure reason, transaction ID and progress marker. The five component IDs follow table order from zero. Role 5 denotes provision. Phases 0 through 6 mean empty, staged, installing, trial, restoring, rejected and committed. A rejected candidate can have a higher generation than the active one. Reason 1 means an incomplete installation check and 2 means a failed trial. Each ITEM line reports role, capacity, installed length, payload CRC, validity and build label. The payload CRC excludes the seal, unlike the whole-file CRC in the build output.

Each 1 MiB external cache starts at 0xD00000 or 0xE00000. Two 4 KiB sectors hold redundant append-only journals. A component starts at cache base + 8192 + its offset from 0x08007000. The inactive cache receives a full set. Unchanged peers come from internal flash. The installer checks board, role, ABI, address, length, vectors, CRC and backup integrity. CRCs cannot authenticate a build. Use only trusted inputs.

The RAM routine verifies each programmed page before publishing the validity marker. Individual FPGA and radio updates have a one-shot trial. Failure triggers restoration of the changed component from the previous verified cache. An interrupted restore or invalid backup stops in maintenance. Use **resume** with the matching role and transaction only after checking the cause of an incomplete provision or restore. There is no automatic lower-application recovery. With a damaged dispatcher, hold MENU through a recessed RESET with USB connected to reach the factory IAP. Do not write a legacy combined image over a resident set during normal service.
