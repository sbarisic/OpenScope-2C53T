# Battery discharge on one FNIRSI 2C53T

Ten runs in **Normal** produced [337 averages](discharge-10runs.csv) over **4 h 48 min 30 s**. The first three runs used 30-second averages. Later runs used one-minute averages. Recorded time excludes USB intervals and incomplete windows. The first mean was 4.020 V and the saved full mark was 4.016 V.

![Discharge over ten runs with the last 23 minutes highlighted](discharge-10runs.png)

The [last log](logs/run10/battery.txt) recorded 3.301 V on battery 39 seconds after the last complete minute. Its reference count of 1,511 puts the raw threshold near 3.255 V. At the final run's fitted rate, another 46 mV would take about 11 minutes. This puts the projected total near **5 hours**. Charging during breaks, changes in load, discarded partial windows and a steeper final decline can all change that figure. No shutdown was observed.

| Run | Battery time | First → last mean | Fitted slope | Model current | Projected time left |
|---|---:|---:|---:|---:|---:|
| 1 | 11 min | 4.020 → 3.949 V | −378.1 mV/h | 1,159 mA | 2 h 00 min |
| 2 | 19 min | 3.952 → 3.922 V | −83.7 mV/h | 320 mA | 7 h 00 min |
| 3 | 18 min 30 s | 3.925 → 3.895 V | −86.5 mV/h | 333 mA | 6 h 30 min |
| 4 | 52 min | 3.909 → 3.837 V | −68.3 mV/h | 243 mA | 7 h 55 min |
| [5](logs/run5) | 50 min | 3.836 → 3.727 V | −136.7 mV/h | 791 mA | 1 h 40 min |
| [6](logs/run6) | 52 min | 3.733 → 3.639 V | −100.7 mV/h | 474 mA | 1 h 45 min |
| [7](logs/run7) | 40 min | 3.638 → 3.493 V | −223.1 mV/h | 794 mA | 25 min |
| [8](logs/run8) | 8 min | 3.502 → 3.462 V | −325.7 mV/h | — | — |
| [9](logs/run9) | 15 min | 3.461 → 3.403 V | −230.8 mV/h | 443 mA | 25 min |
| [10](logs/run10) | 23 min | 3.400 → 3.304 V | −253.9 mV/h | 351 mA | 5 min |

The voltage slope is a least-squares fit over each entire run. The last two columns use the [capacity model](../../design/battery.md#capacity-and-consumption). Runs 1–3 use offline replay. Runs 4–10 use the handheld's last estimate before reconnection. Run 8 returned no estimate. No current sensor or independent cell voltage reference was used.

## Average consumption

The scope has no battery current sensor. The previous cell model puts 4.016 V at 89.4% and 3.301 V at about 4.55%. Using the nominal 3,000 mAh capacity gives **about 530 mA** averaged over 4.808 hours. The mean reported voltage weighted by sample duration was 3.715 V, giving roughly **2 W** at the battery. This is the product of two averages.

The uncertain quantity is the actual usable charge. For example, 2,400, 2,700 or 3,000 mAh usable across a five-hour cycle would imply 480, 540 or 600 mA respectively. Those are scenarios, not measured bounds. Temperature, aging, brief USB top-ups and the uncalibrated voltage proxy all matter. The current printed at the end of one run reflects a short model fit and can differ greatly from the whole-session estimate. Neither USB input current nor net charge current can be recovered uniquely from these logs.

## Marked gauge replay

![Old and revised percentages against a five-hour countdown](gauge-replay.png)

With **Reset charged** set to 4.016 V, the revised display reads 90% at 3.922 V, 50% at 3.727 V and 4% at 3.301 V. Without a saved mark the generic curve remains in use. The runtime estimator and raw shutdown logic are unchanged.

The target is a uniform decline of one percentage point every three minutes at this load. The [fit](fit_gauge.py) uses the time midpoint of each window, weighting each observation by its duration. It fixes 100% at the stored full mark and 0% at the estimated 3.255 V cutoff. It rounds the interior knots to tenths of a percentage point. The final 11.5 minutes are projected.

On the same data used for fitting, the [firmware replay](gauge_replay.c) reduced root mean square deviation from **4.46 to 0.54 percentage points** and mean absolute deviation from **3.54 to 0.39 points**. This measures how evenly the display counts down on these ten runs. A separate discharge would be needed to test prediction accuracy. Other loads, cells and USB power can shift the voltage.

Run from the repository root with NumPy and a C11 compiler.

```sh
python3 docs/validation/battery/fit_gauge.py
cc -std=c11 -O2 -Ifirmware/src/drivers docs/validation/battery/gauge_replay.c -lm -o /tmp/gauge-replay
/tmp/gauge-replay < docs/validation/battery/discharge-10runs.csv > /tmp/gauge-replay.csv
```

## Charging on USB under load

After run 10 the scope stayed in Normal for 2 h 01 min 04 s. The [483 readings](logs/usb-normal.csv) rose from **3.306 to 3.481 V**. The first ten minutes alone suggested +141 mV/h after three minutes of settling. That early rate did not persist.

![Normal mode voltage after USB reconnection](usb-normal.svg)

The logger missed [one poll](logs/usb-events.log.txt) at 23:13:16 local time on 27 December 2026. We excluded [both transition readings](logs/usb-transition.csv), including the brief 10% backlight state. The [next 43 readings](logs/usb-deep.csv) cover 10 min 33 s of uninterrupted Deep Charge with the backlight off. Voltage rose from 3.518 to 3.536 V. The step between profiles is excluded from all fits.

![First uninterrupted Deep Charge interval](usb-deep.svg)

One [backlight wake sample](logs/usb-wake.csv) at 23:24:49 separates the two dark intervals. The [last 46 readings](logs/usb-deep2.csv) cover 11 min 18 s, ending at 3.547 V at 23:36:22. The complete log spans 2 h 24 min 25 s.

![Second uninterrupted Deep Charge interval](usb-deep2.svg)

### Estimated net current into the cell

For each time window, fit filtered voltage against elapsed hours. Fit the discharge means against cumulative battery hours over the same voltage interval. Multiply the ratio of the two absolute slopes by the [estimated 530 mA Normal load](#average-consumption).

| USB window | Discharge band | USB slope | Discharge slope | Estimated net current |
|---|---:|---:|---:|---:|
| Normal after 10 min | 3.354–3.481 V | +64.5 mV/h | −239.7 mV/h | 143 mA |
| Normal after 60 min | 3.423–3.481 V | +55.4 mV/h | −248.3 mV/h | 118 mA |
| First Deep Charge interval after 3 min | 3.490–3.550 V | +54.0 mV/h | −237.6 mV/h | 121 mA |
| Second Deep Charge interval after 3 min | 3.490–3.550 V | +74.2 mV/h | −237.6 mV/h | 165 mA |

The Normal estimates use overlapping data. Their difference shows sensitivity to the chosen window. Both Deep Charge windows cover too little voltage for a reliable direct match. We used the same 16 nearby discharge means for each. The two short fits differ by 44 mA. These data cannot establish whether Deep Charge charges faster.

These figures describe possible net current reaching the cell while the instrument runs. USB input current and charger output current remain unknown. The calculation assumes similar local voltage changes per unit of charge in both directions. Load changes, voltage recovery and the uncertain usable capacity can bias it. All 575 replies indicated charging with PC7 low and PC14 high. The pin state alone cannot establish net current. Percentages used the original marked gauge.

The [verification script](check_charge.py) compares the CSV fields with the [first reply](logs/run10/battery.txt) and the raw [Normal](logs/usb-normal.jsonl), [transition](logs/usb-transition.jsonl) [first Deep Charge](logs/usb-deep.jsonl), [wake](logs/usb-wake.jsonl) and [second Deep Charge](logs/usb-deep2.jsonl) replies. Reproduce the estimates and plots offline with Python 3.10 or later.

```sh
cd docs/validation/battery
python3 check_charge.py
python3 charge_plot.py logs/usb-normal.csv usb-normal.svg
python3 charge_plot.py --deep logs/usb-deep.csv usb-deep.svg
python3 charge_plot.py --deep logs/usb-deep2.csv usb-deep2.svg
```

## Run 4 and the earlier forecast

![Run 4 in detail. Voltage dropped 72 mV between the first and last minute averages.](discharge-latest.png)

Both USB reads returned the same [52 complete minutes](run4-minutes.csv). The end ticks ran from 96 to 3156 in 60-second steps, with no gaps or profile changes. The first mean after the firmware update was 14 mV higher than the last mean of run 3. The log cannot separate the effects of USB charging, voltage recovery and load changes.

The handheld reported `last_runtime_min=475`, `last_estimated_mA=243` and `last_usable_mAh=1922`. These values came from the internal 30-second averages. The one-minute export cannot reproduce that fit exactly. This capture predates the change to start estimating after 60 seconds.

The [earlier graph](battery-discharge-three-runs.png) shows the forecast from runs 1 and 2. At the end of run 3 it predicted 3.905 V, about 10 mV above the reading. Fitting all three early runs gave the following curve.

```text
V(t) ≈ 3.9577 − 0.001266 t + 0.06032 exp(−t / 4.319)
```

Here t is recorded minutes since the first average, excluding USB time. The root mean square residual for runs 1–3 was 2.2 mV. At the last midpoint of run 4 (t = 99.75 min from the first midpoint), the earlier fit predicted **3.831 V**, about **6 mV below** the recorded 3.837 V. This is one comparison on the upper part of the curve.

The earlier projection of **7 h 24 min total** used runs 2 and 3. It treated the initial rapid drop as settling and added 48.5 minutes to the time estimated for 2,149 mAh at about 326 mA. Run 4's **7 h 55 min remaining** reflects a lower inferred current. The two projections illustrate how sensitive the estimate is to the recent load.

There was no run to shutdown. USB may have added charge during the breaks, the starting charge was unknown, and the voltage sense path responds to load. Including the initial drop in the average consumption would give a much shorter projection. This experiment cannot establish the battery’s actual capacity or a guaranteed runtime.

## How the cell model affects the result

![Comparison of two reference cells under the same 600 mA load. The shaded band indicates the voltage range measured on the scope.](battery-comparison.png)

The [approximate reference points](reference-cells-25degC-600mA.csv) come from the [Honcell HCP104060, page 2](https://www.honcell.com/Public/Uploads/uploadfile/files/20240704/DATASHEETHCP1040603.7V3000mAhCELL2024.pdf#page=2) and [FP 4064118, page 4](https://www.fpbattery.com/wp-content/uploads/2024/06/fpbattery-4064118-3.7V-3000mAh-Lithium-Polymer-Battery-Specification.pdf#page=4) discharge plots. Both use 0.2 C at 25 °C. The horizontal axis measures capacity **used**. The shaded band shows voltage only. The scope's load was unknown.

At 3.70 V, the graphs indicate about 25% and 57% remaining. Applying each reference separately to the two steadier runs gives roughly 6 h and 9.7 h of total runtime, respectively. These scenarios illustrate model sensitivity. The scope has yet to reach that voltage on battery in this dataset.

## Capture and replay

The previous firmware retained 30-second averages in RAM. We read that buffer after each USB reconnection and checked all published rows against the saved dumps. Approximately nine minutes on USB separated the first two runs, then about 18 seconds separated the next two. The CSV time column concatenates only complete sample intervals. A stale 3.922 V value from run 2 remained after the 37 new entries in run 3. The last battery and host ticks were 1,122 seconds apart, consistent with 37 full intervals. The CSV excludes the stale value.

Run `python3 docs/validation/battery/check_runs.py` from the repository root to verify the durations, slopes and overlap in the [ten-run dataset](discharge-10runs.csv). The [logs](logs) include the complete normalized history and battery and uptime replies for each new read. Two matching reads were required before saving. For runs 5–10 the first 10, 8, 20, 52, 45 and 37 entries respectively came from the previous buffer. The checker verifies each overlap and each new-run marker. The history rolled over on the device across reconnections.

The [original four-run CSV](discharge-4runs.csv) timestamps each interval at its midpoint, starting at 0.25 min. To check all four slopes and durations, run this from the repository root with Python 3.10 or later.

```python
import csv
from statistics import linear_regression

with open("docs/validation/battery/discharge-4runs.csv", newline="") as f:
    rows = list(csv.DictReader(f))
for run in "1234":
    data = [r for r in rows if r["run"] == run]
    time = [float(r["midpoint_min_excluding_USB"]) / 60 for r in data]
    mv = [int(r["mean_mV"]) for r in data]
    minutes = sum(int(r["sample_seconds"]) for r in data) / 60
    print(run, minutes, "min", round(linear_regression(time, mv).slope, 1), "mV/h")
```

For the first three runs, reproduce the current and runtime estimates from the [original half-minute samples](curve-3runs.csv) with a C11 compiler.

```sh
cc -std=c11 -O2 -Ifirmware/src/drivers docs/validation/battery/replay.c -o /tmp/replay-battery
/tmp/replay-battery < docs/validation/battery/curve-3runs.csv
```

The replay uses the last available battery-only ADC reference from each run to convert the raw cutoff. It does not reconstruct the individual one-second readings. The saved 4.016 V full mark affects the displayed percentage only.

## Follow-up firmware check

![Battery Diagnostics after USB reconnection, with charging indicated and the runtime estimate paused](curve-verified.png)

The resident installer verified the updated OpenScope application and the four unchanged components. The settings page matched its pre-update copy byte for byte. On USB, the instrument reported 3.744 V, 59%, charging and an empty log. The difference from the battery-only endpoint illustrates why USB readings are excluded from the fit.

The [research log](../../design/battery.md#temporary-research-history) stores up to 60 one-minute averages. Reconnect USB without restarting and issue `battery history`. Run 4 verified retention through reconnection for 52 minutes. Host tests covered gaps and rollover. A single uninterrupted run longer than an hour remains unverified.
