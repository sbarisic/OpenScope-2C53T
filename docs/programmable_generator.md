# Programmable generator on the 2C53T

To trim a 10x probe using GEN, see [Toolset and probe compensation](button_manual.md#toolset-and-probe-compensation).

Select **Signal Generator** and press **MOVE**. This stops basic GEN playback and opens AWG with the output stopped. For a first test, select **Output** and press **OK**. **TRIGGER** stops playback and commands DAC zero, including while editing. Idle can hold a nonzero voltage. Use Stop before changing connections.

| Generator | Program |
| --- | --- |
| ![Stopped AWG with the four button labels](screenshots/awg-finish.png) | ![Draft frequency of 1001 Hz and active frequency of 1000 Hz](screenshots/awg-edit.png) |
| **Point editor** | **Saved shape on both scope channels** |
| ![Custom curve with the middle point selected](screenshots/awg-point.png) | ![Custom waveform measured through GEN loopback](screenshots/awg-custom_final.png) |

## Controls

| Screen | Keys |
| --- | --- |
| AWG | Up/Down selects a row. OK activates it. MOVE opens Program, SELECT opens Points or fires again during manual playback, PRM opens Trigger / Idle. SAVE opens the library when stopped. |
| Program and Trigger / Idle | Up/Down selects a field. Left/Right changes it. SELECT cycles the increment on numeric fields. The header shows the current setting. OK applies the draft. MENU cancels it. |
| Program | CH1 duplicates a step and switches to Sequence. CH2 removes the current step. MOVE advances to the next step. AUTO swaps with the next step. PRM opens its point editor. |
| Points | MOVE advances. Arrows adjust time and level. The first and last times are fixed. CH1 inserts after the current point, CH2 removes an interior point. SELECT changes the outgoing segment between ramp, hold, step and curve. AUTO adjusts curvature. PRM changes the increment. OK applies the entire draft, including edits made in Program. |
| Library | Left/Right selects one of 16 slots. Up/Down selects Load, Save copy, Rename or Delete. Edit names with Left/Right for position and Up/Down for character. OK accepts the name, then OK confirms the write. Loading leaves GEN stopped. |
| Armed | OK disarms on the AWG home screen. TRIGGER stops from any AWG page. |
| Viewing the output | During playback use MENU to select Oscilloscope. Return to Signal Generator and press TRIGGER to stop. Edge mode reserves the scope acquisition hardware and stops on leaving GEN. When stopped, MENU returns from AWG to the basic generator. |

The default is a 1 kHz sine, 2 Vpp, midpoint 1.65 V. Settings are nominal DAC values over 0–3.3 V. Each program holds up to eight steps and three custom shapes of up to 32 points each. Editing a shared shape allocates an independent copy if there is space. The cyan bars mark one cycle. The bright trace between them shows the sampled approximation, with a dim half-cycle on either side for context. Look for the thin gray reference where sampling changes the shape. Noise has no period markers. The point editor uses the full width for one unshifted cycle.

## Display updates

The display task presents the latest generator settings at a panel refresh slot. Output and stop commands still run in the input task. The ST7789V scanline register supplies timing at approximately 59 Hz when locked. The existing 60 Hz timer takes over while the firmware reacquires lock. The LCD updates in place, so a late transfer can still be visible.

On one handheld, 20 alternating row selections at 65 ms spacing reduced total LCD pixel writes from 2,821,016 to 330,416. Twenty alternating frequency adjustments dropped from 3,015,876 to 57,616. These counters include periodic status updates. Across those changes plus 16 waveform changes and 20 duty adjustments, the four measured runs reported one late frame and no skipped slots. Comparing the final LCD shadows below the status bar found identical pixels after cycling back to the same settings.

**Playback** supports Continuous, One shot (one period), Burst (cycle count) and Sequence (cycles or milliseconds per step, optional repeat). Set a shape, frequency, amplitude, midpoint, duty for square/pulse, phase and pre-delay per step. The clock rate is shared. Continuous manual edits at the same clock can switch at a DMA boundary. A finite manual run can defer application until it ends. Stop before changing clocks or editing an armed or repeating run.

**Trigger / Idle** offers manual, delay, edge and periodic starts. Edge uses CH1 or CH2, the selected slope and threshold, and the channel's scope range and coupling. Acquisition pauses while the FPGA listens. Busy triggers can be ignored, restart playback, or queue one more finite run. Idle can use zero, a chosen voltage, the first point or the last level. A fault stops output. Press TRIGGER to clear, then check the rate and program before starting again.

## Rate limits and evidence

The 32-bit DDS carries the fractional remainder between samples. Free-running periodic signals that repeat within 256 DAC samples use circular DMA, including tables with multiple cycles. Other programs use two 128-sample halves. Choose **250 kS/s** for arbitrary DDS, noise, bursts and sequences. Faster rates require a repeating table. A 500 kS/s sine refill took 53,747 CPU cycles in a bench run, exceeding the 46,080-cycle budget with 25% reserve. The editor now rejects that configuration before starting. The interrupt also checks DMA ordering and deadline overruns.

The following are representative scope readings from short GEN loopback tests on one unit with two 1× probes, both in DC coupling, at approximately 1.27 V/div. The requested sine was 2 Vpp. Test frequency and shape quality have different limits.

| Request | DAC rate | Samples/cycle | CH1 frequency | CH1 Vpp |
| --- | --- | ---: | ---: | ---: |
| 1 kHz | 250 kS/s | 250 | 999.91 Hz | 2.02 V |
| 25 kHz | 250 kS/s | 10 | 25.005 kHz | 1.94 V |
| 50 kHz | 250 kS/s | 5 | 49.989 kHz | 1.98 V |
| 100 kHz | 1 MS/s | 10 | 99.994 kHz | 2.02 V |
| 250 kHz | 1 MS/s | 4 | 249.975 kHz | 2.14 V |
| 500 kHz | 2 MS/s experimental | 4 | 499.915 kHz | 2.14 V |
| 1 MHz | 2 MS/s experimental | 2 | 1.00009 MHz | 1.82 V |

At 100 kHz the staircase was visible. At 1 MHz a 90° start phase produced two alternating codes and the measured output looked triangular. A zero-phase sine at exactly two samples per cycle collapses to DC and is rejected. The clock sources and analog chain limit what this loopback establishes. Absolute accuracy, independent trigger latency, retrigger dead time and loaded performance remain unverified.

Both edge inputs armed and disarmed with a stationary input. CH1 rising and CH2 falling produced no starts during those checks. The host tests cover overlap policies and the FPGA testbench covers edge logic. On hardware, a saved custom shape survived a resident update and played on both channels. A live 1 kHz to 1,001 Hz edit, cancellation, one-shot, timed burst, periodic retrigger and two-step playback were also checked. The USB shell command `gen status` reports starts, ignored triggers, missed events, worst half-fill cycles and faults.

## Build, storage and recovery

- Run `make -C firmware test-awg test-siggen test-siggen-ui test-scope-softkey test-probe`. Build the instrument FPGA with `bash fpga/build.sh --gen` after FPGA setup. Use the resulting **out/scope.fs**. The default instrument FPGA lacks the GEN edge registers. The dedicated CAN image retains CAN support.
- Build the resident application with `make -C firmware guest-instrument RESIDENT=1`. The optional `AWG_LAB=1` adds 2 MS/s. The instrument FPGA passed the build timing checks at 184, 78 and 66 MHz for the fast, SPI and slow clocks. The tested lab build with Toolset used 486,008 bytes of firmware and left 1,280 bytes below the RAM handoff area. Observed minimum free heap was 7,328 bytes.
- Back up both external firmware caches first. Use the [resident updater](../scripts/resident_usb.py) to stage and verify the compatible OpenScope application first, then the instrument FPGA. Keep the existing streaming, radio and SDR components. Verify both steps. For a downgrade restore the prior instrument FPGA before restoring older OpenScope code. Keep the matching recovery set on the PC.
- The library alternates between the last five 4 KiB sectors of each 1 MiB resident cache, at relative offset 0xFB000. Each snapshot contains a directory and independent program copies with CRCs. The commit word is written last. Unknown contents prevent reuse. A full cache erase or an updater that owns these tails can destroy presets. Preserve the full cache backups for recovery.
