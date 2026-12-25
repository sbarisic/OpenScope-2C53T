# Characterizing CH1 with a known source

Use [ch1_response.py](../../scripts/ch1_response.py) on a
`.scope.jsonl` file from **Record captures** in the Windows monitor or
[`openscope ch1-lanes`](../../tools/openscope_host/README.md#paired-ch1-snapshots). Install NumPy first.
Use one input frequency and one range per file, with normal acquisition,
a 50% square wave and at least four complete cycles per record.

```sh
python scripts/ch1_response.py input.scope.jsonl 1000000
python scripts/ch1_response.py paired.scope.jsonl 40000000 --lanes
```

Only add `--lanes` if both physical ADCs sampled CH1. Select CH1 alone
on the instrument, disable CH2, then select **CH1 250 MS/s** on
the PC or use `ch1-lanes` from Python. This mode verifies the route at capture time and saves both
raw lanes at 125 MS/s per ADC with `pairedCh1` set. The analyzer rejects
an explicit `pairedCh1: false` for lane comparisons. For legacy archives
without this flag, verify routing independently before using `--lanes`.

The script analyzes up to 500 distinct captures. It skips consecutive
duplicate frame IDs (STOP), rejects clipped pairs and never joins samples
across records. It reports medians of available estimates.

* `peak_counts` is the peak amplitude of the specified spectral line,
  measured with a Hann window. A square wave's fundamental can have a
  larger amplitude than half the voltage step.
* `delay_ns` is B relative to A from the complex amplitude ratio, modulo
  one period. Positive means B samples later. `gain_b_a` and
  `offset_counts` compare the two paths at that frequency.
* `raw_image_dbc` and `corrected_image_dbc` measure the spectral line at
  125 MHz minus the input frequency, relative to the input line. More
  negative values mean a smaller image. The analyzer first interleaves
  the original samples, then repeats the measurement with the firmware's
  fixed-point correction. It uses a Hann window on the 2,046 usable
  samples. Both lines must be separated by at least four unpadded bins.
  A harmonic, alias or a real tone here also contributes to the result.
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

## Image levels on replay

In 20 held-out records at 40 MHz, the median level of the 85 MHz image
fell from −26.43 to −47.85 dBc. A separate set of 15 records per point
gave the following medians. Each cell shows raw → corrected dBc.

| Input | Range 3 | Range 4 | Range 5 |
| --- | ---: | ---: | ---: |
| 1 MHz | −52.8 → −42.4 | −38.6 → −55.5 | −33.6 → −33.3 |
| 10 MHz | −39.0 → −47.0 | −34.9 → −43.2 | −32.9 → −32.7 |
| 20 MHz | −32.1 → −42.1 | −29.8 → −41.6 | −26.4 → −30.5 |
| 32 MHz | −29.4 → −42.8 | −29.8 → −45.8 | −38.2 → −30.3 |
| 40 MHz | −26.9 → −42.3 | −26.3 → −46.1 | −24.6 → −37.5 |

The fixed correction improved all five range 4 cases here. Some other
combinations got worse, especially 32 MHz on range 5. Use the original
lanes to check a different range or board. The 32 MHz source also has
strong additional lines, and the results include the entire probe path.

## Continuous square waves

For a continuous analog CH1 recording, keep the `.u8` file and its
`.jsonl` index together. Pass the nominal frequency in Hz. The tool uses
NumPy and writes JSON to stdout.

```sh
python scripts/ch1_square.py capture.u8 10000
python scripts/ch1_square.py capture.jsonl 20000 --low 130 --high 132
python scripts/ch1_square.py capture.u8 20000 --longest
```

By default any indexed loss invalidates the run. With `--longest`, the
tool analyzes only the longest uninterrupted section. Check
`recording_missing` even if the frequency looks right. The report gives
the selected source position (`input_first`), byte offset and sample
count. Add `first_rise` and `last_rise` to `input_first` for the two
absolute positions bounding the measured cycles. Neither mode accepts
interrupted sessions, synthetic sources or unindexed queue losses.

- Use a steady tone with at least eight samples per cycle and enough
  samples on each plateau to cross both thresholds. The tool chooses
  thresholds inside the 3rd to 97th percentile span. For very narrow
  pulses or less than four counts of spread, supply both raw ADC
  thresholds. A code at either ADC rail rejects the analysis.
- A rising edge requires a sample at or below the low threshold followed
  by one at or above the high threshold. The tool uses the latter
  sample's position. It discards incomplete cycles and requires at least
  four full cycles. Any rising period more than 25% from nominal stops
  the fit. Check the shortest high and low times for narrow glitches.
- Frequency uses a least-squares line through rising edges. Duty is
  total high time divided by total time between the first and last
  rise. The RMS phase residual includes sampling granularity, threshold
  noise and relative drift between the two clocks. It cannot isolate
  generator jitter.

On a 6.25 MS/s recording of ESP32 GPIO18 at 10 kHz, the tool found
50,262 complete cycles in 31,413,760 samples with no indexed losses.
With thresholds 130 and 133, periods ranged from 624 to 626 samples.
The fit gave 10,000.197 Hz, 49.998% duty and 0.310 samples RMS.
The frequency assumes the scope's nominal sample clock.
