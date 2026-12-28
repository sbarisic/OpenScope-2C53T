# Updating Arcade over USB

Arcade uses a dedicated build of the RS3 manager called ARC3. It boots directly into the game launcher. One update includes the game code, assets and matching FPGA image. The PC transfers the package to external flash in 512-byte chunks, so the complete package never has to fit in SRAM.

**Experimental, tested on one 2C53T.** The first installation replaces the lower application bank and repurposes the older OpenScope recovery cache B. Use a 2C53T with 224 KiB SRAM, the original factory updater, stable USB power and no leads connected. Keep a verified recovery copy on the PC. Close other USB clients. CRCs detect transfer errors. Only use trusted firmware and hosts.

## Build and rehearse

Use the [GPU toolchain](README.md#building) with ARM GCC 13, Linux host GCC, zlib development headers and Python 3. Run from the repository root.

~~~sh
bash fpga/build_gpu.sh
make -C firmware -f gpu.mk -j8 arcade
python3 scripts/test_gpu_arcade.py
~~~

| File | Purpose |
| --- | --- |
| `firmware/build-arcade-manager/APP_2C53T_ARCADE.bin` | One-time factory bootstrap. Installs the fixed manager and an empty application area. |
| `firmware/build/arcade/arcade.arc3` | First game installation and later updates, sent only through the manager. |

The old `gpu-image` build and SRAM upload tool remain available for standalone GPU1 devices. They cannot update ARC3. The managed app contains no SRAM installer. The manager validates the package identity, size, vectors, ABI, header and payload before programming.

## First installation

1. Follow the [backup procedure](README.md#standalone-gpu1-installation-and-recovery) with the matching OpenScope RS3 reference set. Keep both original caches, internal flash and the per-device return file. An existing standalone GPU1 installation needs the original backups from before it replaced OpenScope.
2. Run these offline checks first. Substitute the device USB serial, private backup directory and matching RS3 reference directory. The newest verified OpenScope generation must be in cache A. Stop if preflight fails.

~~~sh
python3 scripts/gpu_arcade.py preflight SERIAL --backup BACKUP --reference REFERENCE
python3 scripts/test_gpu_arcade.py --backup BACKUP
~~~

3. Hold MENU, tap recessed RESET, then keep MENU down for five seconds. Verify the Firmware Upgrade drive. Copy only the bootstrap in one sequential transfer. Wait for the maintenance USB serial port. A game menu appears only after provisioning.
4. Use Python with pyserial. Check the manager identity and provision once.

~~~sh
python3 scripts/gpu_arcade.py status SERIAL --manager
python3 scripts/gpu_arcade.py provision SERIAL firmware/build/arcade/arcade.arc3 --backup BACKUP --reference REFERENCE
~~~

Provisioning compares live CRCs of both caches, the last 64 KiB of B and the upper internal bank against the backups. It writes the first Arcade image into the first half of the reserved area in B. Keep USB powered through the restarts. The first generation has no prior Arcade image to restore. If it fails, inspect manager status. Use `provision ... --resume` only after confirming an interrupted first install. This accepts a changed B payload in the preparing, staged or restoring phases while retaining the other backup checks.

## Subsequent builds

Return to the idle launcher at 240 MHz. The tool asks Arcade to restart into maintenance, checks the current recovery copy, stages the new package, verifies it, applies once and checks the length and CRC reported by the running launcher.

~~~sh
python3 scripts/gpu_arcade.py status SERIAL
python3 scripts/gpu_arcade.py install SERIAL firmware/build/arcade/arcade.arc3
~~~

If a reply is lost, check status before attempting another write. Use `status SERIAL --manager` when already in maintenance. It reports latest generation, good generation, phase, role mask, reason, transaction ID and attempt mask. Use `install SERIAL IMAGE --manager` to begin a fresh upload from maintenance with a valid current set. A normal reset discards an unfinished transfer. Replacing the manager itself requires the factory updater.

## Recovery and layout

| Region | Purpose |
| --- | --- |
| MCU 0x08007000–0x08007FFF | Fixed entry |
| MCU 0x08008000–0x08074FFF | 436 KiB Arcade package |
| MCU 0x08075000–0x0807FFFF | Fixed manager |
| W25Q 0xD00000–0xDFFFFF | Preserved OpenScope cache A |
| W25Q 0xE00000–0xE77FFF and 0xE78000–0xEEFFFF | Alternating Arcade copies, each with two journal sectors |
| W25Q 0xEF0000–0xEFFFFF | Preserved tail including GEN presets |

An update writes the inactive copy. After readback, the manager runs the internal flash installer from RAM and writes the package commit marker last. The trial checks key scanning and verifies a coordinate pattern of 76,800 pixels from the FPGA via SPI DMA. A failed trial or interrupted program triggers restoration from the last good Arcade copy. An interrupted restoration can require PC recovery.

To return to OpenScope, use the factory updater with the verified per-unit `APP_2C53T_RS3_RETURN.bin` and check cache A, the upper bank, settings and calibration afterward. The original OpenScope manager ignores ARC3 journals. Its next update may reclaim B. Keep the original backup of B for archival recovery.

## Hardware validation

The following transitions ran on one 2C53T using USB. The factory updater installed the manager once. The PC checked both external caches, the reserved tail and the upper bank against the saved inventory before provisioning.

| Generation | Package | Bytes | CRC32 | Result |
| --- | --- | ---: | --- | --- |
| 1 | Standard | 121,032 | `114734b8` | First boot passed. A separate read verified the running image after the battery initialized. |
| 2 | Compiled with `-O2` throughout | 127,952 | `ec89b610` | USB upgrade passed 5,072 bytes beyond the GPU1 limit. |
| 3 | Test build that declines its trial | 121,032 | `8dd7befc` | The manager automatically restored generation 2. |
| 4 | Standard | 121,032 | `114734b8` | USB replacement and running image check passed. |

The rollback test deliberately returned the normal reset request instead of acknowledging the trial. The journal reported rejected generation 3, good generation 2, reason 0x102 and attempt mask 0x101. The running CRC and the manager's cache comparison both confirmed restoration.

On the first boot USB answered before the first battery sample. The host now waits up to three seconds for a nonzero reading. A low nonzero reading still stops the update immediately. This wait only repeats status reads.

Generation 4 passed the USB control test, FPGA frame comparisons and all 14 four-second scene tests at 60 MHz SPI. USB reported zero recoveries, stalls or resets of the endpoint. The manager verified that the internal image matched its good cache. A final normal reboot returned to the launcher with CRC32 `114734b8`.

The 436 KiB maximum and interruptions during programming were tested with simulated flash. The largest physical test was 127,952 bytes. The device stayed powered throughout.
