# Live voltage interlock

**Settings → Voltage Interlock → Auto checks** defaults to Off on blank settings and when migrating from the limits-only format. With checks off, resistance, continuity, diode and temperature route directly. Current and capacitance require a new physical OK on the handheld. A remote command cannot acknowledge either prompt. The Function picker shows the active policy.

Turning checks on runs the validation sequence below. The [adapter](../../firmware/src/drivers/meter_guard.c) fixes `reference_verified` to false pending independent AC and DC tests. In that state the firmware inhibits all nine protected routes with checks enabled. A corrupt settings tail selects a visible fault with routing inhibited. While an enabled setting is stored, the firmware reserves an append for switching it off and refuses page compaction that could erase the only copy. A change to startup or display quality that needs compaction can therefore fail while checks are armed.

An interlock can reduce accidental function changes. It cannot prove a circuit
is isolated, detect a connection to a separate current jack, protect against
a voltage applied after a check, or guarantee that a short pulse was sampled.
Follow the [FNIRSI manual](https://manuals.plus/fnirsi/2c53t-50mhz-handheld-oscilloscope-multimeter-manual)
for jack selection, circuit isolation and capacitor discharge.

## Request handling

| Target | Checks before entry in a qualified build |
|---|---|
| DC or AC voltage | Request voltage directly. Verify the selector and wait for a fresh report. |
| Resistance, continuity, diode, temperature | Check fresh DC and AC measurements. |
| DC mA, AC mA, DC A, AC A | Check both voltages, require physical OK for the indicated jack and series wiring, repeat both checks. |
| Capacitance | Check both voltages, require separate physical OK for isolation and discharge, repeat both checks. |

The Function picker and USB share the input task. Browsing and reselecting
the active function leave the hardware unchanged. A live high voltage or
overload can veto immediately. Only new reports after selector setup and
settling can qualify. The receiver checks the selector sequence, wake and
echo, parser result, units, family, receive time and receive losses before
counting readings. HOLD, Relative and smoothed values do not qualify.
Ambiguous zero-detect reports are rejected, including when the UI shows zero.
This can block a disconnected input.

A confirmed AC selector can initially report a fully blank display. While
waiting for its first numeric report the interlock ignores only a fresh,
well-formed blank with all four digit patterns extinguished. No time or
reading count is credited. Partial blanks, held readings, missing reports,
overload and blanks after a numeric result still block. The stage deadline
and the age of the first voltage check continue to run. The same wait is
never applied to DC, a cached precheck, a confirmation or a retry prompt.

A block stays in voltage measurement. After three low reports below 80% of
the relevant threshold, a fresh OK retries both checks. A retry cannot also
confirm current wiring or capacitor discharge. A confirmation expires after
30 seconds. MENU cancels and requests DC recovery. MOVE also reopens Function.
An unconfirmed recovery displays *Meter unavailable*. AUTO abandons the request
and scans voltage only. Boot enters Meter in DC voltage. Returning from another
instrument preserves only DC or AC voltage.

The [policy](../../firmware/src/drivers/meter_interlock.c) uses wrapping
millisecond ticks and integer microvolts. Each phase advances the request
epoch. The meter worker checks it before changing the front end, after waits
and on selector retries. The display leaves PC11 assertion to the worker.
The streaming build rejects raw shell operations that can bypass routing.
Use the normal instrument and meter protocols instead of shell mode writes.

## Provisional parameters

| Parameter | Value in the test build |
|---|---|
| DC and AC trip | Independent, 100 mV each by default, block on equality or above |
| Adjustment | 10–100 mV in 10 mV steps under Settings → Voltage Interlock |
| Qualification | Three consecutive valid readings per voltage function |
| Sample age and maximum gap | 600 ms |
| Setup and recovery deadline | 5.5 seconds per stage |
| Maximum age of paired evidence | 3.5 seconds from the third low report of the first function, either order |
| Remote status timeout | 2 seconds |

These are software limits awaiting measurement. The settings page uses a
three-word tagged record after the audio preference record. The final word
checks the packed limits. A torn or unknown tail prevents further writes.
An older image can read earlier audio records but may refuse to save settings
after the new tag. Calibration and the firmware slot layout are unchanged.

## Verification

Run `make -C firmware test-meter test-keys test-config-persist` and
`dotnet test -c Release` in `tools/OpenScope.Streaming`. The host tests
cover the 121 source/target combinations, simulated successful and inhibited
outcomes, signed threshold comparisons, cancellation, stale input, loss,
retry, rollover, recovery, USB events and archive compatibility.
Build `guest-stream` with and without DISPLAY_PIPELINE to check independence
from meter logging.

### First bench run with inputs disconnected

The inhibited image was 736,112 bytes (21,648 bytes free in the slot and
7,296 bytes free below the RAM handoff area). Both firmware configurations
built and 235 Windows tests passed. The RAM installer and image checks passed.

- The device booted in DC voltage. The Windows monitor confirmed AC and DC
  switches in 2.342 and 2.377 seconds respectively, measured between device
  events. These timings do not establish measurement accuracy.
- A resistance request checked DC for 2.705 seconds, then blocked on an invalid
  AC report after another 2.338 seconds. Remote cancellation restored DC in
  2.292 seconds. The reopened file had three voltage segments, 20 values
  and nine interlock events. No numeric sample was logged during the check.
- Injected LEFT opened the picker without switching. OK requested temperature.
  The converter reported a blank AC frame (class 6) after the usual discard.
  The interlock blocked and subsequently reached retry without authorizing the
  function. AUTO returned to DC. Cycling through Scope and USB Streaming and
  back to Meter also resumed the recording.
- These disconnected tests did not validate the trip limits, physical
  confirmation keys, capacitor discharge behavior or actual protected entry.
  The captured blank is a regression fixture in `test_meter_data.c`.

### Comparing check order

The diagnostic build flag `METER_ORDER_TEST=1` selects DC first for even
remote resistance request IDs and AC first for odd IDs. In this build only,
a read-only 0x2F payload of `01 AB` returns the request ID and count of initial
AC blanks as little-endian 32-bit integers. Run with probes and leads removed.
Ensure protected entry is inhibited before any request. Use the same settings,
begin each trial in DC voltage, and cancel back to DC between trials.
Alternate the order across trials. Use the device event ticks for elapsed time.

A successful comparison reaches the deliberate unverified block with three
qualifying readings in each mode. Compare completion count first, then time
left before the first measurement expires, then total time. The comparison
does not exercise the protected selector or establish electrical safety.

#### Disconnected bench results

Starting in DC voltage, the device ran DC-first, AC-first, AC-first, DC-first
and then the reverse sequence. Both batches took about 35 seconds including
cancellation and DC recovery. The table uses device event ticks, ending when
the diagnostic deliberately inhibited protected entry.

| Order | Both checks completed | Mean check time | Mean time left in 3.5 s window |
|---|---:|---:|---:|
| AC then DC | 4/4 | 5,706 ms | 796 ms |
| DC then AC | 4/4 | 5,702 ms | 504 ms |

All eight trials encountered one or two initial blank AC reports. AC-first
is the default because it leaves an extra 292 ms on average, with effectively
the same overall duration. Checking a recent live voltage for an immediate
veto still comes first. The margin is an estimate at the end of the second
check. It does not show that the subsequent selector and echo sequence
can finish in the remaining time. Keep that deadline intact and verify
the entire transition separately before release.

Before release, compare actual DC and AC readings with an independent
reference around each limit, including both DC polarities, input ranges,
ambiguous zeros, settling and warm and cold starts. Keep protected selectors
inhibited during voltage tests. Verify physical prompts separately on a
disconnected instrument. Use simulation for hazardous voltages and faults.
Do not infer detection accuracy from a software test or the device's own
display. See the [button guide](../button_manual.md#live-voltage-interlock)
and [USB contract](remote_protocol.md#voltage-interlock-v1).
