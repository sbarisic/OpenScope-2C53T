# Four-pad bench check

This temporary RS3 Instrument image repurposes TMS, TCK, TDI and TDO as inputs without FPGA pulls. SPI3 diagnostic 0E bytes 32 and 33 report marker B7 and a complemented four-bit sample. From bit 0 to bit 3 the order is TMS, TCK, TDI, TDO. The normal instrument firmware does not expose this field.

On the classic ESP32, GPIO18, GPIO19, GPIO23 and GPIO26 (bits 0 through 3) remain inputs. The 115200 baud commands are `status`, `off` and `pull 0` through `pull F` (one uppercase hex digit). Each set bit selects a weak pull-up, each clear bit a weak pull-down. The sketch releases all pulls after three seconds without a new pull command. Observed levels can float when idle.

## Build and test

Keep signals disconnected for flashing and resets. Use the existing Linux FPGA toolchain. From the repository root, set TOOLCHAIN to the absolute path of the installed FPGA .toolchain directory and run `bash tools/pad_probe/build.sh /tmp`. The output is a single instrument.rs3 in a new directory. Follow [RS3 subsequent updates](../../docs/design/rs3.md#subsequent-updates) with the seven matching peers and only the instrument role. Preserve the previous set for restoration. Compile the sketch with Arduino-ESP32 3.3.5 using `arduino-cli compile -b esp32:esp32:d1_mini32 tools/pad_probe`.

Use Oscilloscope with GEN off. Replace the COM numbers as needed. Run the first command with separate devices only. It resets the ESP and checks its local inputs. The second reads the scope without changing the ESP.

```sh
python tools/pad_probe/check.py isolated --esp COM18
python tools/pad_probe/check.py read --scope COM16
```

Identify digital GND independently with power disconnected. Never guess ground from jumper color. Use common digital GND, separate supplies and one verified 3.3 V-compatible signal per ESP GPIO. Keep any series resistors. Leave the fifth pad unwired. Disconnect the signals before switching apps, resetting or flashing either device.

With both boards ready and signals connected, run `python tools/pad_probe/check.py linked --esp COM18 --scope COM16`. The script infers the signal order using one high bit at a time, then checks all 16 combinations. A failed test can indicate wiring, loading or competing pulls. A pass establishes static logic transfer only.
