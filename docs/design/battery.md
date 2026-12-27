# Battery monitor on the 2C53T

Open **MENU → Toolset → Battery Diagnostics**. The meter, scope or generator continues in its existing mode. MENU, LEFT or OK returns to Toolset. A USB host connection and charger activity are independent indicators. USB means the USB device stack reports a configured connection. It cannot detect a power-only cable.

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

Each second the monitor takes a nine-conversion burst. The screen shows the median ADC count, usable count, and within-burst peak-to-peak spread. The graph shows the most recent 60 burst medians in millivolts, with gaps for unavailable readings. The numerical voltage uses a 1/8 exponential update after three valid bursts. The percentage uses the stock bands with six counts of hysteresis in each direction so it can recover after a load transient. During charging it continues measuring and the top bar shows CHG. These are voltage estimates under load. Neither the ADC scale nor remaining capacity has been independently calibrated.

The existing low-voltage cutoff is preserved in ADC counts (below 2049). The old display formula gave 3299 mV at 2048, the stock formula gives 3600 mV. A warning needs ten consecutive low readings outside the charging state. Shutdown is due at the 39th such sample. Invalid bursts break the run. Redrawing the LCD does not advance it.

## USB bench check

On one connected 2C53T the previous build reported 3889–3890 mV and 57–58%. After the change, 21 polls spanning 25 seconds returned medians of 2409–2419 counts, filtered estimates of 4243–4246 mV and 100% throughout. The live PC7 and PC14 labels can change before the debounced state follows. Short PC7 lows were observed. Sustained charging, charge completion and physical low-battery shutdown were not exercised on this unit. The filter tests simulate those inputs.
