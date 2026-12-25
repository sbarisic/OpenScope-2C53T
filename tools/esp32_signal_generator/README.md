# D1 Mini ESP32 square-wave generator

Four independent hardware timers provide logic-level test signals for an oscilloscope. The sketch targets the classic ESP32 using Arduino-ESP32 3.3.5. **All four outputs start in high impedance.** The sketch disables both internal pulls and the output drivers before starting serial communication. Only an explicit `set` or `defaults` command starts a waveform.

| Channel | Pin on the board | `defaults` frequency | Period |
| --- | --- | ---: | ---: |
| 1 | IO18 | 1 kHz | 1 ms |
| 2 | IO19 | 2 kHz | 500 µs |
| 3 | IO23 | 4 kHz | 250 µs |
| 4 | IO26 | 8 kHz | 125 µs |

For a first trace, use the normal CH1 oscilloscope input. Connect the probe ground to ESP32 GND and the tip to IO18. Use DC coupling, a matching probe setting and about 1 V/div. Send `set 1 1000`. A 5 ms window shows five cycles. The nominal signal is 0–3.3 V. Send `off` when done.

## FPGA bench use

Flash and reset-test with the four signal wires disconnected. Earlier generator versions drive all pins immediately. This sketch takes control at the start of `setup()`. Its readback cannot establish the electrical state during power-up, reset or the ROM bootloader.

Verify a compatible input-only FPGA configuration and common digital ground before driving any pin. Normal streaming firmware can drive TDO. Keep the two supply rails separate. Leave the outputs off during wiring and disconnect signals before changing either board's firmware. Avoid `defaults` on a shared bus. An enabled output keeps running after the terminal closes unless the board resets.

## Serial controls

Open a serial terminal at 115200 baud, 8N1 with a newline or carriage return. Opening the port can reset the board. Settings last until reset. Outputs run without a terminal.

| Command | Result |
| --- | --- |
| `status` | Show the configured frequencies and quantized duty cycles |
| `pins` | Read back all four pin configurations and current logic levels without changing them |
| `set 1 10000` | Set IO18 to 10 kHz, 50% duty |
| `set 3 500 25` | Set IO23 to 500 Hz, 25% duty |
| `off 2` | Release IO19 to high impedance |
| `off` | Release all four outputs |
| `defaults` | **Drive all four pins** at the frequencies above, 50% duty |
| `check` | Count rising edges at each enabled GPIO using the ESP32 pulse counter |
| `help` | Show the command syntax |

`status` reports `OFF` for inactive channels. For a released pin, `pins` should show `HI-Z in=1 oe=0 peripheral=0 invert=0 up=0 down=0`. The final `level` bit can be either 0 or 1. This check reads the [ESP-IDF GPIO configuration](https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32/api-reference/peripherals/gpio.html). Measuring electrical impedance requires external equipment.

Use channel numbers 1–4, integer frequencies from 10 Hz to 10 MHz and optional duty percentages from 1 to 99. The LEDC divider quantizes frequency and duty. Very narrow duty cycles may be unavailable at high frequencies. Outputs have no guaranteed phase relation. The internal check uses the board's own timebase. Use the scope to measure actual voltage, duty and edge shape.

## Build and upload

Run from the repository root with the ESP32 Arduino core installed. Substitute the current ESP32 serial port for PORT. Flashing replaces the ESP32 application.

```sh
arduino-cli compile --fqbn esp32:esp32:d1_mini32 --upload --port PORT tools/esp32_signal_generator
```

### USB-only hardware test

Disconnect all signal wires first. This test **drives every output**, pulses reset through the USB serial bridge and checks that all pins return to high impedance before sending any release command. It requires Python and pyserial.

```sh
python tools/esp32_signal_generator/tests/verify_hiz.py PORT --usb-only
```
