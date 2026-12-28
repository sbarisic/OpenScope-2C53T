# OpenScope for the FNIRSI 2C53T

The **continuous-streaming** branch turns the 2C53T into a two-channel scope, logging multimeter, programmable signal generator, passive CAN monitor and radio receiver. You can use the instruments on the handheld, record measurements in Windows or control the device from Python over USB.

| Choose a mode | SDR | Scope views |
| --- | --- | --- |
| ![All eight destinations in the OpenScope mode picker](docs/screenshots/readme-modes.png) | ![Radio apps on the handheld](docs/screenshots/readme-sdr-home.png) | ![The five scope views with Time checked and Split highlighted](docs/screenshots/readme-scope-views.png) |

[Handheld controls](#on-the-handheld) · [Capture rates](#choose-a-capture-mode) · [Windows monitor](#record-and-listen-on-windows) · [FM audio](#broadcast-fm-on-windows) · [Build and install](#getting-started) · [USB commands](docs/design/rs3.md#usb-control)

> [!WARNING]
> This experimental firmware targets the **FNIRSI 2C53T**. [Back up the factory calibration](docs/install.md#back-up-your-factory-calibration-first) and keep a recovery copy for your device. Check the [firmware layout](#getting-started) before flashing. Treat measurements as provisional.
>
> [Automatic voltage checks](docs/design/live_voltage_interlock.md) default to **Off**. Enabling them currently blocks all nine non-voltage functions pending validation. Current and capacitance still require confirmation on the handheld. The voltage input cannot detect connections on the current jacks.

## On the handheld

Press **MENU**, navigate with the arrows and press **OK** (the blue play/pause button). The four cells along the bottom line up with **MOVE**, **SELECT**, **TRIGGER** and **PRM**. In a choice menu, the highlight follows the cursor. The checkmark or square marks the active value until you confirm. **MENU** cancels.

| Main menu | What you can do |
|---|---|
| [Oscilloscope](#oscilloscope) | Trigger two channels, measure timing and levels, inspect frequency content and compare X-Y traces. |
| [Multimeter](#multimeter) | Choose among 11 functions and six views. Log filtered readings and continuity events on a PC. |
| [Signal Generator](#signal-generator) | Generate standard waveforms or program custom shapes, bursts and sequences. |
| [Toolset](#toolset) | Check either probe against GEN or inspect [battery voltage, runtime and power modes](#battery-diagnostics). |
| [CAN Monitor](#can-monitor) | Inspect live identifiers, frame history, filters, bus timing and decoder statistics. |
| [USB Streaming](#stream-ch1-and-listen) | Send continuous CH1 samples to a PC for recording, spectrum analysis or audio. |
| [Settings](#settings) | Set display, sound, startup and measurement preferences. Find utilities below Save. |
| [SDR](#radio) | Explore the spectrum, scan a band, listen to AM or FM and decode radio time signals. |

RS3 stores three applications and four FPGA designs on the device. Opening SDR, CAN Monitor or USB Streaming restarts the scope and briefly disconnects USB. Routine switching leaves flash intact. Stop recording, turn off GEN and disconnect external inputs before changing applications.

The handheld screenshots come from the 2C53T over USB with the inputs disconnected, except where a caption identifies a simulator or an earlier bench test.

<a id="instruments"></a>

### Oscilloscope

| Time | FFT | Acquisition |
| --- | --- | --- |
| ![10 kHz square and triangle waves on CH1 and CH2](docs/screenshots/readme-scope.png) | ![CH1 fundamental and odd harmonics](docs/screenshots/readme-fft.png) | ![Normal, Peak Detect and Averaging in the channel menu](docs/screenshots/readme-acquire.png) |

*Simulator examples. The first two panels show the same 10 kHz input.*

- **PRM → View** selects Time, FFT, Split, Waterfall or X-Y. Split pairs a waveform with its spectrum. Waterfall shows how the spectrum changes over time.
- **CH1 / CH2** opens the channel menu for enable, selection, coupling, probe factor and acquisition. Choosing a different acquisition mode can adjust the timebase.
- **MOVE** selects what the arrows adjust. **TRIGGER** sets Auto, Normal or Single, the source and edge, and the level in volts.
- **SELECT** opens cursors, mask testing and the readout picker. Choose Basic, Levels, Timing, [DC Levels](docs/design/ch1_streaming.md#dc-levels-on-the-scope) or Counter. **OK** controls Run/Stop.

See the [button manual](docs/button_manual.md), [factory zero notes](docs/design/ch1_streaming.md#factory-zero-in-guest-stream) and [display pipeline](docs/design/display_refresh.md).

### Multimeter

| MOVE · Function | Big | PRM · View |
| --- | --- | --- |
| ![Eleven function icons with DC Volts selected](docs/screenshots/readme-function.png) | ![Live DC voltage and minimum and maximum readings](docs/screenshots/readme-meter-big.png) | ![Six meter views with Audio highlighted](docs/screenshots/readme-views.png) |

**MOVE**, **LEFT** or **RIGHT** opens Function from the main reading. Choose DC or AC volts, DC or AC current in mA or A, resistance, continuity, diode, capacitance or temperature. **AUTO** selects between AC and DC voltage. **OK** holds the display.

| View | What it shows |
|---|---|
| Big | Large digits with the unit and reading range. |
| Graph | Scrolling history with an automatically scaled vertical axis. |
| Stats | Minimum, maximum, average, peak-to-peak and histogram. |
| Limits | Low and high thresholds, pass/fail counts and the last failure. |
| Fuse | Estimated current from voltage drop in DC Volts. Choose Detail, Table, Scan or Types. |
| [Audio](#meter-audio) | Variable pitch, threshold alarms and peak cues in DC Volts, AC Volts and Resistance. |

Unavailable views stay visible and dimmed. [Fast continuity](docs/button_manual.md#fast-continuity) uses the dedicated contact signal to count brief interruptions. The [Windows logger](#log-voltage-current-resistance-or-continuity) records these as events.

### Signal Generator

| Basic generator | Programmable generator | Point editor |
| --- | --- | --- |
| ![A sine period between two vertical markers with output off](docs/screenshots/readme-generator.png) | ![Stopped continuous program with trigger, idle and library controls](docs/screenshots/readme-awg.png) | ![Custom waveform with a control point selected](docs/screenshots/awg-point.png) |

*The first two screens show the output stopped. The third is an earlier point editor capture.*

**SELECT** cycles sine, square, triangle, sawtooth, full-wave and half-wave rectified sine, pulse and noise. **PRM** steps through frequency presets. **OK** toggles the output.

**MOVE** stops basic playback and opens the [programmable generator](docs/programmable_generator.md). Edit points and segments, set the trigger and idle level, then choose Continuous, One shot, Burst or Sequence. The library holds 16 presets. **TRIGGER** stops programmable playback.

### Toolset

| Toolset | Probe compensation | Power modes |
| --- | --- | --- |
| ![CH1 Probe, CH2 Probe and Battery Diagnostics](docs/screenshots/readme-toolset.png) | ![Measured edge error on a 1 kHz GEN loopback](docs/screenshots/probe-compensation.png) | ![Normal checked while Eco is highlighted](docs/screenshots/readme-battery-power.png) |

Choose **CH1 Probe** or **CH2 Probe** for the [10× compensation procedure](docs/button_manual.md#toolset-and-probe-compensation). The middle screenshot shows a previous GEN loopback. Adjust the probe trimmer toward **0.00%** edge error. Positive values indicate overshoot and negative values indicate rounding. This leaves factory calibration unchanged.

### Battery diagnostics

| Summary | Sensor data | Battery gauge |
| --- | --- | --- |
| ![Battery voltage and history with four softkeys](docs/screenshots/readme-battery.png) | ![ADC samples, supply estimate and charger pins above the voltage graph](docs/screenshots/readme-sensors.png) | ![Gauge dialog with Cancel selected and a saved reference of 4.016 V](docs/screenshots/readme-cancel.png) |

Open **MENU → Toolset → Battery Diagnostics**. Each softkey opens a menu. Arrows browse, **OK** applies and **MENU** cancels.

| Key | Menu | Choices |
|---|---|---|
| MOVE | Graph span | Last 15, 30 or 60 seconds. Zooming preserves the samples. |
| SELECT | Power mode | Normal, Eco at 20% backlight, or Off after 10 s. The last choice dims to 10% before switching off the backlight. |
| TRIGGER | Full charge | Set the current voltage as 100% or restore the default scale. Also available under **Settings → Battery gauge**. |
| PRM | View | Summary shows time left. Sensor data shows ADC readings, sample spread, supply estimate and charger pins. |

Tap **SELECT** once to wake a dark screen. Eco and timed screen-off pause scope acquisition. Leaving Diagnostics restores Normal. A charging indication describes the charger pins. The device has no battery current sensor.

**Time left** needs at least 60 seconds of steady discharge. USB pauses estimation. A custom full-charge reference can produce readings above 100% if the voltage later rises. The reference affects only the gauge. The USB command `battery history` exports up to 60 one-minute battery averages from RAM. Read them before restarting or switching apps. See [battery measurement and estimation](docs/design/battery.md).

<details>
<summary>Battery discharge over ten runs in Normal mode</summary>

The [337 averages](docs/validation/battery/discharge-10runs.csv) cover **4 h 48 min 30 s** of battery operation. The final complete minute averaged **3.304 V**. The last battery-only reading was **3.301 V**. Extrapolating the last run gives roughly five hours to the firmware threshold. The test stopped before shutdown and excluded USB time.

![Ten discharge runs in Normal mode, with USB breaks marked and run 10 highlighted.](docs/validation/battery/discharge-10runs.png)

See the [bench results and limitations](docs/validation/battery/README.md) and [how the gauge estimates capacity and consumption](docs/design/battery.md#capacity-and-consumption).

</details>

### CAN Monitor

| Live IDs | PRM · Input | AUTO · Statistics |
| --- | --- | --- |
| ![CAN Monitor waiting for frames with differential input](docs/screenshots/readme-can.png) | ![Differential source, voltage threshold, nominal and FD timing](docs/screenshots/readme-can-input.png) | ![Frame counts and acquisition errors with no bus attached](docs/screenshots/readme-can-stats.png) |

The [CAN monitor](docs/design/can_monitor.md) listens passively. It cannot transmit, acknowledge frames or terminate the bus. The top line shows bus speed in **kbps** after timing locks. **dt (ms)** measures the interval between consecutive frames with the same ID.

**MOVE** switches between Live IDs and History. **SELECT** inspects bytes, **TRIGGER** opens display or capture filters and **PRM** opens input setup. In frame details, PRM cycles hex, decimal and binary. **OK** pauses or resumes the lists.

Classical CAN passed isolated bench tests from 10 kbit/s to 1 Mbit/s. The SWCAN preset includes wake detection and a GMLAN identifier breakdown. SWCAN and CAN FD still need physical bus validation.

### Radio

Choose **MENU → SDR** and confirm the restart. The receiver uses CH1 and one tuner. Select **OpenScope** from the Radio menu to return.

| Spectrum | Band Scan | Radio settings |
| --- | --- | --- |
| ![Spectrum and waterfall centered on 162 kHz](docs/screenshots/readme-spectrum.png) | ![Completed sweep from 0 to 6.25 MHz](docs/screenshots/readme-scan.png) | ![CH1 range, peak snap, AM filter, volume, system settings and diagnostics](docs/screenshots/readme-sdr-settings.png) |

- **Spectrum** pairs the live trace and waterfall with a shared color scale. Select a 50, 10 or 2 kHz span.
- **Band Scan** sweeps up to 6.25 MHz. Move the cursor, zoom, snap to a peak and press **OK** to tune. The sweep samples successive windows and can miss brief signals.

| AM Radio | FM Radio | Clock |
| --- | --- | --- |
| ![AM tuner and speaker controls](docs/screenshots/readme-am.png) | ![FM dial, aliased frequency and USB mono output](docs/screenshots/readme-fm.png) | ![ALS162 and HGA22 searching with no antenna attached](docs/screenshots/readme-clock.png) |

- **AM Radio** plays through the handheld speaker. Choose a narrow, medium or wide filter.
- **FM Radio** sends mono audio to the [Windows FM player](#broadcast-fm-on-windows). The nominal dial covers 87.50–108.00 MHz by undersampling. Multiple dial settings can share one digital frequency.
- **Clock** listens for France’s ALS162 at 162 kHz and Hungary’s HGA22 at 135.6 kHz together. It fills in fields as evidence accumulates. Dashes mean unknown and Holdover advances a previous reading. Leaving Clock stops reception. See [decoding and timing limits](docs/design/sdr.md#reading-the-clock).

The captures illustrate the controls. For reception evidence see the [FM pilot measurement](docs/validation/fm/README.md) and [receiver notes](docs/design/sdr.md).

### Settings

| OpenScope settings | System settings | Save and utilities |
| --- | --- | --- |
| ![System settings, sound, startup and display preferences](docs/screenshots/readme-settings.png) | ![Display theme picker with Dark Blue active](docs/screenshots/readme-theme.png) | ![Save above the divider and Battery gauge below it](docs/screenshots/readme-save.png) |

**System settings** shares the display theme, key volume and alert volume across all three applications. Open it from OpenScope Settings or Radio Settings, or press **SAVE** on the CAN list or Radio home screen. Choose Dark Blue, Classic Green, High Contrast or Night Red. Confirm a value with **OK** and choose **Save** to keep it after restart.

OpenScope also has startup mode, automatic shutdown, channel defaults, math, persistence, envelope display and Performance or Quality rendering. Below **Save**, look for Battery gauge, instrument shortcuts and the resistor calculator. Component tester and Bode plot use demo data. The [button manual](docs/button_manual.md#settings-mode) covers the utilities and diagnostic entries.

<details>
<summary>Power controls and built-in demos</summary>

| Power off | Pulse Flight | Utah Teapot |
| --- | --- | --- |
| ![Simulated power prompt with Cancel selected](docs/screenshots/readme-power.png) | ![Pulse Flight ready to launch](docs/screenshots/readme-flight.png) | ![Rotating wireframe demonstration](docs/screenshots/readme-teapot.png) |

In OpenScope or SDR, tap **POWER** to open the prompt with Cancel selected. **RIGHT → OK** shuts down. Holding POWER for four seconds also shuts down. The left image is a simulator capture.

Open **Settings → Pulse Flight** and tap **UP** to launch or boost. **OK** pauses. **Utah Teapot** displays a rotating wireframe. Press **MENU** to return.

</details>

## Meter audio

Press **MOVE**, select **DC Volts**, **AC Volts** or **Resistance** and confirm with **OK**. Then choose **PRM → Audio → OK**. Press **SELECT** to edit options, **TRIGGER** to reset the peak and **OK** to hold the reading and mute monitoring.

| Audible resistance | Monitoring options | Sound preview |
| --- | --- | --- |
| ![Simulated resistance reading and pitch](docs/screenshots/readme-meter.png) | ![Pitch span and independent alarm settings](docs/screenshots/readme-options.png) | ![Sound effects with Key click selected](docs/screenshots/readme-preview.png) |

*The first two screens use simulated readings. The third is a device capture of Settings → Sound and light → Preview.*

- **Voltage** rises in pitch with magnitude. Choose a 2, 5, 12 or 24 V span. Negative DC produces a pulsing tone. Positive DC and AC produce steady tones. Pitch is silent within ±5 mV.
- **Resistance** uses a higher pitch for lower readings. Choose a logarithmic scale or a fixed span from 10 Ω to 1 MΩ. Open probes are silent. A valid reading above the pitch span produces one warning.
- **Alerts** work independently of pitch. Set high and low limits, a repeat interval and peak sensitivity. Alerts can only catch values the meter chip reports.

Adjust [interface, alert and continuity levels](docs/screenshots/readme-sound.png) independently. In [Preview](docs/button_manual.md#sound-and-light), browse 20 examples and press **OK** to hear one. The [audio controller](firmware/src/drivers/audio_service.c) gives continuity priority over effects. The [Doom branch](https://github.com/sbarisic/OpenScope-2C53T/tree/doom#architecture) uses the same piezo for music and effects.

## Choose a capture mode

For a continuous CH1 recording, use **USB Streaming**. For a close look at fast edges, use **Oscilloscope**. The highest sample rate on the display applies to short captures.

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

Use [**Recordings**](docs/screenshots/readme-recordings.png) to reopen a session, inspect an interruption or export CSV. You can review another recording while capture continues. **Follow Live** returns the meter graph to the latest segment. The Windows screenshots use simulated signals.

[Windows guide, file formats and recovery](tools/OpenScope.Streaming/README.md)

### Stream CH1 and listen

![CH1 Monitor plotting a simulated 500 Hz waveform over a 10 ms window at 250 kS/s](docs/screenshots/readme-monitor.png)

*This plot uses simulated input. During live USB Streaming the sample protocol owns the serial port. Stop and exit streaming before taking handheld screenshots or using the shell.*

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

1. On RS3 or a [resident pair](docs/design/resident.md), select **MENU → SDR** and confirm the restart. Open **FM Radio** and connect the passive antenna to CH1.
2. Close other serial clients, including OpenScope Monitor. From the repository root, install the player dependencies and find the scope’s USB serial number.

   ```powershell
   python -m pip install pyserial numpy scipy sounddevice
   python -m serial.tools.list_ports -v
   python scripts/fm_radio.py --serial YOUR_USB_SERIAL
   ```

3. Tune from either the player or the scope. **PRM** seeks a stereo pilot. Use **Up/Down** for receiver volume and the Windows player slider for local volume. The PC plays 48 kHz mono. The handheld piezo stays silent in FM mode.

## Getting started

<a id="first-time-hardware-setup"></a>

**Identify your installed layout first.** The same repository builds several firmware variants. Follow the guide for the one on your device.

| Layout | When to use it | Instructions |
|---|---|---|
| **RS3** | OpenScope, SDR and CAN Monitor with shared services and independent updates. The documented migration starts from a verified RS2 installation. | [Build and rehearse](docs/design/rs3.md#build-and-rehearse) · [Install and recover](docs/design/rs3.md#first-install-and-recovery) · [Update a component](docs/design/rs3.md#subsequent-updates) |
| **RS2** | Earlier resident pair with OpenScope and SDR. CAN runs inside OpenScope. | [Resident build and recovery](docs/design/resident.md) |
| **guest-stream** | Standalone streaming build without the resident applications. | [Build and install](#standalone-streaming-build) |

For a factory unit, start with the [installation guide](docs/install.md). The [upstream releases](https://github.com/DavidClawson/OpenScope-2C53T/releases) have different feature sets. Keep your backups outside Git. Only send the documented complete image for your layout to the factory updater. Individual RS3 packages require the manager.

### Standalone streaming build

Use a Linux x86-64 checkout with LF line endings. These commands apply to **guest-stream** only.

1. Install the [ARM toolchain and firmware libraries](docs/building.md#prerequisites) and [FPGA prerequisites](fpga/README.md#build). From the repository root, build both FPGA images and the application.

   ```sh
   bash fpga/setup.sh
   bash fpga/build.sh
   make -C firmware guest-stream
   python3 scripts/test_ramfunc_isolated.py --check-bin firmware/build/firmware.bin
   ```

2. Follow the [build checks](docs/design/ch1_streaming.md#reproduce-the-build) and [factory IAP instructions, Path A](docs/install.md#first-time-hardware-setup). Install **`firmware/build/firmware.bin`**. Leave the factory bootloader and option bytes alone. For [later USB updates](docs/design/ch1_streaming.md#subsequent-usb-updates), check that the cache slots are free on your unit before writing them.

### Windows application

Build the Windows x64 receiver with the .NET 10 SDK. Run the published executable with the .NET 10 Desktop Runtime.

```powershell
Set-Location tools/OpenScope.Streaming
dotnet build -c Release
dotnet test -c Release
dotnet publish Desktop/Desktop.csproj -c Release -r win-x64 --self-contained false
```

## How it works

<a id="hardware"></a>

The AT32F403A runs at 240 MHz with 224 KiB of SRAM. The [RS3 layout](docs/design/rs3_map.md) fits a boot manager, three applications, a shared library and four compressed FPGA images in 1 MiB of internal flash. The manager uses two external flash caches for updates and rollback.

| Application | FPGA design | Role |
|---|---|---|
| OpenScope | Instrument | Triggered scope captures, meter communication and measurement tools |
| OpenScope | Streaming | Continuous CH1 sampling and lossless compression |
| CAN Monitor | CAN | Passive frame acquisition |
| SDR | Radio | CH1 downconversion for spectrum, audio and clock decoding |

The shared library supplies fonts, menus, themes, audio mixing, battery estimation and a common USB command set. Each app owns its USB transport. The [RS3 USB guide](docs/design/rs3.md#usb-control) covers remote keys, status, screenshots and application changes. For a read-only check, close other serial clients and run the following from the repository root.

```sh
python -m pip install pyserial
python -m serial.tools.list_ports -v
python scripts/rs3_usb.py info --serial YOUR_USB_SERIAL
python scripts/rs3_usb.py battery --serial YOUR_USB_SERIAL
```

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
