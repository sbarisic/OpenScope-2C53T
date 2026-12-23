# Key handling and Settings apps

This change builds on commit `1ab7f2e`. See the [button manual](../button_manual.md#shortcuts-and-held-keys) for controls. The hardware was disconnected during development. All results below come from builds or simulations.

## Input path

The scanner drives one open-drain column low at a time. Two columns sharing at least two active rows indicate an ambiguous rectangle. The decoder quarantines those corners until each affected key has been released for ten scans. POWER, PRM and UP have independent lines. The event mask uses bit `button_id_t` and reserves bit zero. The public button IDs stay unchanged.

The input task resolves taps, holds and shortcuts. It waits for the earliest repeat, guide deadline or housekeeping tick. A full input queue cancels pending gestures and repeats, drains stale events and requires a release of held keys. The factory reset-to-updater path requires a clean physical MENU and POWER pair and checks it again after flushing settings. Remote taps cannot authorize that reset.

The display task handles panning and the two apps. The ADC records and FPGA payload stay unchanged. The apps share one 21,120-byte workspace in the existing pool, including an RGB565 transfer row. Teapot uses two one-bit masks for near and far wires. Pulse Flight uses a fixed 120 Hz simulation with at most 100 ms of catch-up per update.

## Offline validation

The reference and modified builds used Arm GCC 13.2.1 and the same stream FPGA input. The combined build uses `make guest-stream CAN_LISTEN=1 DISPLAY_PIPELINE=1` under `firmware/`. Timestamp strings vary across builds.

| Check | Result |
| --- | --- |
| Combined image | 576,940 bytes, up 18,024. The slot has 180,820 bytes left |
| Static RAM | 160 bytes added, leaving 2,472 bytes below the handoff area |
| Input queue | 15 slots. Each snapshot uses 12 bytes, replacing a one-byte ID. This adds 165 bytes of queue payload before heap alignment |
| Other builds | Legacy display, stream without CAN, guest, emulator and ordinary application linked |
| Image integrity | Single matching stream payload, correct guest vectors and boundaries. The RAM installer check followed six functions |
| Native tests | All 4,096 electrical switch sets, 105 key pairs, debounce, ghost suppression, modifier timing, repeat policies, pool ownership, game states and full teapot rotation |
| Native simulator | 24 existing screens passed. Extra checks exercised shortcut release order, trigger steps and sources, frozen record panning, Meter views, both apps, CAN exclusion and FFT restoration |

Run `make -C firmware test-keys` for the portable tests. The same test passed with address and undefined behavior sanitizers. Run `make -C emulator/web test` for the UI tasks. The native simulator uses a 50 ms display timer. Its FPS readout is specific to that environment. Browser translations and a WebAssembly build were not tested.

## Device checks still pending

Keep each check under a minute. Preserve the known working fallback slot. Disconnect probes and leads before updating.

1. Compare two `btn stats` reports during idle and USB streaming. The nominal scan target is one scan per millisecond. Check the maximum scanner cycle count against 12,000 cycles at 240 MHz and watch queue losses.
2. Check settling and release with single keys, both downward diagonals, opposite directions, channel pairs and both modifier release orders. Exercise ambiguous combinations with reset intercepted in diagnostics.
3. Confirm stable readings and markers during RUN and STOP panning. Check Meter, Generator, CAN, Persistence, FFT and Waterfall after app exit.
4. Check both animations for tearing and dropped frames. Measure heap minimum and task stack headroom. Verify power and auto-off overlays. Compare fresh capture rate and a brief 250 kS/s stream against the baseline.
