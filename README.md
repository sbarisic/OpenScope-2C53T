# FNIRSI 2C53T Arcade

Turn the 2C53T into a handheld arcade. The AT32 runs the games, a custom Gowin FPGA design draws the scene one row at a time, and DMA streams the result to the 320 × 240 display.

| Ridge Run | Palm Quay |
| --- | --- |
| ![Silver WMB 60E on the Pine Ridge start screen](docs/gpu/gpu22/wmb.png) | ![Daytime waterfront drive in the Palm Quay PC renderer](docs/gpu/quay/waterfront.png) |
| Drive a timed gravel, tarmac or snow stage. Manage damage between stages in a three-stage rally. | Explore the waterfront on foot or by car, deliver cargo and outrun patrols. |

Start **Ridge Run** with CH1. Press **TRIGGER** twice to try the 600 m gravel practice stage. The silver-grey **WMB 60E** is selected by default. Change cars with UP or DOWN and press OK. Press MOVE while driving to cycle through chase, bonnet, bumper and cockpit views. Wait for the countdown before accelerating. Use PRM for the handbrake and AUTO to recover with a five-second penalty.

Start [**Palm Quay**](docs/gpu/README.md#exploring-palm-quay) with CH2. Press SELECT for your first delivery and drive north toward the gold marker. Use MOVE to get out and TRIGGER for the street map. On foot, CH2 sprints, SELECT swaps weapons and CH1 fires. The city images are software renders at 320 × 240. [Handheld tests](docs/gpu/README.md#palm-quay-on-the-2c53t) averaged 32.8–35.2 FPS.

See [controls and driving tips](docs/gpu/README.md#driving-ridge-run), [GPU 2.2 measurements and captures](docs/gpu/gpu-2.2-results.md) and [the GPU 2.1 circuit baseline](docs/gpu/gpu-2.1-results.md). Both games default to 60 MHz SPI at a 240 MHz core clock. The star marks the above-spec SPI speed. Press PRM in the launcher to select 30 or 48 MHz.

## Try it on Windows

Install Python 3 for the asset compiler. Run `scripts\gpu_preview.cmd` from the repository root with Visual Studio 2022 and the C++ desktop tools installed. Press **1** to race, **2** to explore or **3** to view the GPU demo. **P** toggles the pilot and **M** enables sound. The preview runs without a scope.

## Run it on the handheld

**The `gamedev` firmware replaces the running instrument.** The [Arcade USB updater](docs/gpu/arcade-updater.md) supports 436 KiB game packages and automatic rollback after the first successful install. USB installation and automatic rollback passed on the handheld. GPU 2.2 requires ARC3. The last pre-upgrade version is available at `17adf08`. Read the [build, backup and recovery guide](docs/gpu/README.md) before installation. The [GPU command reference](docs/gpu/protocol.md) explains how to submit geometry and textures, capture frames and measure performance.

This branch builds on [OpenScope](https://github.com/DavidClawson/OpenScope-2C53T) and shares its [GPLv3 license](LICENSE). For scope, meter, SDR and CAN firmware, use the [continuous-streaming branch](https://github.com/sbarisic/OpenScope-2C53T/tree/continuous-streaming).

<details>
<summary>Instrument documentation inherited from continuous-streaming</summary>

# OpenScope for the FNIRSI 2C53T

**Capture both scope channels, log meter readings, stream CH1 or listen to broadcast FM on a PC.** This is the experimental `continuous-streaming` branch of [David Clawson’s OpenScope](https://github.com/DavidClawson/OpenScope-2C53T). The firmware runs on the original hardware with the case closed.

> **Meter safety.** [Automatic voltage checks](docs/design/live_voltage_interlock.md) default to Off. Turning them on enables validation mode and blocks the nine non-voltage functions pending reference measurements. Current and capacitance still require confirmation on the handheld when checks are off.

[RS3 shared firmware](docs/design/rs3.md) is the experimental three-application build. OpenScope, SDR and CAN Monitor share a library and USB controls. An independent manager updates each application, the library and four compressed FPGA images. Switching apps restarts the scope without reflashing. Read the migration and recovery instructions before changing layouts.

[Resident OpenScope and SDR](docs/design/resident.md) is the earlier two-application build with separate FPGA packages. Switching applications restarts the scope without reflashing it. Follow the resident installation and update instructions for that layout. The legacy guest instructions below are for instruments without the resident pair.

[Build and install](#getting-started) · [Windows monitor](#record-and-listen-on-windows) · [Handheld controls](#on-the-handheld) · [Battery](#battery-diagnostics) · [Meter audio](#meter-audio) · [FM radio and sample](#broadcast-fm-on-windows) · [SDR guide](docs/design/sdr.md) · [Button manual](docs/button_manual.md) · [Bench results](docs/design/ch1_streaming.md#dual-image-bench-results)

| Two channels | Spectrum | Audible resistance |
|---|---|---|
| ![10 kHz square and triangle waves on CH1 and CH2](docs/screenshots/readme-scope.png) | ![FFT of the CH1 square wave with the fundamental and odd harmonics marked](docs/screenshots/readme-fft.png) | ![Audio view showing 9.775 kΩ and a steady 1452 Hz tone](docs/screenshots/readme-meter.png) |

*Firmware simulator captures. The first two screens show the same 10 kHz signal in the time and frequency domains.*

> [!WARNING]
> **FNIRSI 2C53T only.** Check the exact model and [back up your unit’s factory calibration](docs/install.md#back-up-your-factory-calibration-first) before installing. Keep a recovery image and the [installation and recovery guide](docs/install.md) handy. Treat readings from this experimental build as provisional.

## Choose a capture mode

For a recording you can play back, use **USB Streaming**. For a close look at fast edges, use **Oscilloscope**. The highest sample rate on the display applies to short captures.

| Goal | On the 2C53T | Windows input or player |
|---|---|---|
| Listen to broadcast FM | MENU → SDR → FM Radio | [FM player](scripts/fm_radio.py) |
| Record or listen to CH1 continuously | MENU → USB Streaming | Analog input |
| Inspect one channel at up to 125 MS/s | Oscilloscope → Normal acquisition | Scope CH1 or Scope CH2 |
| Compare synchronized records at up to 125 MS/s per channel | Enable both channels in Normal | CH1 + CH2 |
| Interleave both converters at 250 MS/s | Enable only CH1, select Normal and 256 ns/div | CH1 250 MS/s |

**Continuous rates depend on the signal.** Auto starts at 250 kS/s on an unqualified setup. One unit sustained 961.5 kS/s for 11 seconds with a raw FPGA test pattern while recording, plotting and playing audio. At 6.25 MS/s, a [ten-second test with a 10 kHz square wave](docs/design/ch1_streaming.md#d2-with-a-driven-input) recorded 62,715,904 samples without gaps. Increasing the input frequency to 20 kHz at the same range caused losses. Noise, gain and signal shape all affect lossless compression.

**Scope captures have gaps between records.** The PC can save these records, zoom up to 32×, fold a periodic waveform into one cycle or plot its spectrum. [Interleaving](docs/design/ch1_streaming.md#fast-ch1-and-the-frequency-counter) improves time resolution. The analog front end still limits the usable bandwidth.

## Record and listen on Windows

### Log voltage, current, resistance or continuity

![Windows Multimeter showing a simulated voltage trace with two dips, statistics and a segment selector](docs/screenshots/readme-meter-pc.png)

In **OpenScope.Monitor.exe**, click **Connect**. The app follows the handheld. Select **Multimeter** in the sidebar or use **MENU → Multimeter** on the device, then click **Record session**. Switching to Oscilloscope or Streaming pauses the meter log. Returning resumes the same file with a marked gap. Use **MOVE** on the handheld or select a function and press **Apply** on the PC. Each confirmed change starts a segment in the same `.osmeter` file. **HOLD** freezes the handheld digits while the PC keeps logging fresh filtered readings.

Use **Recordings** to reopen a session, inspect an interruption or export CSV. You can review another recording while capture continues. **Follow Live** returns the meter graph to the latest segment. The screenshots use simulated signals.

[Windows guide, file formats and recovery](tools/OpenScope.Streaming/README.md)

### Stream CH1 and listen

![CH1 Monitor plotting a simulated 500 Hz waveform over a 10 ms window at 250 kS/s](docs/screenshots/readme-monitor.png)

*The Windows application rendered this example with simulated input.*

1. Connect the scope by USB. Choose **MENU → USB Streaming** and wait for **Waiting for PC**. The scope briefly disconnects as it restarts with the streaming FPGA image.
2. Open **OpenScope.Monitor.exe**, choose **Streaming**, scan for the scope and select **Analog input**. Choose the CH1 scale, coupling and **Auto** rate. Leave **Include disk** checked if you plan to record.
3. Choose **Direct** for a microphone or piezo pickup. For a modulated signal, choose [AM or narrowband FM](docs/design/ch1_streaming.md#live-am-and-narrowband-fm) and enter the carrier in kHz. Enable **Listen**, start at low volume and click **Connect**.
4. Click **Record raw**. The [recording](docs/design/ch1_streaming.md#files-and-audio) contains unsigned 8-bit samples in `.u8` and timing, scale and gap information in `.jsonl`. Listening and demodulation leave those samples unchanged.
5. Stop recording. Select **Oscilloscope** or **Multimeter** in the sidebar, or press **OK** on the scope to return to the mode picker. Windows reconnects after the FPGA image changes.

Streaming keeps the recording rate fixed and marks lost samples. Restart CH1 and scope recordings manually after a cable interruption. Meter sessions resume automatically on the same USB serial. For higher rates, [benchmark the workload](docs/design/ch1_streaming.md#rate-qualification) with the features you intend to use. Open **Diagnostics** for the test patterns. A 30-second check is useful for screening. Auto qualification uses the 30-minute FPGA test.

## Broadcast FM on Windows

[**Listen to the six-second pilot sample**](docs/validation/fm/pilot.wav) · [Capture notes and packet data](docs/validation/fm/README.md) · [Receiver controls](docs/design/sdr.md#broadcast-fm)

A 2C53T in Bjelovar picked up FM with a passive 10 m cable on CH1. The sample isolates the station’s 19 kHz stereo pilot and shifts it down to about 1 kHz. Listen for a second of noise, four seconds of tone, then noise again. The WAV contains only the pilot band. The live player carries the full mono programme over USB.

![The pilot appears at all four dial settings that fold to 5.4 MHz and disappears at the two 105.0 MHz controls](docs/validation/fm/pilot.svg)

**Why four dial settings sound alike.** The ADC samples at 12.5 MS/s. Signals at 92.9, 94.6, 105.4 and 107.1 MHz all land at the same 5.4 MHz digital frequency. The receiver can show the same station at each setting. In this run the pilot locked on all four, and three returned RDS identifier `C023`. The [handheld also showed C023 at 105.4 MHz](docs/screenshots/sdr-fm.png) in a separate check.

### Listen live

1. On a [resident installation](docs/design/resident.md), select **MENU → SDR** and confirm the restart. Open **FM Radio** and connect the passive antenna to CH1.
2. Close other serial clients, including OpenScope Monitor. From the repository root, install the player dependencies and find the scope’s USB serial number.

   ```powershell
   python -m pip install pyserial numpy scipy sounddevice
   python -m serial.tools.list_ports -v
   python scripts/fm_radio.py --serial YOUR_USB_SERIAL
   ```

3. Tune from either the player or the scope. **PRM** seeks a stereo pilot. Use **Up/Down** for receiver volume and the Windows player slider for local volume. The PC plays 48 kHz mono. The handheld piezo stays silent in FM mode.

## On the handheld

Press **MENU** to choose a mode, move with the arrows and press **OK** to open it. Inside a submenu, tap **MENU** to go back one level or hold it for half a second to jump to the mode picker.

| Select mode | Toolset | Power off |
|---|---|---|
| ![Eight instrument icons with Multimeter highlighted](docs/screenshots/readme-modes.png) | ![Toolset with probe icons for CH1 and CH2 and a battery icon for diagnostics](docs/screenshots/readme-toolset.png) | ![Power off prompt with Cancel selected and a four-second hold option](docs/screenshots/readme-power.png) |

*The mode picker and Toolset were captured on the 2C53T over USB. The shutdown prompt is from the firmware simulator.*

In both OpenScope and SDR, tapping **POWER** opens the prompt with **Cancel** selected. Press **RIGHT → OK** to shut down, or **MENU** to return. To shut down without selecting **OK**, hold **POWER** continuously for **4 seconds**.

### Settings

| OpenScope settings | Choose a value | Save and tools |
|---|---|---|
| ![Oscilloscope, sound, shutdown, display, math, startup and rendering settings](docs/screenshots/readme-settings.png) | ![Display mode menu with Dark Blue active and Classic Green highlighted](docs/screenshots/readme-theme.png) | ![Save highlighted above the divider separating settings from tools](docs/screenshots/readme-save.png) |

Both apps use the same controls. Press **OK** to open the choices, use the arrows to browse, then press **OK** to apply or **MENU** to cancel. The square marks the active value. In the middle screenshot, Dark Blue stays active while you browse Classic Green.

On the resident build, choose **Save** in each app to keep its preferences after power-off. Tools and actions appear below the divider. See [what gets saved and when](docs/design/resident.md#saving-preferences) before switching to an older build.

### Instruments

| CH1 / CH2 · acquisition | SELECT · measurements | Toolset · probe compensation |
|---|---|---|
| ![Channel menu with Normal, Peak Detect and Averaging](docs/screenshots/readme-acquire.png) | ![Measure menu with the Levels readout highlighted](docs/screenshots/readme-readout.png) | ![CH1 probe compensation showing +0.93% edge error on a 1 kHz square wave](docs/screenshots/probe-compensation.png) |

*The first two screens use simulator inputs. The third shows a 10× probe connected to the handheld’s GEN output.*

- **[Probe compensation](docs/button_manual.md#toolset-and-probe-compensation)** — In Toolset, choose **CH1 Probe** or **CH2 Probe**. Adjust the probe trimmer towards **0.00%** edge error. Positive values indicate overshoot and negative values indicate rounding. The tool leaves factory calibration unchanged.
- **Oscilloscope** — Choose **Levels** for DC measurements or **Counter** for independent CH1 edge counting. The trigger level is shown in volts. Use **PRM** for FFT, Split, Waterfall and X-Y. [Display settings](docs/design/display_refresh.md) cover persistence, envelopes and the Performance and Quality profiles.
- **[Signal generator](docs/button_manual.md#signal-generator-mode)** — SELECT cycles waveforms. OK toggles the GEN output. On resident builds, MOVE opens the [programmable generator](docs/programmable_generator.md) for custom points, bursts, sequences and saved presets.
- **[Passive CAN monitor](docs/design/can_monitor.md)** — Switch between live IDs and rolling history, filter frames and inspect bytes in hex, decimal or binary. The dedicated resident FPGA design passed isolated Classical CAN tests from 10 kbit/s to 1 Mbit/s. The SWCAN preset adds high-voltage wake detection and a GMLAN ID breakdown. SWCAN and CAN FD have passed simulation and still need physical bus testing.
- **[Multimeter](docs/button_manual.md#multimeter-mode)** — Press **MOVE**, **LEFT** or **RIGHT** on the main meter screen to open the function picker. Choose an icon and press **OK** to apply it. **PRM** opens Big, Graph, Stats, Limits, Fuse and Audio. Fuse is available in DC voltage. Fast continuity follows the meter chip’s dedicated contact signal and counts brief interruptions.

### Radio

| SDR apps | Spectrum and waterfall | Radio settings |
|---|---|---|
| ![Radio menu with icons for Spectrum, AM Radio, Band Scan, Clock, FM Radio, Settings and OpenScope](docs/screenshots/readme-sdr-home.png) | ![Simulated spectrum with three peaks continuing into the waterfall at matching colors](docs/screenshots/readme-sdr-spectrum.png) | ![CH1 range, peak snap, AM filter and volume above Save, with Diagnostics below](docs/screenshots/readme-sdr-settings.png) |

Choose **MENU → SDR** and confirm the restart. In **Spectrum**, the live plot and waterfall use the same signal-strength colors. The bottom row shows what **MOVE**, **SELECT**, **TRIGGER** and **PRM** do in the current view. See the [receiver controls](docs/design/sdr.md#operating-the-receiver) for tuning, scanning and listening.

*The menus are USB captures from the handheld. The center image uses simulated signals to show the full LCD palette.*

## Battery diagnostics

On the resident build, open **MENU → Toolset → Battery Diagnostics**. The graph shows the last **60 seconds**. Press **SELECT** to cycle through power profiles. Leaving the tool restores Normal.

| On USB | Estimated time remaining | Reset charged |
|---|---|---|
| ![Battery Diagnostics on USB showing 3.744 V, 59% and Charging](docs/validation/battery/curve-verified.png) | ![Simulated runtime estimate of 3 hours 5 minutes at 3.940 V](docs/screenshots/readme-runtime.png) | ![Reset charged menu with Set current voltage to 100% highlighted](docs/screenshots/readme-charged.png) |

*The first and last screens are device captures. The middle screen illustrates the runtime display in the simulator.*

| Profile | Backlight | Scope acquisition |
|---|---|---|
| Normal | Full brightness | Unchanged |
| Eco | 20% duty | Paused |
| Deep charge | 10% duty, then dark after 10 seconds | Paused |

Tap **SELECT** once to wake the dark display in Deep charge. The charger status and USB host indicator are separate. A charging indication alone cannot tell you whether the battery is gaining charge under load.

- **Time remaining** — After 60 seconds of steady discharge, the meter, generator and settings headers can show **63% 1h30min**. The estimate updates every 30 seconds and can change sharply in the first few minutes. Battery Diagnostics shows **Unsteady** when the voltage trend is too flat or noisy. Connecting USB or changing power profiles resets the live estimate.
- **Full-charge reference** — When the battery is full and the reading has settled, press **RIGHT** or open **Settings → Reset charged**. Choose **Set current voltage to 100%** and confirm with **OK**. A higher reading later can take the gauge above 100%. **Restore default scale** clears the saved reference. This setting only changes the gauge.
- **Research log** — Reconnect USB without restarting and send `battery history` to read up to **60 one-minute averages** from RAM. The log survives USB reconnection. Restarting or switching applications clears it.

<details>
<summary>Battery discharge over ten runs in Normal mode</summary>

The [337 averages](docs/validation/battery/discharge-10runs.csv) cover **4 h 48 min 30 s** of battery operation. The final complete minute averaged **3.304 V**. The last battery-only reading was **3.301 V**. Extrapolating the last run gives roughly five hours to the firmware threshold. The test stopped before shutdown and excluded USB time.

![Ten discharge runs in Normal mode, with USB breaks marked and run 10 highlighted.](docs/validation/battery/discharge-10runs.png)

See the [bench results and limitations](docs/validation/battery/README.md) and [how the gauge estimates capacity and consumption](docs/design/battery.md#capacity-and-consumption).

</details>

## Meter audio

Press **MOVE**, select **DC Volts**, **AC Volts** or **Resistance** and confirm with **OK**. Then choose **PRM → Audio → OK**. Press **SELECT** to edit options, **TRIGGER** to reset the peak and **OK** to hold the reading and mute monitoring.

| Choose a function | Choose Audio | Set the pitch span and alarms |
|---|---|---|
| ![Meter function picker with DC Volts active and Resistance highlighted](docs/screenshots/readme-function.png) | ![View picker with Audio highlighted and Fuse disabled for resistance](docs/screenshots/readme-views.png) | ![Audio options with logarithmic pitch and independent low and high alarm settings](docs/screenshots/readme-options.png) |

*Firmware simulator captures. The highlight shows the next choice. The active function or view stays marked until you press OK.*

- **Voltage** rises in pitch with magnitude. Choose a 2, 5, 12 or 24 V span. Negative DC produces a pulsing tone. Positive DC and AC produce steady tones. Pitch is silent within ±5 mV.
- **Resistance** uses a higher pitch for lower readings. Choose a logarithmic scale or a fixed span from 10 Ω to 1 MΩ. Open probes are silent. A valid reading above the pitch span produces one warning.
- **Alerts** work independently of pitch. Set high and low limits, a repeat interval and peak sensitivity. Alerts can only catch values the meter chip reports.

| Settings → Sound and light | Preview |
|---|---|
| ![Separate levels for interface sounds, notifications and continuity](docs/screenshots/readme-sound.png) | ![Sound preview list with key click, confirm, back, function, hold, release and startup](docs/screenshots/readme-preview.png) |

*USB captures from the handheld. In [Preview](docs/button_manual.md#sound-and-light), use the arrows to browse 20 examples and **OK** to hear one.*

The [audio controller](firmware/src/drivers/audio_service.c) gives continuity priority over every effect. [TMR11 drives the piezo on PB9](firmware/src/drivers/buzzer_pwm.c) for both steady tones and sampled effects. TMR6 runs at 8 kHz only during a sampled cue. The separate [Doom branch](https://github.com/sbarisic/OpenScope-2C53T/tree/doom#architecture) uses the same piezo for music and effects.

## Getting started

<a id="first-time-hardware-setup"></a>

For **Toolset, the programmable generator, FM, AM, Band Scan and [Clock](docs/design/sdr.md#reading-the-clock) (ALS162 and HGA22)**, use the [resident build and installation guide](docs/design/resident.md). FM needs both the wideband SDR FPGA image and the matching Radio application.

For **streaming without the resident features**, build **`guest-stream`** from this branch. The [upstream releases](https://github.com/DavidClawson/OpenScope-2C53T/releases) have different feature sets. Use a Linux x86-64 checkout with LF line endings for the firmware and FPGA build.

1. Install the [ARM toolchain and firmware libraries](docs/building.md#prerequisites) and [FPGA prerequisites](fpga/README.md#build). From the repository root, build both FPGA images and the application.

   ```sh
   bash fpga/setup.sh
   bash fpga/build.sh
   make -C firmware guest-stream
   python3 scripts/test_ramfunc_isolated.py --check-bin firmware/build/firmware.bin
   ```

2. Follow the [build checks](docs/design/ch1_streaming.md#reproduce-the-build) and [factory IAP instructions, Path A](docs/install.md#first-time-hardware-setup). Install **`firmware/build/firmware.bin`**. Leave the factory bootloader and option bytes alone. For [later USB updates](docs/design/ch1_streaming.md#subsequent-usb-updates), check that the cache slots are free on your unit before writing them.
3. Build the Windows x64 receiver with the .NET 10 SDK. Run the published executable with the .NET 10 Desktop Runtime.

   ```powershell
   Set-Location tools/OpenScope.Streaming
   dotnet build -c Release
   dotnet test -c Release
   dotnet publish Desktop/Desktop.csproj -c Release -r win-x64 --self-contained false
   ```

## How it works

<a id="hardware"></a>

The AT32F403A runs at 240 MHz with 224 KiB of SRAM. The instrument FPGA design handles triggered capture and measurements. USB Streaming loads a second design for continuous sampling and lossless compression. Resident OpenScope also includes a compressed CAN design, and the Radio application uses a dedicated SDR design. Both applications and all four FPGA designs fit in internal flash. Switching designs restarts the scope without reflashing it.

- [Streaming design, USB protocol and measurements](docs/design/ch1_streaming.md)
- [Radio FPGA and receiver](docs/design/sdr.md) · [FM demodulator](firmware/src/sdr/fm.c) · [Windows FM player](scripts/fm_radio.py)
- [Factory zero references and calibration limits](docs/design/ch1_streaming.md#factory-zero-in-guest-stream)
- [FPGA guide](docs/fpga_guide.md) · [RTL and testbenches](fpga/) · [Hardware pinout](reverse_engineering/HARDWARE_PINOUT.md)
- [Windows receiver source](tools/OpenScope.Streaming/) · [Firmware simulator](emulator/web/) · [Development log](docs/devlog/README.md)

<a id="reverse-engineering"></a>

## Credits

This fork builds on [David Clawson’s OpenScope](https://github.com/DavidClawson/OpenScope-2C53T). Thanks to [@maksidze](https://github.com/maksidze) and [@Stlkv](https://github.com/Stlkv) for [getting the FPGA to start](docs/devlog/2026-08-13-cold-boot-to-scope.md), and to everyone who shared measurements, calibration dumps and fixes. See the [reverse engineering notes](reverse_engineering/README.md) and [contribution guide](CONTRIBUTING.md).

## License

[GNU General Public License v3](LICENSE)

</details>
