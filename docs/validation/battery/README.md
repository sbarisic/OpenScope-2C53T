# Battery discharge on one FNIRSI 2C53T

Three runs in **Battery Diagnostics → Normal** produced [97 half-minute averages](curve-3runs.csv), totaling **48 minutes 30 seconds** on battery. The estimated voltage fell from 4.020 V to 3.895 V. After the initial drop, the two longer runs agreed to within 3 mV/h. The scope was in DC voltage mode with the backlight at full duty.

![Three runs with USB intervals excluded. The initial steep drop slows after about ten minutes.](battery-discharge-three-runs.png)

| Run | Battery time | First → last mean | Fitted slope | Model current | Projected time left |
|---|---:|---:|---:|---:|---:|
| 1 | 11 min | 4.020 → 3.949 V | −378.1 mV/h | 1,159 mA | 2 h 00 min |
| 2 | 19 min | 3.952 → 3.922 V | −83.7 mV/h | 320 mA | 7 h 00 min |
| 3 | 18 min 30 s | 3.925 → 3.895 V | −86.5 mV/h | 333 mA | 6 h 30 min |

The voltage slope is a least-squares fit within each run. Current and remaining time come from replaying the recorded voltages through the [capacity model](../../design/battery.md#capacity-and-consumption). No current sensor or independent cell voltage reference was used.

## What the measurements support

The dashed line is the forecast made from runs 1 and 2. At the final sample it predicted 3.905 V, about 10 mV above the reading. The combined three-run fit over the observed interval is

```text
V(t) ≈ 3.9577 − 0.001266 t + 0.06032 exp(−t / 4.319)
```

Here t is recorded minutes since the first average, excluding USB time. The root mean square residual is 2.2 mV. This short fit describes the upper part of the curve only.

**The projected total is about 7 h 24 min under the recent load.** This calculation treats the initial rapid drop as settling, averages the model currents from runs 2 and 3, and adds 48.5 minutes to the time estimated for 2,149 mAh at about 326 mA. The handheld estimates each run separately. It rounds the result to five minutes.

There was no run to shutdown. USB may have added charge during the breaks, the starting charge was unknown, and the voltage sense path responds to load. Including the initial drop in the average consumption would give a much shorter projection. This experiment cannot establish the battery’s actual capacity or a guaranteed runtime.

## How the cell model affects the result

![Comparison of two reference cells under the same 600 mA load. The shaded band indicates the voltage range measured on the scope.](battery-comparison.png)

The [approximate reference points](reference-cells-25degC-600mA.csv) come from the [Honcell HCP104060, page 2](https://www.honcell.com/Public/Uploads/uploadfile/files/20240704/DATASHEETHCP1040603.7V3000mAhCELL2024.pdf#page=2) and [FP 4064118, page 4](https://www.fpbattery.com/wp-content/uploads/2024/06/fpbattery-4064118-3.7V-3000mAh-Lithium-Polymer-Battery-Specification.pdf#page=4) discharge plots. Both use 0.2 C at 25 °C. The horizontal axis measures capacity **used**. The shaded band shows voltage only. The scope's load was unknown.

At 3.70 V, the graphs indicate about 25% and 57% remaining. Applying each reference separately to the two steadier runs gives roughly 6 h and 9.7 h of total runtime, respectively. These scenarios illustrate model sensitivity. The scope has yet to reach that voltage on battery in this dataset.

## Capture and replay

The previous firmware retained 30-second averages in RAM. We read that buffer after each USB reconnection and checked all published rows against the saved dumps. Approximately nine minutes on USB separated the first two runs, then about 18 seconds separated the next two. The CSV time column concatenates only complete sample intervals. A stale 3.922 V value from run 2 remained after the 37 new entries in run 3. The last battery and host ticks were 1,122 seconds apart, consistent with 37 full intervals. The CSV excludes the stale value.

From the repository root, reproduce the table with a C11 compiler.

```sh
cc -std=c11 -O2 -Ifirmware/src/drivers docs/validation/battery/replay.c -o /tmp/replay-battery
/tmp/replay-battery < docs/validation/battery/curve-3runs.csv
```

The replay uses the last available battery-only ADC reference from each run to convert the raw cutoff. It does not reconstruct the individual one-second readings. The saved 4.016 V full mark affects the displayed percentage only.

## Follow-up firmware check

![Battery Diagnostics after USB reconnection, with charging indicated and the runtime estimate paused](curve-verified.png)

The resident installer verified the updated OpenScope application and the four unchanged components. The settings page matched its pre-update copy byte for byte. On USB, the instrument reported 3.744 V, 59%, charging and an empty log. The difference from the battery-only endpoint illustrates why USB readings are excluded from the fit.

The [new research log](../../design/battery.md#temporary-research-history) stores up to 60 one-minute averages. Reconnect USB without restarting and issue `battery history`. The updated device returned the empty CSV header and count. The host tests covered retention, gaps and rollover. A full hour of on-device logging remains to be verified.
