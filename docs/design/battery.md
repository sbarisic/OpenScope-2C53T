# Battery monitor on the 2C53T

Open **MENU → Toolset → Battery Diagnostics**. In the resident instrument build, press **SELECT** to cycle profiles. MENU, LEFT or OK returns to Toolset and restores Normal. Profiles are temporary. Each visit starts in Normal.

| Profile | Backlight | Scope acquisition |
|---|---|---|
| Normal | Full | Follows the instrument's existing RUN/STOP state |
| Eco | 20% PWM duty | Paused with the slow converter clock |
| Deep charge | 10% duty, dark after 10 seconds | Paused with the converter clock outputs held static |

When dark, tap SELECT once to wake the display without changing profile. A second tap returns to Normal. Both reduced-power profiles skip hidden instrument rendering and use Cortex-M4 interrupt sleep when idle. They keep USB, buttons, DMM processing, battery history and low-voltage protection running. Deep charge leaves the FPGA configured and its PLL running. The MCU clock stays at its normal rate while awake.

**Busy** means that another operation needs priority, for example GEN output, meter logging or a recent USB waveform request. Requesting a waveform during Eco or Deep charge releases the pause and returns NOT_READY on that request. Retry after capture resumes. Active clients prevent selecting a lower-power profile. Leaving a profile restores the selected timebase without forcing a stopped scope to run.

The USB `battery` command reports the effective `profile` and the acquisition task's `parked` acknowledgement (0 Normal, 1 Eco, 2 Deep charge), backlight `duty`, FPGA transition `faults`, idle sleep entries, frame generation and busy status. The FPGA acknowledges the converter mode through register 0x0E. Neither the sleep counter nor the charge indicator measures battery current.

A USB host connection and charger activity are independent indicators. USB means the USB device stack reports a configured connection. It cannot detect a power-only cable.

### Profile check on one USB-connected 2C53T

With the meter in DC voltage and GEN off, collect 12 consecutive battery ticks per profile. Use the median of the final seven one-second `sample_mV` estimates in each interval. The first reading can still contain samples taken before the keypress.

| Profile in test order | Estimate | Debounced pin state at end | Scope frame generation change |
|---|---:|---|---:|
| Normal | 3.848 V | Idle | +4394 |
| Eco | 3.917 V | Idle | 0 |
| Deep charge | 3.941 V | Charging | 0 |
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

ADC shows the trimmed mean PB1 count and Ref the mean internal reference count. Span includes the extremes of all valid paired voltage estimates. The graph shows the one-second estimates after trimming one eighth from each end. Fewer than 48 valid pairs leave a gap. The large readout smooths these estimates with a 1/8 exponential update after three valid windows. The percentage uses the factory voltage bands with 11 mV hysteresis on the corrected estimate. CHG indicates the charger pin state.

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
