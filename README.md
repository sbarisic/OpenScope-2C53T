# OpenScope for the FNIRSI 2C53T

> **Meter safety.** [Automatic voltage checks](docs/design/live_voltage_interlock.md) default to Off. Turning them on enables validation mode and blocks the nine non-voltage functions pending reference measurements. Current and capacitance still require confirmation on the handheld when checks are off.

[Resident OpenScope and SDR](docs/design/resident.md) is an experimental two-application build with separate FPGA packages. Switching applications restarts the scope without reflashing it. Follow the resident installation and update instructions for that layout. The legacy guest instructions below are for instruments without the resident pair.

**Log a multimeter session, capture both scope channels or stream CH1 to Windows.** This is the experimental `continuous-streaming` branch of [David Clawson’s OpenScope](https://github.com/DavidClawson/OpenScope-2C53T). The firmware runs on the original hardware with the case closed.

[Build and install](#getting-started) · [Windows monitor](#record-and-listen-on-windows) · [Meter audio](#meter-audio) · [Standalone SDR](docs/design/sdr.md) · [Button manual](docs/button_manual.md) · [Bench results](docs/design/ch1_streaming.md#dual-image-bench-results)

| Two channels | Spectrum | Audible resistance |
|---|---|---|
| ![10 kHz square and triangle waves on CH1 and CH2](docs/screenshots/readme-scope.png) | ![FFT of the CH1 square wave with the fundamental and odd harmonics marked](docs/screenshots/readme-fft.png) | ![Audio view showing 9.775 kΩ and a steady 1452 Hz tone](docs/screenshots/readme-meter.png) |

*Firmware simulator captures. The first two screens show the same 10 kHz signal in the time and frequency domains.*

> [!WARNING]
> **FNIRSI 2C53T only.** Check the exact model and [back up your unit’s factory calibration](docs/install.md#back-up-your-factory-calibration-first) before installing. Keep a recovery image. Treat readings from this experimental build as provisional.

## Choose a capture mode

For a recording you can play back, use **USB Streaming**. For a close look at fast edges, use **Oscilloscope**. The highest sample rate on the display applies to short captures.

| Goal | On the 2C53T | Source in CH1 Monitor |
|---|---|---|
| Record or listen continuously | MENU → USB Streaming | Analog input |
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

## On the handheld

| MENU · choose an instrument | CH1 / CH2 · acquisition | SELECT · measurements |
|---|---|---|
| ![Mode picker with Oscilloscope, Multimeter, Signal Generator, CAN Monitor, USB Streaming and Settings](docs/screenshots/readme-modes.png) | ![Channel menu with Normal, Peak Detect and Averaging](docs/screenshots/readme-acquire.png) | ![Measure menu with the Levels readout highlighted](docs/screenshots/readme-readout.png) |

*Mode picker captured over USB from a 2C53T. Scope menus shown with simulator inputs.*

- **Oscilloscope** — Choose **Levels** for DC measurements or **Counter** for independent CH1 edge counting. The trigger level is shown in volts. Use **PRM** for FFT, Split, Waterfall and X-Y. [Display settings](docs/design/display_refresh.md) cover persistence, envelopes and the Performance and Quality profiles.
- **[Signal generator](docs/button_manual.md#signal-generator-mode)** — SELECT cycles waveforms. OK toggles the GEN output.
- **[Passive CAN monitor](docs/design/can_monitor.md)** — Switch between live IDs and rolling history, filter frames and inspect bytes in hex, decimal or binary. Classical CAN and CAN FD decoding still need validation against a reference bus.
- **[Multimeter](docs/button_manual.md#multimeter-mode)** — MOVE opens the function picker. PRM opens Big, Graph, Stats, Limits, Fuse and Audio. Fuse is available in DC voltage. Fast continuity follows the meter chip’s dedicated contact signal and counts brief interruptions.

## Meter audio

Choose **MOVE → DC Voltage, AC Voltage or Resistance → OK**, then **PRM → Audio → OK**. Press **SELECT** to edit options, **TRIGGER** to reset the peak and **OK** to hold the reading and mute monitoring.

| Choose a function | Choose Audio | Set the pitch span and alarms |
|---|---|---|
| ![Meter function picker with Resistance selected](docs/screenshots/readme-function.png) | ![View picker with Audio selected and Fuse disabled for resistance](docs/screenshots/readme-views.png) | ![Audio options with logarithmic pitch and independent low and high alarm settings](docs/screenshots/readme-options.png) |

*These three screens came from the connected 2C53T over USB.*

- **Voltage** rises in pitch with magnitude. Choose a 2, 5, 12 or 24 V span. Negative DC produces a pulsing tone. Positive DC and AC produce steady tones. Pitch is silent within ±5 mV.
- **Resistance** uses a higher pitch for lower readings. Choose a logarithmic scale or a fixed span from 10 Ω to 1 MΩ. Open probes are silent. A valid reading above the pitch span produces one warning.
- **Alerts** work independently of pitch. Set high and low limits, a repeat interval and peak sensitivity. Alerts can only catch values the meter chip reports.

| Settings → Sound and Light | Preview |
|---|---|
| ![Separate levels for interface sounds, notifications and continuity](docs/screenshots/readme-sound.png) | ![Sound preview list with key click, confirm, back, function, hold, release and startup](docs/screenshots/readme-preview.png) |

*Simulator captures. In [Preview](docs/button_manual.md#sound-and-light), use the arrows to browse 20 examples and OK to hear one.*

The [audio controller](firmware/src/drivers/audio_service.c) gives continuity priority over every effect. [TMR11 drives the piezo on PB9](firmware/src/drivers/buzzer_pwm.c) for both steady tones and sampled effects. TMR6 runs at 8 kHz only during a sampled cue. The separate [Doom branch](https://github.com/sbarisic/OpenScope-2C53T/tree/doom#architecture) uses the same piezo for music and effects.

## Getting started

<a id="first-time-hardware-setup"></a>

Build **`guest-stream`** from this branch. The [upstream releases](https://github.com/DavidClawson/OpenScope-2C53T/releases) have different feature sets. Use a Linux x86-64 checkout with LF line endings for the firmware and FPGA build.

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

The AT32F403A runs at 240 MHz with 224 KiB of SRAM. It loads one of two designs into the Gowin FPGA at boot. The instrument design handles triggered capture and measurement. The streaming design spends the same FPGA resources on continuous sampling and lossless compression. Both ship in one firmware file.

- [Streaming design, USB protocol and measurements](docs/design/ch1_streaming.md)
- [Factory zero references and calibration limits](docs/design/ch1_streaming.md#factory-zero-in-guest-stream)
- [FPGA guide](docs/fpga_guide.md) · [RTL and testbenches](fpga/) · [Hardware pinout](reverse_engineering/HARDWARE_PINOUT.md)
- [Windows receiver source](tools/OpenScope.Streaming/) · [Firmware simulator](emulator/web/) · [Development log](docs/devlog/README.md)

<a id="reverse-engineering"></a>

## Credits

This fork builds on [David Clawson’s OpenScope](https://github.com/DavidClawson/OpenScope-2C53T). Thanks to [@maksidze](https://github.com/maksidze) and [@Stlkv](https://github.com/Stlkv) for [getting the FPGA to start](docs/devlog/2026-08-13-cold-boot-to-scope.md), and to everyone who shared measurements, calibration dumps and fixes. See the [reverse engineering notes](reverse_engineering/README.md) and [contribution guide](CONTRIBUTING.md).

## License

[GNU General Public License v3](LICENSE)
