# Battery discharge on one FNIRSI 2C53T

Four runs in **Normal** produced [149 averages](discharge-4runs.csv) over **1 h 40 min 30 s** of battery operation. The first three runs used 30-second windows. The fourth used the new one-minute logger. The plot excludes USB time and marks each reconnection.

![Four discharge runs. The first voltage average was 4.020 V and the last was 3.837 V.](discharge-4runs.png)

| Run | Battery time | First → last mean | Fitted slope | Model current | Projected time left |
|---|---:|---:|---:|---:|---:|
| 1 | 11 min | 4.020 → 3.949 V | −378.1 mV/h | 1,159 mA | 2 h 00 min |
| 2 | 19 min | 3.952 → 3.922 V | −83.7 mV/h | 320 mA | 7 h 00 min |
| 3 | 18 min 30 s | 3.925 → 3.895 V | −86.5 mV/h | 333 mA | 6 h 30 min |
| 4 | 52 min | 3.909 → 3.837 V | −68.3 mV/h | 243 mA | 7 h 55 min |

The voltage slope is a least-squares fit over each entire run. The last two columns use the [capacity model](../../design/battery.md#capacity-and-consumption). Runs 1–3 use offline replay. Run 4 uses the handheld's last estimate before USB reconnection, based on its rolling 30-minute window. No current sensor or independent cell voltage reference was used.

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

The [combined CSV](discharge-4runs.csv) timestamps each interval at its midpoint, starting at 0.25 min. To check all four slopes and durations, run this from the repository root with Python 3.10 or later.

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

The [research log](../../design/battery.md#temporary-research-history) stores up to 60 one-minute averages. Reconnect USB without restarting and issue `battery history`. Run 4 verified retention through reconnection for 52 minutes. Host tests covered gaps and rollover. Rollover after a full hour remains unverified on hardware.
