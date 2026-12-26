# OpenScope for Windows

Use **Multimeter** to record slow changes over hours, **Oscilloscope** to inspect individual captures, or **Streaming** to save continuous CH1 samples. The Windows application uses .NET 10 WPF with the system Fluent theme. The sidebar button hides the labels to give the graph more room. Choose System, Light or Dark plots at the bottom of the expanded sidebar. This choice affects the graphs independently of Windows controls.

## Switch instruments over USB

Press **Connect** once. Windows follows the active instrument on the handheld. Use the sidebar or the handheld **MENU** picker to switch between **Oscilloscope**, **Multimeter** and **Streaming**. The first connection reads the current mode. To switch from Windows, select the desired page after connecting.

- **Streaming** and **Diagnostics** share the streaming FPGA image. Changing images restarts the scope. Leave USB connected while the app finds the same device again.
- Switching away from **Multimeter** pauses an active meter file. Returning resumes the same file with a gap. Use the global stop button to finish it while away.
- Changing instruments ends an active scope or raw stream capture. Windows asks before a sidebar change. Start a new capture manually when you return.
- **Recordings** stays open during handheld changes. Settings and Signal Generator have no live PC page. CAN Monitor suspends USB control until you exit it on the handheld.

## Live voltage interlock

Automatic voltage checks default to Off. The meter status shows the handheld policy. Enabling checks on this experimental build blocks all non-voltage functions until independently validated. A Windows request for current needs physical OK on the handheld. Cancel a remote request with **Cancel check** or use MENU on the meter. An interlock retry requires a fresh physical OK. A reconnect observes the device without resending the request.

While checking, the live number clears. The recording continues with a gap. Version 2 `.osmeter` files store each check as an event with the target, reason and any measured voltage. CSV includes the request ID, epoch, phase, reason, target, voltage type and microvolts. Check readings stay out of statistics and continuity counts. The viewer can still open version 1 files.

With older firmware the app can read supported functions and request voltage. Use the handheld for other functions. See the [validation limits](../../docs/design/live_voltage_interlock.md).

## Log the meter

1. On the 2C53T choose **MENU → Multimeter → OK**. Connect USB and select **Multimeter** in the app. Select the matching port and press **Connect**. Close other programs using the port.
2. Check the active function. Use **MOVE** on the handheld or choose a function on Windows and press **Apply**. Watch the status line and handheld for checks and confirmation. Connecting and browsing functions leave the instrument unchanged.
3. Press **Record session** and choose a new `.osmeter` filename. Each confirmed change starts a segment. Returning to a previous function starts another segment. A prefix change within a function stays in the same segment.
4. Choose a segment to review earlier readings. **Fit** shows its full interval. Zoom with the wheel or +/−, drag to pan, or use the timeline slider. The large number stays live. **Follow Live** returns the plot to the latest segment.
5. Press **Stop recording** to finish the file. The same action is available while browsing **Recordings**. Reopen the file to review the saved history.

![Simulated DC voltage session on Windows](../../docs/screenshots/readme-meter-pc.png)

| Handheld function | PC graph and statistics |
| --- | --- |
| DC and AC voltage | V |
| DC and AC current, separate mA and A functions | A |
| Resistance | Ω |
| Continuity | Contact and open intervals, with Fast break markers |

The large value and CSV retain the filtered reading's display precision and unit. Min, average and max include each fresh numeric reading in the visible interval, including repeated values. OL, invalid reports, losses and stale readings have no numeric value. **HOLD** freezes the handheld number. The PC continues collecting live values and records HOLD and resume events.

In continuity mode, select an event to center the graph on it. Fast mode counts confirmed brief interruptions separately from releases. Threshold mode shows observed contact changes only. The detector timestamp is a confirmation or transition time. It cannot measure exact pulse width. The event list shows up to 1,000 recent events in view. Zoom in for earlier events or export the whole session.

![Simulated continuity events in Recordings](../../docs/screenshots/readme-recordings.png)

## Review a file

Open **Recordings → Open recording**. Review runs separately from acquisition. The reader slows down while recording and pauses expensive indexing and graph work when the writer queue grows.

| File | Analysis |
| --- | --- |
| `.osmeter` | Select a segment, inspect statistics and events, or **Export CSV…**. Choose the visible interval or the whole session. Use **Fit** before exporting a complete segment. |
| `.scope.jsonl` | Step through separate captures or enter a capture number and press Enter. Choose the channel on a pair. **Spectrum** uses one time-ordered capture with known timing. Marked CH1 lane pairs are reconstructed from both original lanes. Voltage is relative to that capture’s mean. |
| `.u8` with matching `.jsonl` | Open either file. The index supplies the sample rate, offsets and missing time. The FFT uses 8,192 uninterrupted samples from the left edge. **Play from here** starts at that edge and preserves gaps as silence. Disconnect live streaming before file playback. |

Click two plotted points to read cursor differences. At overview zoom, the graph keeps extrema per interval. Zoom in for sample-level positioning. With the plot focused, use Left/Right to pan or +/− to zoom. An unknown timebase is displayed in samples. No time continuity is assumed between separate scope captures.

For live CH1 listening and recording, choose **MENU → USB Streaming** on the handheld. This restarts into the streaming FPGA configuration. Wait for **Waiting for PC**, then choose **Streaming** on Windows. The **Diagnostics** page contains the pattern sources and qualification controls. See [rates, files and audio](../../docs/design/ch1_streaming.md).

## Recovery and compatibility

- Meter logging requires the default `guest-stream` build with the [filtered meter protocol](../../docs/design/remote_protocol.md#filtered-meter-log-v1). Older firmware still supports its existing functions. The app will not substitute raw meter snapshots for filtered readings.
- A disconnected meter leaves a gap. The PC waits for the same USB serial and follows the current function on reconnect, without sending the last selection again. Leave the app running. Stopping or exiting ends the session. Scope and CH1 stream recordings require a fresh manual start after disconnect.
- A meter file is a versioned SQLite database. Keep any adjacent SQLite journal with an interrupted file. A missing clean-close marker appears as **Incomplete session**. Export readable committed rows to a new file. A full disk or full recording queue stops the writer. Check its status before continuing.
- Keep the raw stream and its index together with identical stems. The reader checks index ordering and sample offsets and reports incomplete recordings. A readable prefix can be inspected without rewriting the source. Same-size file substitutions cannot be detected from offsets alone.
- CSV uses UTF-8, UTC timestamps, milliseconds from recording start, segment and function, kind, value, unit, detail, session sequence, source tick, boot label and generation. Host markers use sequence −1. Event rows leave numeric fields blank.

## Build and check

Run in this directory with the .NET 10 SDK on Windows.

```powershell
dotnet build -c Release
dotnet test -c Release
dotnet publish Desktop/Desktop.csproj -c Release -r win-x64 --self-contained false
```

Keep the entire `Desktop/bin/Release/net10.0-windows/win-x64/publish` directory together. Run **OpenScope.Monitor.exe** with the Windows x64 .NET 10 Desktop Runtime. The directory includes the native SQLite library.

## Validation

- The Windows replay suite covers a simulated day at six readings per second (518,400 readings), mixed units, repeated values, HOLD, segment changes, overflow, wraparound, contact-only files, paired captures, interleaved CH1, invalid data and gaps. At 250 kS/s, a missing 5,000 samples produced exactly 960 silent output frames at 48 kHz.
- With a simulated 250 kS/s writer, both the baseline and a run indexing a sparse 4 GiB + 64 KiB recording with 500 seeks completed with zero gaps or dropped samples. This short run measures the PC file path. Sustained USB throughput depends on the system and chosen workload.
- On a 2C53T with leads removed, all eight selectors confirmed over USB in one session with nine segments. A separate check used injected handheld key events and forced a serial close. Eight filtered values arrived during HOLD. Logging resumed in the same segment after reconnect. The open resistance and continuity inputs reported OL. No reference-load accuracy or physical break-duration test was performed.
- Relative to the preceding meter audio build, the firmware grew from 727,084 to 729,264 bytes. RAM free below the handoff area went from 9,760 to 8,256 bytes. The runtime sample reported 7,752 bytes of minimum free heap and 471 and 149 free stack words for display and buzzer respectively. The firmware host suites, RAM installer check and 29 native simulator screens passed.
