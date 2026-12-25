# Characterizing CH1 with a known source

Use [ch1_response.py](../../scripts/ch1_response.py) on a Windows
`.scope.jsonl` file from **Record captures**. Install NumPy first.
Use one input frequency and one range per file, with normal acquisition,
a 50% square wave and at least four complete cycles per record.

```sh
python scripts/ch1_response.py input.scope.jsonl 1000000
python scripts/ch1_response.py paired.scope.jsonl 40000000 --lanes
```

Only add `--lanes` if both physical ADCs sampled CH1. Select CH1 alone
on the instrument, disable CH2, then select **CH1 250 MS/s** on
the PC. This mode verifies the route at capture time and saves both
raw lanes at 125 MS/s per ADC with `pairedCh1` set. Older archives and
ordinary two-channel snapshots require independent routing evidence.

The script analyzes up to 500 distinct captures. It skips consecutive
duplicate frame IDs (STOP), rejects clipped pairs and never joins samples
across records. It reports medians of available estimates.

* `peak_counts` is the peak amplitude of the specified spectral line,
  measured with a Hann window. A square wave's fundamental can have a
  larger amplitude than half the voltage step.
* `delay_ns` is B relative to A from the complex amplitude ratio, modulo
  one period. Positive means B samples later. `gain_b_a` and
  `offset_counts` compare the two paths at that frequency.
* `residual_ns` is the within-record RMS timing residual of rising
  crossings after fitting a period. This needs eight samples per cycle,
  at least four crossings and no large period outliers.
* `phase_spread_ns` measures circular phase variation across records.
  Select Normal trigger, rising edge and a stable mid-level threshold.
  The script omits spread if coherence is 0.8 or lower. These statistics
  include the generator, probe, digitizer and estimator.
* At 20 or more samples per period the script estimates plateau levels
  from quartiles, overshoot and undershoot from the 0.5% tails and noise
  from the middle of the plateaus. Rise/fall widths below one sample
  indicate a resolution limit. Ringing can bias these estimates.

## GPIO18 bench observations

A 10× probe connected the ESP32 to CH1. At range index 4, using the
fastest capture clock, a 1 MHz input gave about 27.2 counts of fundamental
amplitude. At 40 MHz this rose to 35.1 counts. The ratios at 40 MHz
relative to 1 MHz were approximately +2.16, +2.21 and +2.77 dB on
ranges 3, 4 and 5 respectively. These characterize the complete signal
path. A calibrated source and known termination would be needed to
measure the front end separately. The 32 MHz setting had substantial
16 and 48 MHz components.

With Normal triggering and 28 separate paired records at each point,
the cross-record phase spreads were 2.31 ns at 1 MHz, 2.16 ns at 5 MHz,
2.19 ns at 10 MHz, 0.91 ns at 20 MHz and 0.82 ns at 40 MHz. At 40 MHz
the median delay was 3.63 ns and B/A gain was 1.017. These estimates
are specific to this instrument and setup.
