# FM reception on the FNIRSI 2C53T

[Listen to the pilot (6 s WAV)](pilot.wav) · [Inspect all 720 packets](packets.csv) · [View the handheld](../../screenshots/sdr-fm.png)

A passive 10 m cable on CH1 in Bjelovar picked up a stereo FM signal at a digital center of 5.400 MHz. The four dial settings below all use that same center with the 12.5 MS/s ADC clock. The two visits to 105.0 MHz used a different center, 5.000 MHz, as a comparison.

![Measured 19 kHz pilot and confirmed RDS ID by tuning interval](pilot.svg)

| WAV interval | Dial (MHz) | Capture duration | Median pilot amplitude (counts) | Pilot locked | PI C023 reported |
|---|---:|---:|---:|---:|---:|
| 0–1 s | 105.0 | 2 s | 4.87 | 0/40 | 0/40 |
| 1–2 s | 92.9 | 8 s | 89.01 | 160/160 | 131/160 |
| 2–3 s | 94.6 | 8 s | 88.82 | 160/160 | 116/160 |
| 3–4 s | 105.4 | 8 s | 88.93 | 160/160 | 0/160 |
| 4–5 s | 107.1 | 8 s | 89.18 | 160/160 | 121/160 |
| 5–6 s | 105.0 | 2 s | 4.74 | 0/40 | 0/40 |

**What the evidence shows.** The pilot persisted at all four aliases. RDS decoding was intermittent. The 105.4 MHz interval in this recording ended before a confirmed ID appeared. The separate handheld screenshot and subsequent Windows playback both showed C023 at 105.4 MHz. The dial alone cannot identify the original RF frequency.

## How the sample was made

The resident receiver used the 250 kIQ/s FPGA mode and sent 50,000 signed 16-bit mono samples per second over USB. Receiver volume was 4/10. Each packet covers 50 ms. The host verified each packet CRC and checked sample continuity within each tuning interval. Device gap and drop counters did not increase during the test. The plot omits retuning and settling time.

The [capture script](../../../scripts/fm_pilot.py) mixes the 19 kHz pilot to complex baseband and low-pass filters it at 250 Hz. It keeps only this narrow band. The WAV uses the interval from 0.5 to 1.5 seconds of each dwell, shifts the pilot to approximately 1 kHz and applies 20 ms fades at the edges. All six excerpts share one gain. The WAV plays at the original speed and contains no programme audio. It demonstrates reception, not listening quality.

The CSV records the first sample index in each packet, the receiver's pilot score (locked at 5 of 8), and the last confirmed programme identifier (`0000` means unconfirmed). These counts measure packets reporting an ID, not independent RDS decodes. Pilot amplitude is the magnitude of the 50 ms complex mean in PCM counts, before playback gain. It is not a calibrated RF power measurement.

## Repeat the measurement

Close the player, open FM Radio on the handheld, and set a nonzero receiver volume. Use the [player dependencies](../../design/sdr.md#windows-listening) and run from the repository root with your own serial number and a fresh output directory.

```powershell
python scripts/fm_pilot.py --serial YOUR_USB_SERIAL --out my-fm-check
```

The script restores the initial dial setting and writes `pilot.wav` and `packets.csv`. Reopen the player when it finishes. Reception and station IDs will vary by location.
