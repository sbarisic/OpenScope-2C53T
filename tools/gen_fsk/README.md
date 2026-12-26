# Reverse link bench test

The resident OpenScope instrument sends a phase-continuous two-tone signal
from GEN. A classic ESP32 reads GPIO33 and streams complex samples to the
PC. The PC schedules the packet and decodes it. Both boards shared USB
ground during these tests. The insulated wires were alongside each other
without metal contact. The test does not distinguish capacitive pickup
from coupling through a common supply or ground.

## Short bench results

The most successful center in the 5 bit/s comparison was 24,439 Hz.
With the generator at 3.3 Vpp nominal, its two tones were 23,939 and
24,939 Hz. These are commanded frequencies. The receiver estimated
about +28 ppm relative offset on this pair of boards.

| Channel bit/s | Bit errors before correction | Exact three-byte packets with valid CRC | Payload bit/s during a successful burst |
|---:|---:|---:|---:|
| 5 | 5/64 | 1/1 | 1.875 |
| 8 | 19/256 | 4/4 | 3 |
| 10 | 32/320 | 5/5 | 3.75 |
| 20 | 23/128 | 0/2 | ? |
| 25 | 15/64 | 0/1 | ? |
| 40 | 15/64 | 0/1 | ? |
| 50 | 25/64 | 0/1 | ? |

These are short tests. Setup, guard intervals and host processing add time.
One additional 40 bit/s attempt failed a harness assertion before a usable
capture was saved. The table counts only completed captures. The 20 bit/s
RX2 packet had the expected data but failed CRC. An eight-second control
with GEN off also failed CRC. See [individual results](bench.csv) for the
initial uncoded tests, gain and sampling comparisons and packet results.

## Reproduce

Use the resident instrument build with CH1 streaming and the included
[Arduino sketch](esp_rx/esp_rx.ino) built for esp32:esp32:d1_mini32. The
sketch also retains the separate GPIO26 transmit experiments. The reverse
link uses only the receiver and leaves GPIO26 idle.

* Use only the isolated wire ends for this bench test. Leave all probes,
  meter leads and external circuits disconnected. Keep the two signal
  wires insulated from one another.
* The tested ESP32 has a 400 ohm resistor between GPIO18 and GPIO33
  and another 400 ohm resistor from GPIO33 to ground. The pickup wire
  is AC coupled through a 100 nF capacitor and 220 ohm series resistor
  to GPIO33. GPIO18 biases this divider during capture. Check the wiring
  before running the sketch.
* Open Signal Generator on the handheld, select Sine and leave output
  OFF. The burst uses the existing amplitude and offset. Close other
  serial applications.
* Install Python 3.10+, NumPy and pyserial. Find the USB serial numbers
  with python -m serial.tools.list_ports -v. From the repository root,
  substitute the identifiers below. Running the command starts one burst.

    python tools/gen_fsk/reverse_link.py --scope-serial SCOPE_ID --esp-serial ESP_ID --rate 10 --send GEN

The tool reports raw errors, CRC and recovered bytes. It returns nonzero
for a CRC failure or payload mismatch. Add --save capture.npz to retain
the complex samples. Each packet has 24 payload bits and CRC-8 (0x07),
then a tail-biting rate-1/2 convolutional code (171, 133 octal) and fixed
XOR mask. A soft Viterbi decoder estimates the bits without the expected
message. The PC uses the command timestamp for coarse alignment and
searches +18 to +38 ppm, based on a previous continuous tone measurement.
Different boards may need a different search window.

## Firmware and checks

The USB command is genfsk CENTER_HZ BIT_S REPEATS BITS. The center must
be 6000 through 24500 Hz. The rate must divide 1000 exactly. Supply 1
through 64 binary digits and 1 through 255 repetitions, up to 24 seconds
in total. A zero selects center minus 500 Hz and a one selects center
plus 500 Hz. TMR7 clocks DAC2 at 128 kS/s using DMA2 channel 4.
The scope checks the mode, waveform and DTR before starting. During the
burst a key press, loss of DTR or DMA error stops output. FSK END codes
0, 1 and 2 mean complete, cancelled and DMA fault respectively.

The ESP32 fast2 command groups four readings at 2 MS/s before mixing at
500 kS/s. A third-order CIC decimates to 5 kS/s complex. Each capture
checks bias, ADC channel, clipping, lost frames, byte count and stream
CRC32 independently of the packet CRC. The initial ungrouped 2 MS/s
prototype overflowed and was replaced before the sweep.

Run make -C firmware test-siggen test-siggen-ui for host checks and
python -m unittest discover -s tools/gen_fsk for the decoder tests.
