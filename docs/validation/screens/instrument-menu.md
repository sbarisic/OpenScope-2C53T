# Instrument navigation on continuous-streaming

These are device checks. Simulator coverage is listed separately below.
Record the build, FPGA revision and result for each check. Keep each run
under a minute. Start with all leads removed and generator output off.

| Check | Action | Expected result |
|---|---|---|
| IM-01 | From each instrument, press MENU and navigate both columns. Cancel and reopen. | The current mode starts highlighted. Arrows wrap within the column and skip unavailable items. No relay or generator output changes while browsing. |
| IM-02 | Switch between Scope, Meter, Generator and Settings in each direction. Leave Meter immediately during startup. | Only the chosen instrument starts. A delayed meter request cannot restore the meter mux after exit. |
| IM-03 | Hold MENU for 500 ms in a submenu, a meter picker and a Settings app. Then release. | One mode picker opens. Releasing MENU keeps it open. A short MENU backs up one level. |
| IM-04 | Enter CAN Monitor. Open a detail page, back out, then exit from the list. Select USB Streaming and exit with OK. | Each exit returns to Select mode after shutdown. MENU cannot restart the old tool. OK never passes through to the next instrument. |
| IM-05 | Repeat via the two Settings entries. Disconnect and reconnect the PC stream. | A lost host leaves the streaming tool waiting. Explicit exit returns to the picker. Verify fresh scope frames after leaving CAN. |
| IM-06 | Open CH2 while disabled. Browse Coupling and Probe, cancel, then toggle Enabled and choose Select channel. | No state changes until confirmation. Disabling the trigger source moves the trigger to the remaining enabled channel. |
| IM-07 | In Time at 6.40 us/div, use either channel's Acquire menu. Try cancel, Peak Detect, then LEFT and RIGHT. | The preview leaves the timebase alone. OK applies 2.56 us/div. Peak skips 6.40 us/div in both directions. Both channels use the same setting. |
| IM-08 | Choose Averaging from a fast rate. Move LEFT. Restore Normal. Repeat on STOP, completed Single and mask hold. | Averaging stops at 64 us/div. Normal restores all steps. Old samples keep their captured time scale. Resume explicitly. |
| IM-09 | Use each labelled softkey, including the first tap with hidden labels. Try the PRM guide and TRIGGER shortcuts in Time and Split. | Menus stay visible for over five seconds. A shortcut leaves no delayed tap. An unlabelled button has no effect. |
| IM-10 | Watch a menu over a live trace, persistence, FFT, Split and Waterfall. Change rows, close a child and switch roots. Repeat with each theme. | No flashing, stale pixels or clipped text. Checkmarks follow confirmed values. Capture and meter tasks remain responsive. |
| IM-11 | Record display and acquisition counters, stack margins and USB responsiveness before, during and after a popup. | Compare with the same input, rate, view and build flags. Record any throughput or latency regression. |

## Offline coverage

Run `make -C emulator/web test`. The native tasks drive simulated converters
and the 320 x 240 panel. The separate tool fixture substitutes delayed CAN
and streaming services. It checks routing and exit ordering without running
the physical SPI, DMA or USB interfaces. The regular web simulator greys out
both tools. Run the browser parity check with a fresh browser build.

The USB command `ui dump` reports `picker`, `child`, `row`, `checked`,
`depth`, `acq_requested` and `acq_active`. Row numbers start at zero.
A checked value of -1 indicates no current choice. The helper
`Scope.pick_scope` in [bench.py](../../../scripts/bench.py) verifies the
menu path before confirming a row.
