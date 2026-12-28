# Battery monitor on the 2C53T

Open **MENU → Toolset → Battery Diagnostics**. Each softkey opens a menu.
Use the arrows to highlight a choice, **OK** to apply it and **MENU** to cancel.
The checkmark stays on the current value while you browse.

| Key | Menu | Choices |
|---|---|---|
| MOVE | Graph span | Last 15, 30 or 60 seconds. Changing the span keeps the one-second samples. |
| SELECT | Power mode | Normal, Eco or Off after 10 s. Only the screen goes dark. |
| TRIGGER | Full charge | [Set or clear the gauge reference](#manual-full-reference). Opens on Cancel. |
| PRM | View | Summary shows time left. Sensor data shows ADC readings, reference, spread, supply estimate and charger pins. |

From the main diagnostics screen, MENU, LEFT or OK returns to Toolset and restores Normal.
The power mode is temporary. Graph span and view stay in RAM until the app restarts.

| Profile | Backlight | Scope acquisition |
|---|---|---|
| Normal | Full | Follows the instrument's existing RUN/STOP state |
| Eco | 20% PWM duty | Paused with the slow converter clock |
| Off after 10 s (Dim + off) | 10% duty, dark after 10 seconds | Paused with the converter clock outputs held static |

When dark, tap SELECT once to wake the display without changing profile. Press SELECT again, choose Normal and press OK to restore full brightness. Both reduced-power profiles skip hidden instrument rendering and use Cortex-M4 interrupt sleep when idle. They keep USB, buttons, DMM processing, battery history and low-voltage protection running. The timed screen-off mode leaves the FPGA configured and its PLL running. The MCU clock stays at its normal rate while awake.

**Busy** means that another operation needs priority, for example GEN output, meter logging or a recent USB waveform request. Requesting a waveform during Eco or timed screen-off releases the pause and returns NOT_READY on that request. Retry after capture resumes. Active clients prevent selecting a lower-power profile. Leaving a profile restores the selected timebase without forcing a stopped scope to run.

The USB `battery` command reports the effective `profile` and the acquisition task's `parked` acknowledgement (0 Normal, 1 Eco, 2 timed screen-off), backlight `duty`, FPGA transition `faults`, idle sleep entries, frame generation and busy status. The FPGA acknowledges the converter mode through register 0x0E. Neither the sleep counter nor the charge indicator measures battery current.

A USB host connection and charger activity are independent indicators. USB means the USB device stack reports a configured connection. It cannot detect a power-only cable.

## Estimated runtime

[Ten discharge runs, 337 averages and replay instructions](../validation/battery/README.md) show how the estimates vary with the load history and cell model.

The streaming instrument tracks battery discharge in the background.
The meter, generator and settings headers show the percentage and estimated
time remaining together, for example **63% 1h30min**. The oscilloscope keeps
its compact percentage beside the trigger readout.
In **Battery Diagnostics → View → Summary**, **Learning 35/60 s** shows
progress toward the first estimate. **Time left ~3 h 05 min** gives a projection
at the recent load, rounded to five minutes. **Unsteady** means there is no
consistent downward trend. **Paused on USB** indicates an active USB host.
Charging or a low battery can also make the estimate unavailable.

### Capacity and consumption

The provisional curve in `battery_filter.h` interpolates voltage in mV to
hundredths of a percent. It approximates the mean remaining fractions at
the same voltage on two 25 °C, 0.2 C discharge plots for 3,000 mAh cells.
They are [Honcell HCP104060, p. 2](https://www.honcell.com/Public/Uploads/uploadfile/files/20240704/DATASHEETHCP1040603.7V3000mAhCELL2024.pdf#page=2)
and [FP 4064118, p. 4](https://www.fpbattery.com/wp-content/uploads/2024/06/fpbattery-4064118-3.7V-3000mAh-Lithium-Polymer-Battery-Specification.pdf#page=4).
For the time plot, divide elapsed time by the full duration of the 0.2 C test to obtain discharged fraction.
The endpoints are rounded to 0% at 2.80 V and 100% at 4.15 V.
The references differ by about 33 percentage points near 3.70 V.
Neither characterizes this particular cell, load or ADC divider.

Every 30 seconds the instrument maps the mean voltage to capacity. It fits
capacity against time over the most recent 2–60 half-minute points.
The inferred current is the fractional loss per hour times 3,000 mAh.
Usable charge is the fraction left above the raw shutdown threshold
converted at the current ADC reference, times the same nominal capacity.
Dividing usable charge by current gives hours. The assumed cell size cancels
in this ratio. Changes in load, settling after unplugging and errors in the
shape of the curve can still dominate the prediction.

The first estimate uses two 30-second averages. It is provisional and can
change sharply as the voltage settles. The minimum fitted decline rises from
1 mV at one minute to 8 mV at ten minutes. From ten minutes onward the fit
also requires a falling trend in both halves. Capacity R² must be at least
two thirds throughout. A step over 18 mV between
points starts a new fit. USB, charger activity, profile changes, missed
seconds, invalid readings and low voltage also break the fit.

The USB `battery` command reports `runtime_min`, `last_runtime_min`,
`trend_samples`, `last_estimated_mA` and `last_usable_mAh`. Connecting USB
clears the active trend but preserves the last result until a new trend
starts or the device restarts. Zero minutes means unavailable. The charge
and current figures are model estimates. The full-charge reference affects only the gauge.

### Temporary research history

The instrument shell command `battery history` returns the last 60 complete
one-minute battery averages in RAM, oldest first, followed by `minutes=N`.
The CSV columns are the ending battery update tick modulo 65536, profile
(0 Normal, 1 Eco, 2 timed screen-off), a new-run flag and mean mV. Each minute
uses 60 valid one-second trimmed means. A host connection, charging,
profile change, missed update, invalid sample or low voltage discards the
partial minute. Completed minutes survive these events. A voltage jump
alone stays in the research record even when it resets the live fit.
The first row after a break has `new_run=1`. The oldest row may belong to a
run that started before the buffer rolled over.

Read the log before restarting or switching applications. No history is
written to flash. Define `BATTERY_NO_RESEARCH` to omit the temporary log
and its command while retaining runtime estimation and the 60-second graph.

## Manual full reference

**Settings → Battery gauge** or **TRIGGER** in Battery Diagnostics opens the gauge settings. RIGHT remains a shortcut. Confirming **Set current voltage to 100%** stores the filtered reading at the time of the press. The accepted reference range is 3740–4500 mV. These bounds validate a display preference, and do not specify cell charging limits. USB connection and power profile can shift the reading. Use comparable conditions when marking and reading the gauge.

Without a valid saved mark, the display rounds the generic cell capacity.
A saved mark selects the [Normal-mode discharge fit](../validation/battery/README.md#marked-gauge-replay)
and scales its remaining time to 100% at the mark. The table uses 3.255 V
as an estimated empty point on the test unit. Above 4.016 V it adds the
generic curve's further increases. For marks above 4.15 V it stretches
the last segment to the mark. Runtime, current and the raw shutdown
threshold are independent of this display fit.

Above the saved mark the gauge continues at one percentage point
per 8 mV up to 255%. A value above 100% means the estimate exceeded your
mark. It cannot diagnose overcharge. The fill bars and ESP protocol stay
within 0–100%. The USB `battery` command reports the displayed percentage
and `full_mV`, where zero selects the default curve.

## Profile check on one USB-connected 2C53T

With the meter in DC voltage and GEN off, collect 12 consecutive battery ticks per profile. Use the median of the final seven one-second `sample_mV` estimates in each interval. The first reading can still contain samples taken before the keypress.

| Profile in test order | Estimate | Debounced pin state at end | Scope frame generation change |
|---|---:|---|---:|
| Normal | 3.848 V | Idle | +4394 |
| Eco | 3.917 V | Idle | 0 |
| Off after 10 s (Dim + off) | 3.941 V | Charging | 0 |
| Normal | 3.848 V | Idle | +4398 |

PC7 first went low at the end of Eco. The three-reading filter reported Charging during Deep charge and Idle again after returning to Normal. All windows had 64 valid pairs. The reversible voltage step can reflect load or sensing changes. It cannot establish net charging, energy saved or a rapid change in state of charge. Measure bidirectional current at the cell independently for those claims.

## Stock V1.2.0

Using the factory application loaded at 0x08007000, run the following from the repository root with Python and Unicorn 2 installed. The script checks the local image hash and emulates only the numerical conversion, stopping before any UI or hardware side effects.

```sh
python scripts/replay_battery_v120.py /path/to/APP_2C53T_V1.2.0_251015.bin
make -C firmware test-battery
```

* 0x08009C78 counts calls. At 0x08009CAE a left shift of 24 places GPIOC input bit **7** in the sign bit. The low branch at 0x08009CBA sets a charging flag and resets the stored ceiling at 0x20000004 to 100. It skips the ADC conversion. This write alone gives no evidence that the cell is full.
* 0x08009D14 starts ADC1, configured for PB1, channel 9. 0x08009D40–0x08009D62 converts the ADC reading to volts using the double at 0x08009F90 (3.6 / 4096), doubles the result, rounds to single precision and widens again for comparisons. All 4,096 conversions match float32(raw × 7.2 / 4096).
* 0x08009D62–0x08009E4C assigns the bands below. 0x08009E7C–0x08009E90 then limits the value to the previous ceiling. This suppresses rises until the charging path resets it.
* The [stock charge screen](../../reverse_engineering/analysis_v120/stock_charge_screen_2026-11-24.md) also tests PC14. OpenScope uses input pull-ups and debounces the pair for three readings. PC7/PC14 low/high means charging, high/low complete, high/high idle, low/low ambiguous. The read-only USB shell command `battery` reports the levels and a state code of 2, 1, 3, 0 respectively, or 4 while settling.

| First ADC count | Nominal boundary | Stock estimate |
| ---: | ---: | ---: |
| 0 | Below 3.68 V | 5% |
| 2094 | 3.68 V | 15% |
| 2128 | 3.74 V | 30% |
| 2145 | 3.77 V | 40% |
| 2157 | 3.79 V | 50% |
| 2174 | 3.82 V | 60% |
| 2202 | 3.87 V | 70% |
| 2231 | 3.92 V | 80% |
| 2265 | 3.98 V | 90% |
| 2310 | 4.06 V | 100% |

## OpenScope behavior

The 1 kHz scan tick schedules up to 64 ADC sequences per second, spaced 12–17 ms apart. Each sequence uses four preempt channels in the order PB1, PB1, internal reference, internal reference. Only the second conversion of each channel is kept. Four result registers allow the next tick to read the completed sequence without polling or reserving a DMA channel.

The [AT32F403A datasheet, table 54](https://printers.niim.blue/hardware/files/b21_c2b/unbrick/DS_AT32F403A_V2.04_EN.pdf#page=78) specifies a typical 1.20 V internal reference with a 1.16–1.24 V range and at least 5.1 µs of sampling. The aperture here is 239.5 cycles at 20 MHz. Estimated ADC supply is 4096 × 1.20 V / mean reference count. Each battery estimate uses 2 × 1.20 V × PB1 count / reference count, assuming a 2:1 input divider. The supply estimate describes the ADC reference rail. Neither the divider nor this unit’s internal reference has been calibrated independently.

ADC shows the trimmed mean PB1 count and Ref the mean internal reference count. Span includes the extremes of all valid paired voltage estimates. The graph shows the one-second estimates after trimming one eighth from each end. Fewer than 48 valid pairs leave a gap. The large readout smooths these estimates with a 1/8 exponential update after three valid windows. The gauge uses the nonlinear discharge curve on the smoothed estimate. CHG indicates the charger pin state.

The USB shell command `battery` includes the latest window and the last usable window after five settled updates in each USB state. `last_host0` means no configured USB host and `last_host1` means configured. Records live only in RAM. To compare power sources, keep the same view running, unplug USB for 20 seconds, then reconnect and read the records without restarting.

The existing low-voltage cutoff is preserved in ADC counts (below 2049). The old display formula gave 3299 mV at 2048, the stock formula gives 3600 mV. A warning needs ten consecutive low readings outside the charging state. Shutdown is due at the 39th such sample. Fewer than 48 usable PB1 codes break the run. The cutoff uses the raw median even when the internal reference is unavailable. Redrawing the LCD does not advance it.

## Reference-compensated bench check

On one 2C53T in Meter mode, the eight initial USB windows all had 64 valid pairs. The filtered estimate stayed at 3843–3845 mV. With Battery Diagnostics open, the operator unplugged USB for about 20 seconds and reconnected it without restarting. The retained battery-only window and the first USB poll after reconnect gave the following values. These are individual one-second windows, before display smoothing.

| Host | PB1 | Internal reference | ADC supply estimate | Battery estimate | Pair span |
| --- | ---: | ---: | ---: | ---: | ---: |
| Absent, tick 106 | 2495 | 1510 | 3254 mV | 3964 mV | 444 mV |
| Connected, tick 113 | 2414 | 1510 | 3255 mV | 3838 mV | 126 mV |

The jump was reproducible after compensation. The estimated reference rail changed by only 1 mV. The PB1 signal changed substantially and had a wider span on battery. An independent cell voltage measurement and tracing the PB1 divider would be needed to separate a true voltage change from a sensing error. No fixed correction for USB state was applied.

## Earlier USB bench check with the fixed stock scale

On one connected 2C53T the previous build reported 3889–3890 mV and 57–58%. After the change, 21 polls spanning 25 seconds returned medians of 2409–2419 counts, filtered estimates of 4243–4246 mV and 100% throughout. The live PC7 and PC14 labels can change before the debounced state follows. Short PC7 lows were observed. Sustained charging, charge completion and physical low-battery shutdown were not exercised on this unit. The filter tests simulate those inputs.
