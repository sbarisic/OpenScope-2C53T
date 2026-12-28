# OpenScope 2C53T - Button & Navigation Manual

Physical buttons include **POWER**, **TRIGGER**, **MENU**, **AUTO**, **SAVE**, **CH1**, **CH2**, **PRM**, **SELECT**, **UP**, **DOWN**, **LEFT**, **RIGHT**, **OK**, **MOVE**

Emulator (`emulator/run_emulator.sh`, see `emulator/README.md`): click the key panel under the LCD, or type `M`=MENU, `A`=AUTO, `S`=SAVE (also saves a viewer screenshot), `1`=CH1, `2`=CH2, `P`=PRM, `Space`=SELECT, `T`=TRIGGER, `V`=MOVE, Arrows, `Enter`=OK. POWER has no key there.

---

## Power off

Tap **POWER** in OpenScope or SDR to open **Power off?** with **Cancel**
selected. Press **RIGHT** or **DOWN** to highlight **OK**, then press the
physical **OK** button to shut down. **LEFT** or **UP** selects **Cancel**.
Press **MENU** or confirm **Cancel** to return. The dialog also closes
after 30 seconds without input.

For direct shutdown, hold **POWER** continuously for **4 seconds**.
The bar fills while you hold it. Releasing early leaves the dialog open
with **Cancel** selected. Release the power button used to start the
instrument before making a new shutdown request.

## Mode Switching

Press **MENU** to open **Select mode**. The highlight starts on the running
instrument. UP and DOWN wrap within a column. LEFT and RIGHT switch columns.
Press **OK** to enter the highlighted mode or **MENU** to cancel.

| Left column | Right column |
|---|---|
| Oscilloscope | [CAN Monitor](design/can_monitor.md#handheld-controls) |
| Multimeter | USB Streaming |
| Signal Generator | Settings |
| Toolset (resident build) | SDR (resident build) |

Grey entries are unavailable in that build. In a submenu, tap **MENU** to
go back one level or hold it for **500 ms** to open Select mode directly.
The meter Function and View pickers follow the same rule.

### Toolset and probe compensation

1. Stop GEN, unplug any external circuit and set the probe switch to **10x**.
   Connect the tip to GEN and the clip to GEN ground. Both probes can share
   this output.
2. Choose **MENU → Toolset → CH1 Probe** or **CH2 Probe**. Check the wiring
   and press **OK** to start a 1 kHz, 50% square wave. The tool uses both
   channels with independent routing, DC coupling and 250 kS/s.
3. Adjust the probe trimmer in small steps until the plateaus are flat.
   **CH1** and **CH2** change the trace under inspection. The dotted lines
   mark the late plateau levels. Rounded edges suggest increasing capacitance,
   overshoot suggests reducing it. Correct any clipping or missing signal first.
4. **OK** stops GEN. **MENU** stops GEN and returns to Toolset.
   The scope settings and previous generator configuration are restored.
   Output stays off.

![CH1 probe compensation with a live +0.93% edge error](screenshots/probe-compensation.png)

The signed **Edge error** compares the early and late high-to-low swing
over three cycles, averaged over up to four captures. Turn the screw toward
**0.00%**. Positive indicates overshoot and negative indicates rounding.
The two decimal places show small changes as you adjust. The 4% band is a
visual adjustment aid. It cannot certify bandwidth, voltage accuracy or
probe safety. No calibration tables are written.

### Battery Diagnostics controls

| Key | Menu |
|---|---|
| MOVE | **Graph span** shows the last 15, 30 or 60 seconds. |
| SELECT | **Power mode** offers Normal, Eco and Off after 10 s. The last choice dims the display and then turns off the backlight. Tap SELECT once to wake it. |
| TRIGGER | **Full charge** opens the battery gauge settings. |
| PRM | **View** switches between Summary and Sensor data. |

Use the arrows and OK to select a value. MENU cancels a choice. On the main
diagnostics screen, MENU returns to Toolset and restores Normal power.
See [power modes and USB behavior](design/battery.md).

### Estimated battery runtime

Open **MENU → Toolset → Battery Diagnostics**. The instrument collects
readings in the background on battery power. After at least 60 seconds,
**Time left ~3 h 05 min** means about three hours and five minutes remain if the
recent consumption continues. The gauge uses a provisional discharge
curve. The instrument estimates consumption from the change in capacity,
so early readings can shift as the voltage settles. **Unsteady** means
the trend is too noisy or flat. Connecting USB or changing power profiles
resets the live estimate. The USB command `battery history` retrieves up
to 60 completed one-minute battery averages, including earlier runs.
Restarting or switching applications clears this temporary RAM log.

### Set the battery gauge to 100%

When you consider the battery full, open **Settings → Battery gauge**.
You can also press **TRIGGER** in **Toolset → Battery Diagnostics** to
keep your current power profile. Let the displayed voltage settle.
The menu starts on **Cancel**. Press **DOWN → OK** to save the filtered
voltage as your 100% reference. **Use default scale** removes it.

The gauge can read above 100% if the voltage later rises. For example,
a 3.941 V reference makes 4.021 V read 110%. The fill bar stops at full.
With a custom reference, the status bar keeps showing the percentage
while charging and highlights the underline. The reference changes only
the gauge. It does not control charging or change the low-battery cutoff.

### Display Mode

**Settings → Display Mode** selects the palette. On the resident build it
travels with you through CAN, Streaming and Radio restarts for this session.
Choose **Save** in OpenScope Settings to keep the theme after a cold boot.

### CAN Monitor and USB Streaming

In **CAN Monitor**, use **MOVE** to switch between live IDs and history,
**OK** to freeze or resume, and **SELECT** to inspect a frame. Press
**AUTO** for statistics, then **LEFT** or **RIGHT** for receiver performance.
From a list, press **PRM** for input settings. Highlight **Threshold** and press
**SELECT** to switch Auto/Manual. **AUTO** resets only the selected adjustable
threshold or timing field. **MOVE** resets all threshold and timing fields.
Press **OK** to apply or **MENU** to cancel.
Back out to either list and press **MENU** to exit. The resident build restarts
and USB briefly disconnects on entry and exit. It loads a dedicated FPGA
design each time. Leaving CAN clears the session, including history and filters.

In **USB Streaming**, press **OK** to stop and exit. After either tool stops,
choose the next destination with **OK**. MENU cannot restart a stopped tool.
Settings also retains shortcuts to both tools.

---

## Shortcuts and held keys

In Scope Time or Split, hold **PRM** for 300 ms to show the guide.
Press the modifier first or together with the other key. Shortcuts work
before the guide appears. Releasing either key stops movement. A short
solo tap still operates the normal softkey on release. Viewing the guide
alone leaves settings unchanged.

| Mode | Hold | Press | Result |
| --- | --- | --- | --- |
| Scope | PRM | LEFT or RIGHT | Move both traces to earlier or later samples |
| Scope | PRM | UP or DOWN | Shift the selected channel vertically |
| Scope | PRM | SELECT | Reset both vertical offsets and the shared time offset |
| Scope | TRIGGER | LEFT or RIGHT | Adjust the requested trigger position |
| Scope | TRIGGER | UP or DOWN | Adjust the trigger level |
| Scope | TRIGGER | CH1 or CH2 | Select an enabled trigger source |
| Scope | TRIGGER | SELECT | Set the level halfway between the source minimum and maximum |

Panning works in RUN and STOP and survives the change between them.
A horizontal tap moves one sample. Holding the key moves four samples
per repeat. The window stops at the record edges. The edge indicator
shows when a known trigger point is off screen. Split shows only CH1
above the spectrum. Panning leaves the analysis and stored samples alone.
Offsets reset at boot.

| Arrow action | First repeat | Subsequent repeats |
| --- | --- | --- |
| Pan the waveform | 300 ms | 20 ms |
| Adjust the trigger | 300 ms | 50 ms |
| Navigate a list or picker | 300 ms | 80 ms |
| Change timebase | 300 ms | 100 ms |
| Change voltage range | 400 ms | 200 ms |
| Switch Meter function or fly | Fresh press | None |

The scanner targets 1,000 scans per second. It confirms both transitions
after ten stable samples. Three or more matrix keys can produce an
ambiguous rectangle. Release the affected keys to use them again.
USB and ESP button commands remain individual taps. Run `btn stats` twice
to compare scan and tick counts, maximum scan cycles and queue losses.

## Oscilloscope Mode

The labels along the bottom correspond to MOVE, SELECT, TRIGGER and PRM.
Tap one to open its menu. UP and DOWN move the highlight. RIGHT or OK opens
a submenu. LEFT or MENU goes back one level. A check mark shows the applied
value. **OK** on a choice applies it and closes the menu. Tap the original
button again to cancel, or another labelled button to switch menus.

The top bar shows CH1 and CH2 volts/div
and coupling (the selected channel is highlighted), the timebase (`H:`), and
what the trigger is doing: **Auto** (free-running, no trigger lately),
**Trig'd** (a triggered capture just now), **Wait** (NORMAL, nothing has
triggered), **Ready** (SINGLE armed), **Done** (SINGLE captured and holding)
or **STOP**. Next to it, the trigger source and edge in the source channel's
colour: `1^` = CH1 rising, `2v` = CH2 falling.

Between the trace and the softkeys, the **measurement strip** has one row per
channel (`off` when the channel is off), refreshed about four times a second.
Measure -> **Readout** picks what it shows:

| Readout | Values |
|---------|--------|
| **Basic** | Freq, Vpp, Vrms, Duty |
| **Levels** | +Pk, -Pk (the peaks measured from the signal's mean), Vpp, Vrms |
| **Timing** | Freq, Per (period), Rise, Fall (10-90 %) |
| **DC Levels** (streaming build) | Max, Min, Avg, Vpp and RMS. Peak Detect omits Avg and RMS. |

`--` means "no reading" (a flat signal, no full cycle, no timebase
measurement). `clip` means the signal is outside the ADC's range: change V/div.
A value in counts (`cnt`) or samples (`smp`) means the range or timebase has
not been calibrated, so there is no volt or second to show. DC Levels requires DC coupling and a valid zero reference.

### Softkeys

| Button | Time view | Other views |
|---|---|---|
| **MOVE** | Arrows selects what the arrow keys adjust | Waterfall span of 1, 2, 5 or 10 seconds on display pipeline builds |
| **SELECT** | Measure opens Cursors, Mask or Readout | FFT, Split and Waterfall offer the FFT window |
| **TRIGGER** | Mode, Source / edge and Level | Same options except manual level adjustment |
| **PRM** | View offers Time, FFT, Split, Waterfall or X-Y | Same list |

For example, press **SELECT**, highlight **Readout**, press **RIGHT**,
highlight **DC Levels** and press **OK**. The previous preset stays active
while you browse. Cursors offers Off, Time, Voltage and Both.

Trigger mode offers Auto, Normal and Single. Choose rising or falling
on an enabled channel under Source / edge. Level offers **Adjust level**
and **Set midpoint**. The latter uses the current trigger source.

On the streaming build, **TRIGGER → Level** shows the threshold in mV or V.
Choose **Adjust level** to keep it on the Trigger softkey while **UP/DOWN**
move the dotted line. Holding **TRIGGER** and tapping **UP/DOWN** also
shows the source and threshold. The value uses the trigger channel's
factory zero, range and probe setting, even when the other channel is
selected for adjustment. With AC coupling it refers to the AC waveform.
`~` marks a provisional range and `No ref` means the active zero or
gain is unavailable.

The FFT windows are Rectangular, Hann, Hamming, Blackman-Harris and Flat Top.

#### Hiding the softkeys

The bar and the measurement strip can get out of the way. Settings ->
Oscilloscope Settings -> **Softkeys** (experimental, 2026-12-18):

| Setting | What happens |
|---------|--------------|
| **Always** (default) | Bar and strip stay on screen |
| **Auto-hide** | The first tap opens the requested menu and reveals the labels |
| **Off** | The labels appear only while a menu is open |

The labels stay visible while you browse. Leaving the menu hides them in
Auto-hide and Off. The arrow focus returns to V/div after five seconds of
inactivity outside a menu. Active cursors retain their arrow controls.
In the time view they cover the bottom of the trace, which doesn't move or
change size. FFT, Split and X-Y shrink to make room. Waterfall always keeps the
bar. The setting survives a power cycle.

![The softkey bar appearing over a full-height trace](screenshots/scope-softkeys-autohide.gif)

### Channels

Press **CH1** or **CH2** to inspect that input, even when it is off.
Opening and closing a menu leaves the input and trigger source alone.

- **Enabled** toggles the input. If you disable the trigger source while
  the other input is on, the trigger follows the remaining input.
- **Select channel** gives the arrows control of that enabled input.
- **Coupling** offers DC and AC. **Probe** offers 1X and 10X.
- **Acquire** applies to **both channels** in Time view on supported builds.

Highlight an acquisition mode to preview its timebase. **OK** keeps a
compatible rate or changes to the fastest compatible rate. At 6.40 us/div,
Peak Detect switches to 2.56 us/div and Averaging switches to 64 us/div.
Peak Detect skips 6.40 us/div in either direction between 2.56 and 12.8 us/div.
Averaging stops at 64 us/div in the faster direction. Normal restores every
step. A held trace retains its captured time scale until a new record arrives.

### Arrows

Open **MOVE** and confirm the control you want.

| Stage | UP/DOWN | LEFT/RIGHT |
|-------|---------|------------|
| V/div (default) | V/div of the selected channel | Timebase |
| Trig lvl | Trigger level (the dotted line) | Timebase |
| Position | V/div | Trigger point across the screen. With our own FPGA design it keeps going off the screen: LEFT to look later than the trigger, RIGHT to look before it. The popup gives the time from the trigger to mid-screen |
| Mask tol (only while a mask exists) | Mask vertical tolerance ±2 counts | Mask horizontal tolerance ±1 sample |

While cursors are on, UP/DOWN moves the active cursor and LEFT/RIGHT switches
cursor. Choosing a different arrow action turns cursors off.

### Other buttons

| Button | Action |
|--------|--------|
| **OK** | Toggle Run / Stop. In SINGLE after it has captured (**Done**): arm it again. While a mask failure is held: resume testing |
| **AUTO** | Time view: kept free for Autoset, which isn't there yet (it says so). It was the mask key until 2026-12-21; the mask is **Measure -> Mask**. FFT views: auto-configure the spectrum |
| **UP/DOWN** | FFT views: reference level ±5 dB |
| **LEFT/RIGHT** | FFT views: zoom the frequency range |

V/div and timebase labels are derived from bench measurements (`scope_cal.h`,
`scope_timebase.h`); a range or code with no measurement reads `--`, a
provisional one carries `~`.

### Mask pass/fail (time view)

Choose **SELECT > Mask > Teach** to learn the next eight good captures.
Choose **Cancel teaching** to abort. A new mask starts in **Stop on fail**.
Choose **Continue** to test through failures or **Clear** to remove the mask.
Adjust tolerances under **MOVE > Mask tolerance**. Press **OK** to resume
after a held failure.

Every capture is then judged PASS / FAIL, or skipped with a reason (for example,
a setting changed since teaching). Dotted lines show the mask. Columns that
broke it turn red, and a strip along the bottom shows the verdict. The right
half of the measurement strip's CH2 row shows `P<n> F<n>`, `MASK skip: <why>`,
or `FAIL ... HOLD-OK` while a failure is held. Full design: `docs/specs/scope/mask-pass-fail.md`.

The cursor readout shows delta-time (dt), frequency (1/dt), and delta-voltage (dV).

Note: Entering an FFT view claims the shared memory pool (88KB). Returning to time view releases it.

---

## Multimeter Mode

### Record on a Windows PC

Press **Connect** in the [Windows monitor](../tools/OpenScope.Streaming/README.md).
Choose **MENU → Multimeter → OK** on the handheld or **Multimeter** in the
sidebar. Click **Record session**. If you switch instruments, the meter log
pauses and resumes in the same file when you return.

Use **MOVE** to select a function locally, or select a function on Windows
and confirm **Apply**. Both controls use the same instrument transition.
Close the handheld picker before making a PC change. **OK** marks HOLD or
resume in the PC log. The handheld freezes the number while PC acquisition
continues. Fast continuity adds brief break events to the contact timeline.

The four buttons directly under the screen are **softkeys**: the bar along the
bottom edge of the screen says what each one does, right above it, and its
current value. Softkeys arrived with the softkey UI (2026-10-06; spec
`docs/specs/platform/softkey-ui.md`).

### Softkeys

| Button | Big / Graph / Stats | Limits | Fuse |
|--------|---------------------|--------|------|
| **MOVE** | **Function**: open picker | Function | **Cal leads**: hold the tips together and press, to take the lead offset off every reading. On the Types page: **Fuse type** |
| **SELECT** | **Reset**: min/max/avg, chart, histogram | **Low**: arrows move it; press again = set to the reading | **Rating** (next, wrapping; arrows step). In Scan: **Draw if >** presets 0.1 / 0.2 / 0.5 / 1 / 2 mV |
| **TRIGGER** | **Relative** on/off (zeros at the current reading). In Continuity: **Beep** Fast / 10 / 30 / 50 / 100 Ohm | **High**, likewise | **Show**: Detail -> Table -> Scan -> Types |
| **PRM** | **View** opens the view picker | View | View |

### Choosing a meter function

Press **MOVE** to see all 11 functions. The highlight starts on the active
function. **UP / DOWN** move within a column and **LEFT / RIGHT** switch
columns. The meter stays on the active function until you press **OK**.
Press **MOVE** again or **MENU** to cancel. On the main meter screen,
**LEFT / RIGHT** open Function one item before or after the active function.
Fuse and in-view editors keep their own controls.

#### Live voltage interlock

**Auto checks** defaults to Off. Press physical OK on that row to toggle. With checks off, current and capacitance still require a fresh handheld confirmation. With checks on, all nine non-voltage functions remain inhibited pending independent bench verification.

- Cold start uses DC voltage. Returning from another instrument restores
  AC or DC voltage only. **AUTO** cancels a pending check and scans voltage.
- **Settings → Voltage Interlock** sets separate AC and DC limits. Select
  with UP/DOWN, press OK, choose a value and confirm with OK. Reset limits sets
  both to 100 mV. These are experimental trip levels.
- With checks on, the meter checks the V/Ω input independently of HOLD and Relative.
  After the live check it measures AC first and DC second. While the AC
  converter settles, initial blank reports leave **Checking AC** on screen
  without counting as zero or extending the deadline.
  A blocked request shows the reason or live voltage. **OK to retry**
  starts new checks. Dropping below the limit never starts measurement.
- For current, check the indicated jack and series wiring. For capacitance,
  disconnect power and discharge the capacitor. These prompts require a
  separate physical **OK** on the handheld, followed by new checks.
- **MENU** cancels and returns to DC voltage. **MOVE** cancels and opens
  Function after recovery. A failed recovery shows Meter unavailable.

V/Ω cannot verify the current jacks. A low or zero reading cannot prove
isolation. See the [limitations](design/live_voltage_interlock.md).

### Choosing a meter view

Press **PRM** to open **View** immediately. The highlight starts on the
current view. **UP / DOWN** wrap within a column and **LEFT / RIGHT**
switch columns. Press **OK** to apply, or **PRM** or **MENU** to cancel.
You can release PRM or keep it held while navigating. If you press PRM
and an arrow together, release and press the arrow again to move.

| Left column | Right column |
| --- | --- |
| Big | Limits |
| Graph | Fuse (DC V only) |
| Stats | Audio (DC V, AC V, resistance) |

Outside DC voltage the picker dims and skips Fuse. To use it, choose
**DC Volts** in **Function** first. The meter keeps measuring while
you browse. Changing the view preserves HOLD, history and the current
function's limits. Audio turns Relative off so the tone and digits both
follow the measured value.

### Audio view

Choose **MOVE → DC Volts, AC Volts or Resistance → OK**, then
**PRM → Audio → OK**. The meter starts with pitch on. Limit alarms and
new peak alerts start off. Leaving Audio stops monitoring.

- **SELECT** opens Options. Use UP/DOWN to select a row and LEFT/RIGHT
  to edit. **Adjust by** sets the step for both limits. **OK** saves the
  changes and **MENU** cancels. Set Low below High.
- **TRIGGER** resets the peak. The next valid report sets a silent baseline.
- **OK** outside Options holds the digits and mutes measurement sounds.
  Press again to resume with the next reading.
- **MOVE** and **PRM** open Function and View. Switching to an unsupported
  function returns to Big.

Voltage pitch rises with magnitude. Choose 2, 5, 12 or 24 V for the top
of the pitch scale. Negative DC pulses at four beats per second. Positive
DC and AC are steady. Pitch is silent from −5 mV through +5 mV. A floating
voltage input may still report a value.

Resistance pitch rises as resistance falls. Log covers 1 Ω to 10 MΩ with
equal pitch intervals per decade. Fixed spans are 10 Ω, 100 Ω, 1 kΩ,
10 kΩ, 100 kΩ and 1 MΩ. Open resistance probes (OL) are silent. A valid
reading above the pitch span gives a single warning and silences pitch
until the reading comes back in range. For example, 220 Ω exceeds the
100 Ω span but sounds normally on 1 kΩ. The setting affects sound only.

Enable low, high and new peak alerts independently, even with pitch off.
DC limits use signed volts. AC limits and voltage peaks use magnitude.
Limit alarms can sound once, every second, every five seconds or
continuously. Recovery includes a small margin to prevent chatter. Peak
sensitivity is 0.1%, 0.5%, 1%, 5% or 10% above the last announced peak.
Pitch follows the filtered digits. Alarms and peaks use individual valid
reports, so they can react before the digits settle. A transient between
reports can go undetected.

Fast continuity counts brief breaks in the contact signal after stable
contact. Its normal tone takes priority. A break chirp waits until the
tone ends. These counts describe the meter chip's signal and cannot
measure the physical duration of a contact bounce.

### Other buttons

| Button | Action |
|--------|--------|
| **OK** | **Hold**: freeze the reading on screen now (HOLD badge); OK again = live |
| **LEFT / RIGHT** | Open Function at previous / next item (Fuse view keeps fuse type) |
| **UP / DOWN** | Limits view: move the highlighted limit. Fuse view: rating up/down (Scan: threshold ±0.1 mV) |
| **AUTO** | Automatic function select (DC V / AC V) |
| **SAVE** | Raw-frame debug overlay |

During a switch, wait for the confirmed function and a fresh reading.

### 11 Functions

```
0: DC Volts    6: Resistance
1: AC Volts    7: Continuity (default Fast)
2: DC mA       8: Diode
3: DC Amps     9: Capacitance
4: AC mA      10: Temperature
5: AC Amps
```

### Resistance

Choose **MOVE → Resistance → OK**. The meter selects the range automatically.
Below 1 kΩ the display shows ohms and keeps the available precision, so
0.223 kΩ reads **223 Ω** and 0.2203 kΩ reads **220.3 Ω**. Big, Graph, Stats
and Limits use the same conversion. Limits keep the units they were set in.
The raw meter frame and USB report retain the meter chip's original units.

**OL** can mean an open connection or a resistance above the meter's range.
Check probe contact before treating a component as open.

### Fast continuity

Continuity starts in **Fast** after power-up. **TRIGGER** under **Beep**
cycles through 10, 30, 50 and 100 Ohm and back to Fast. The setting
survives switching functions until the next restart.

The buzzer and green background follow the meter chip's dedicated tone signal.
The resistance digits can lag behind. Fast bypasses the software resistance
threshold and has no resistance fallback. The chip sets the cutoff and can
also signal on resistors such as 47 Ohm. Silence alone cannot confirm an
open circuit. Check with the tips together first. If you hear nothing,
press **TRIGGER** once from Fast to try the 10 Ohm setting.

### 6 Views

- **Big** — the reading in 70 px digits, unit underneath, one line of min/max (or the relative reference, or SHORT/OPEN). Readable across the bench.
- **Graph** — compact reading, scrolling strip chart with an auto-scaled Y axis.
- **Stats** — min/max/avg/peak-to-peak and a histogram of the readings.
- **Limits** — pass/fail: a big PASS / FAIL box, the reading's position on a Low–High bar, pass and fail counts, and the last failing value. If limits are missing, confirming Limits with a live reading sets Low/High to the reading ±5 %.
- **Fuse** — fuse current tester: probe the two metal tips on top of a fuse
  left in place, and it estimates the current from the voltage drop and the
  fuse's typical resistance (about ±10 %). Available in DC voltage only.
  **Calibrate the leads first:** touch the probe tips together and press
  **Cal leads**. The meter reads about −1 mV with nothing connected, which
  would otherwise show as a ~120 mA draw on a 10 A fuse. The value is kept
  until power-off. No verdict is shown until the reading has been steady for
  about a second ("unsteady: probes on?", or WAIT in Scan).
  - **Detail**: a picture of the selected fuse, the current, a 0–150 mA bar
    with the 50 mA parasitic-draw mark, the drop and the fuse resistance.
  - **Table**: every rating of the type, largest at the top, with the current
    each would mean.
  - **Scan**: DRAW / NO DRAW against the threshold, for walking a fuse box
    with the engine off, plus the current if the fuse is 10/15/20/30 A
    (20/30/40/60 A for Maxi and J-Case).
  - **Types**: "which fuse is this?" — the five types to scale, front and top,
    and the common rating colours. The number on top of the fuse is what
    counts; colours vary.
- **[Audio](#audio-view)** — hear DC voltage, AC voltage or resistance as pitch. Set independent limits and peak alerts.

---

## Signal Generator Mode

On resident OpenScope, **MOVE** stops the basic output and opens the
[programmable generator](programmable_generator.md). Use **TRIGGER** to stop
the programmable output and **MENU** to return to the basic controls below.

### Waveform & Output

| Button | Action |
|--------|--------|
| **SELECT** | Cycle waveform type |
| **OK** | Toggle output ON / OFF |

### Waveforms

```
Sine -> Square -> Triangle -> Sawtooth -> Full-Rect Sine -> Half-Rect Sine -> Pulse -> Noise
```

### Parameters

| Button | Action |
|--------|--------|
| **UP** | Increase amplitude (+0.1 Vpp) |
| **DOWN** | Decrease amplitude (-0.1 Vpp) |
| **LEFT** | Decrease duty cycle (-5%) |
| **RIGHT** | Increase duty cycle (+5%) |
| **PRM** | Cycle frequency presets: 1 -> 10 -> 100 -> 1k -> 10k -> 25k -> 1 Hz |

---

## Settings Mode

### Sound and Light

Select **Interface**, **Alerts / pitch** or **Continuity**. Press OK and
choose a level in 10% steps. Confirm a change to hear it. The initial levels
are 50%, 50% and 80% respectively. The last setting preserves the existing
2.7 kHz continuity tone at 40% duty.

**Effects** lets you toggle individual interface and warning sounds.
**Preview** plays examples even for disabled effects, respecting the
volume controls. Use UP/DOWN to browse, OK to play and MENU to stop
and return. All examples use the onboard piezo.

The streaming build saves these preferences and separate DC, AC and
resistance options after about two seconds of inactivity. It uses the
internal startup settings page. Older builds can read the original startup
mode but may refuse changes to that page after audio preferences are saved.

### Top-Level Menu

Use **UP/DOWN** to browse the list. **OK** opens a submenu, a list of
values or the selected action. In a value menu the square marks the current
value. All four arrows move the highlight. **OK** applies the highlighted
value and **MENU** cancels. Press **MENU** again to go back one level.

On the resident build, select **Save** to keep your OpenScope preferences
after a cold boot. Check for **Saved** beside the row. Startup and rendering
retain their immediate save behavior. Audio and interlock settings also
retain their existing automatic saves. See [settings storage](design/resident.md#saving-preferences)
before downgrading.

```
  Oscilloscope            >
  Sound and light         >
  Auto shutdown           30 min
  Display mode            Dark Blue
  Math and persistence    >
  Startup on boot         Scope
  Rendering               Performance
  Voltage interlock       >
  Save
  -----------------------------
  Component tester        >
  Bode plot               >
  Battery gauge           >
  USB Streaming           >
  CAN Monitor             >
  Pulse Flight            >
  Utah Teapot             >
  About                   >
  FPGA SPI scanner        >
  Firmware update         DFU
  Factory reset           n/a
```

The line separates preferences from tools and actions. Feature availability
depends on the build. Items marked **n/a** have no hardware action.

### Pulse Flight

Tap **UP** to launch the signal pulse. Tap again to boost. Guide the
bright head through the gaps between components to earn one point per
gap. The fading tail can cross obstacles. **OK** pauses or resumes.
After a collision tap **UP** to retry. Best score lasts until power-off.
**MENU** returns to the highlighted Pulse Flight row.

### Utah Teapot

The wireframe spins once every eight seconds. The counter shows completed
frames per second. **MENU** returns to the highlighted Utah Teapot row.
Auto shutdown still applies to both apps.

The wire grid is generated offline from the
[freeglut 3.6.0 patch data](https://raw.githubusercontent.com/freeglut/freeglut/566cd459201ae29003ef5686c06506d8646e55c6/src/fg_teapot_data.h).
Run `python3 scripts/teapot_mesh.py path/to/fg_teapot_data.h` from the
repository root to reproduce the checked-in table and license notice.

### Navigation

| Button | Action |
|--------|--------|
| **UP / DOWN** | Browse settings or choices |
| **OK** | Open, apply or run the selected action |
| **LEFT / RIGHT** | Browse choices while a value menu is open |
| **MENU** | Cancel, go back or open Select mode at the top level |

### Auto Shutdown

Choose Off or 5, 10, 15, 30 or 60 minutes.

Default `30 min`. After that long without a key press the unit counts down
from 30 in a box (`Auto power-off`, `Press any key to stay on`) and then
powers off the same way as a POWER hold: `Goodbye!`, settings saved, then off
on battery, or the charge screen when USB power is attached. A key pressed
during the countdown only cancels it; it does not also do its usual job.
While USB is connected to a computer (enumerated) the timer is paused, so a
bench session never times out; unplugging starts a fresh interval. A USB
charger alone does not pause it, so on a charger the unit times out to the
charge screen.

### Display Mode

Choose Dark Blue, Classic Green, High Contrast or Night Red.

### Startup on Boot

Choose Scope or Meter.

The saved choice decides the first screen after power-on. With nothing
saved (a new or erased unit) the release image (`guest-coldtrace`) starts in
`Scope`, because its meter only does DC V; builds with the complete meter
(`guest-coldtrace-meter`, the plain build) start in `Meter`.

### Oscilloscope Settings Sub-menu (depth 1)

```
> CH1 Coupling      [DC / AC]
  CH1 Probe         [1X / 10X]
  CH1 20M Limit     [n/a]
  CH2 Coupling      [DC / AC]
  CH2 Probe         [1X / 10X]
  CH2 20M Limit     [n/a]
  Trigger Mode      [Auto / Normal / Single]
  Trigger Edge      [Rising / Falling]
  Softkeys          [Always / Auto-hide / Off]
```

Press **OK** to open a list of values. Confirm with **OK** or cancel with **MENU**.

### Math and persistence

- **Math channel** offers Off, A + B, A - B, A x B, -A and -B.
- **Trace** offers Normal, Persistence and Envelope on the display pipeline build.

### Component Tester (depth 4)

| Button | Action |
|--------|--------|
| **SELECT** | Cycle component type |
| **OK** | Enter Resistor Calculator |

### Resistor Color Band Calculator (depth 5)

Interactive graphical resistor with 4 color bands (Digit 1, Digit 2, Multiplier, Tolerance).

| Button | Action |
|--------|--------|
| **LEFT/RIGHT** | Move between bands |
| **UP/DOWN** | Change selected band's color |
| **SELECT** | Simulate measurement and show pass/fail |
| **OK** | Back to Component Tester |

Calculates expected resistance from color bands, then compares against measured value showing deviation percentage and PASS/FAIL against the selected tolerance.

### About Screen (depth 2)

Shows device info, pool status, heap free, license. **MENU** or **OK** to go back.

---

## Quick Reference Card

```
+--------+------------------+------------------+------------------+------------------+
|  Key   |   Oscilloscope   |    Multimeter    |    Signal Gen    |     Settings     |
+--------+------------------+------------------+------------------+------------------+
| MENU   | Select mode      | Select mode      | Select mode      | Back / Select    |
| CH1    | Channel menu     |        -         |        -         |        -         |
| CH2    | Channel menu     |        -         |        -         |        -         |
| UP     | V/div up         |        -         | Amplitude up     | Selection up     |
| DOWN   | V/div down       |        -         | Amplitude down   | Selection down   |
| LEFT   | Timebase down    | Browse previous  | Duty cycle down  | Previous choice  |
| RIGHT  | Timebase up      | Browse next      | Duty cycle up    | Next choice      |
| OK     | Run/Stop         | Hold             | Output on/off    | Open / Apply     |
| PRM    | View menu        | Softkey: View    | Freq presets     |        -         |
| SELECT | Measure / Window | Softkey (Reset)  | Cycle waveform   | Cycle comp type  |
| MOVE   | Arrows / Span    | Softkey (Func.)  |        -         |        -         |
| TRIGGER| Trigger menu     | Softkey (Rel.)   |        -         |        -         |
| AUTO   | FFT auto-config  | Auto function    |        -         |        -         |
| SAVE   | Screenshot       | Debug overlay    | Screenshot       | Screenshot       |
+--------+------------------+------------------+------------------+------------------+

Note: When cursors are active in Oscilloscope mode, UP/DOWN moves the cursor
and LEFT/RIGHT switches cursor selection (overrides V/div and timebase).
```
