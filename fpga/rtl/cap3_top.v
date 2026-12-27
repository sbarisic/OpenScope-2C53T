// cap3_top.v — M65: cap2 (M64i) plus a hardware trigger, in stock's record
// format so the unmodified OpenScope firmware and its regression suite apply.
//
//   * Ring buffer. After a handover the engine writes at least PRE (512)
//     fresh samples, then arms.
//   * Trigger: CH1 (right bus) crosses L = reg 0x08 in either direction
//     ((prev < L) != (cur < L)); EXP-53/56's "code - 28" is that crossing seen
//     in the firmware's record buffer, which is raw - 28 (M65b);
//     the firmware filters the edge (trig_edge.c). Then POST (512) samples
//     including the trigger sample, then hold. The record is delivered as
//     written: oldest sample at the write pointer, trigger 512 after it.
//   * Handover (M65d): the 04 read of a held record strobes PC0, once per
//     04/05 pair (EXP-72: stock gives 1 per handover; EXP-53: 6-9 us into the
//     04 read. Ours is at the 04's last bit). The 05 read ends the handover.
//   * Hold (M65d): OFF by default, the refill starts at once. "0D" bit 4 = 1
//     freezes the buffer for HOLD osc cycles (~198 ms) first, which gives
//     stock's fill + ~202 ms cycle (EXP-72) for comparisons. Never in raw mode.
//   * Edge select (M66), "09 xx": bits 1..0 = 0 either edge (boot, as stock),
//     1 rising, 2 falling; bits 7..4 = hysteresis H in ADC counts. Rising
//     fires on the first sample >= L after one < L - H; falling on the first
//     < L after one >= L + H. Without H the ~+/-2.5 counts of noise on a slow
//     ramp fire the wrong edge. Either-edge ignores H. While averaging, H is
//     in 1/8 counts instead: the noise is that much smaller (M70).
//   * Trigger level, "08 cc ff": ff bits 7..4 = sixteenths of a count above
//     cc (M70). Optional; "08 cc" alone clears them. Only averaged samples
//     have fractions: any other sample is above L from the next whole count on.
//   * Record format (M67), "0A xx" (boots 0 = stock's format):
//     bit 1 = time order: a held record is read oldest sample first, so the
//       trigger is always at index 512. Reads during a fill stay raw.
//     bit 0 = peak detect: samples come in pairs, min at even and max at odd
//       addresses, over every ADC sample of two sample intervals. The trigger
//       then compares every ADC sample (a min/max stream would read a falling
//       step as low-then-high) and the pair holding the event is 512/513.
//       Changing it restarts the fill, so no record mixes the two formats.
//   * Trigger position (M68), "0B hh ll" = N, the samples from the trigger to
//     the end of the record, trigger included; even, 2..65534, boots 512. The
//     trigger is at index 1024 - N of a time-ordered record. The fill writes
//     1024 - N fresh samples before arming (at least 1). N > 1024 is a delay:
//     the record starts N - 1024 samples after the trigger. Writing it
//     restarts the fill, so no record mixes two positions. Raw mode ignores it.
//   * Averaging (M69), "0A xx" bit 2 (peak detect wins if both are set): a
//     sample is the mean of the first 2^k ADC samples of its interval, the
//     largest power of two that fits (64 of 100 at 0x0D .. 4096 of 5000 at
//     0x12), as 8.8 fixed point. 04/05 return the whole part, 14/15 the
//     fraction (0 in the other formats); read 14/15 before the 05, which ends
//     the handover. The trigger compares the averaged samples.
//   * A timebase change restarts the fill (M69): no record mixes two rates.
//   * Rates (M71). The engine below takes every converter reading at 12.5 MS/s
//     and gives codes 07 and 09..14 (12.5 MS/s .. 500 S/s). Averaging needs an
//     interval of 25 readings, so it starts at 0B (500 kS/s); above that the
//     samples are plain ones and 14/15 read 0.
//   * Fast engine (M72), codes 00..06 and 08: module fastcap, its own clock
//     (the PLL's CLKOUTD, which also clocks the converters in stock) and its own
//     two block RAMs. CLKOUTD3 is 62.5 MHz, measured on the bench 2026-12-18:
//     stock records on both of its edges.
//     125, 62.5 (05), 25 (06) and 5 MS/s (08). No peak detect or averaging.
//     "0F xx" (boots 03): bit 0 / 1 = take CH1 / CH2 on the falling clock edge.
//     Both channels are clean there and neither is on the rising edge (bench, 2026-12-19).
//     The converters run in antiphase, as in stock: in phase at 125 MHz CH1's
//     returns garbage whatever its input (bench, 2026-12-18).
//     Simple steps only: counters of 3 bits with registered carries, compares
//     over 3 clocks. With ordinary ones (3.4 ns according to nextpnr) single
//     bits of the pre-trigger count came out wrong on the chip at 8 ns.
//   * Request (M74), "0C xx": no trigger came, fire at the next sample once the
//     fill is long enough. For AUTO, which used to read the buffer while it was
//     being written. The record is a normal one, complete and held, but byte 2
//     of its 04/05 reads has bit 7 set. A trigger that came first wins, and the
//     request is dropped with the record. It also cuts a delay short: past
//     N = 1024 the slow engine records 1024 samples from the request, not N.
//   * Source (M66), "06 xx" bit 0: 0 = CH1, 1 = CH2 (stock's register).
//   * Raw mode ("0D" bit 3) keeps cap2's linear records: waddr restarts at 0
//     and the trigger fires on the first armed sample.
// cap2's header follows.
// cap2_top.v — M64: cap1 (M63f) plus stock's PLL and a raw bus capture.
//
// Why: cap1 clocks the AD9288 from the 25 MHz osc and the ADC converts (stop
// the clock, the bus freezes) but never follows its input, with every pad and
// bank now matching stock (M64 packer fixes). Stock clocks the ADC from its
// rPLL (CLKOUTD -> GB50 -> ODDR on IOL5B) and captures on CLKOUTD3 (GB20)
// with IDDRs, at a frequency nobody has measured (docs/09 S0).
//
// What this adds to cap1 (everything else is unchanged):
//   rPLL with stock's configuration, injected as RAW_* fields at PNR (the M42
//     flow); CLKIN is the osc net, stock's fields select the input.
//   Frequency counters: each PLL output -> 10-stage ripple /1024 -> rising
//     edges counted in the osc domain over 2^20 osc cycles. f = count x
//     24414.0625 Hz if osc is 25 MHz. LOCK level + a lock-lost flag.
//   "0D xx" widened: bits 2..0 = ADC clock source
//     0 osc/2  1 osc/4  2 held LOW  3 held HIGH
//     4 PLL CLKOUTD (stock's ADC clock)  5 CLKOUTD3  6 CLKOUT  7 CLKOUTP
//   bit 3 = RAW: write every osc cycle, no decimation; the CH2 record then
//     holds {adc_q, ph[1:0], src[2:0], 2'b0} per sample instead of the right
//     bus, so a record shows each pin across the ADC clock cycle.
//   Diagnostics (op 0x0E) bytes 13..: {lock, lock_lost, win[5:0]}, then
//     stream and CAN capabilities. Instrument bytes 20..23 and 30..31
//     carry the gated edge counter (see fpga/README.md).
//
// cap1's header follows for the protocol and the decimated path. Its clocking
// paragraph is history: M63c moved the ADC clock to a fabric flop, and this
// file adds the PLL sources and (with -DADC_ODDR) stock's ODDR forwarding.
// | cap1_top.v — S4 step 2: CH1 captured from the real ADC, read out over the
// | protocol proven by tp_top.v (M62). First image that samples the board.
// |
// | Clocking (deliberately PLL-free; the stock PLL's output frequency has never
// | been measured, docs/09 §2.3):
// |   osc      IOL5A  25 MHz board oscillator (stock: R5C1 IBUF -> GB70)
// |   adc_clk  IOL5B  ODDR forwarding osc to the AD9288 (stock forwards its PLL
// |                   clock from the same site, R5C1_B). So the ADC converts at
// |                   the osc rate, ~25 MS/s, inside the AD9288's range.
// | Both sites are absent from the QFN48XF package table but live on the board
// | (docs/06 M45); they are constrained by site name.
// |
// | CH1 data D7..D0 (docs/06 M4: left-edge tiles top->bottom = D7->D0):
// |   IOL6A D7 (pin 4)  IOL6B D6 (pin 5)  IOL11A D5 (pin 7)  IOL11B D4 (pin 8)
// |   IOL15A D3 (site)  IOL15B D2 (site)  IOL17A D1 (pin 11) IOL17B D0 (pin 12)
// | Sampled on the FALLING edge of osc, half a period after the ADC clock rises:
// | at 25 MHz the AD9288's output delay plus pad delays (~10 ns) leaves the bus
// | settled well before it and well after the previous transition.
// |
// | Timebase: decimate the ~25 MS/s stream into a 1024-sample record. Register
// | 0x01 takes OpenScope's timebase codes (fpga_apply_timebase): if osc is
// | really 25 MHz these give the round rates its table measured against stock:
// |   0x0D /200 = 125 kS/s   0x0E /500 = 50 kS/s   0x0F /1000 = 25 kS/s
// |   0x10 /2000 = 12.5 kS/s 0x11 /5000 = 5 kS/s   0x12 /10000 = 2.5 kS/s
// |   anything else (incl. the arm write's 0x08): /2000
// | A known input tone therefore MEASURES the oscillator.
// |
// | Handshake (stock's shape, OpenScope EXP-53/54): fill 1024 samples, then
// | HOLD. A 0x04 read that returns a full record strobes DRDY (pin 32 = PC0,
// | M62) at its last bit and restarts the fill. Reads during a fill return the
// | partial buffer and do not strobe. No trigger yet: free-run.
// |
// | Readout: identical framing to tp_top.v (bytes 0..2 = {0,frames}, C3,
// | opcode; bytes 3.. = samples); SO launched on the rising SCLK edge. CH2
// | (0x05) returns a flat 0x80 for now. Other opcodes return "TP01" (so the
// | post-arm 0x03 status still reads C3 03 54 50).
`default_nettype none
module cap3_top #(parameter WBITS = 20, parameter HOLD = 4950000) (
    input  wire       sclk,
    input  wire       si,
    input  wire       csn,
    output wire       so,
    output wire       drdy_n,
    input  wire       osc,
    output wire       adc_clk,
    input  wire [7:0] adc_d,
    input  wire [7:0] adc2_d,                    // M63d: right-edge bus, order unknown
    // Converter clocks: adc_clk (IOL5B) is CH2's, ior1a (IOR1A) is CH1's.
    // Measured 2026-12-18: hold one still and only its channel stops.
    output wire       ior1a,
    input  wire       ior1b,
    input  wire       iob7b
);
    // M65c: CH1's bit 7 is IOR1B (stock's IDDR pad there), not the IOR15A
    // placeholder the pin file gives adc2_d[7], which reads a constant 1.
    // Proven by a DAC1 sweep: {IOR1B, low 7} runs 0..255 monotonically.
    wire [7:0] adc2 = {ior1b, adc2_d[6:0]};

    localparam [15:0] LAST_BIT = 16'd1027 * 16'd8 - 16'd1;

    // ======================= SCLK domain: protocol ==========================
    // Longest SPI read is 1027 bytes (8216 bits). Avoid a redundant
    // pair of counter stages and wide decode gates on this small FPGA.
    reg [13:0] cnt;
    initial cnt = 16'd0;                          // GSR value; CSN never rises before frame 1
    // M63: the async clear goes through one LUT. csn arrives on a clock-capable
    // pin, so nextpnr routes it straight off the IBUF on long-wire segments, and
    // apicula's GW1N-2 segment map is derived from GW1N-1, never validated. M62
    // (tp_top) landed on segment 1 and worked; the first cap1 build landed on
    // segment 0 and the counter clear did not reach (bench: reads came back as
    // the fill pattern shifted, opcode never decoded, PC0 silent). A LUT driver
    // makes it an ordinary fabric net. Timing is irrelevant: it only has to
    // settle while CS is high.
    wire csn_r;
`ifdef SIM_BEHAV
    assign csn_r = csn;
`else
    LUT1 #(.INIT(2'b10)) u_csn_buf (.I0(csn), .F(csn_r));
`endif
    always @(posedge sclk or posedge csn_r)
        if (csn_r) cnt <= 16'd0;
        else     cnt <= cnt + 16'd1;

    reg [6:0] sr;
    reg [7:0] op, reg01, reg08;
    reg       op7;                                // M74: bit 7 of the opcode's echo, or "requested"
    reg       rq_tog;                             // M74: toggles with every "0C xx"
    reg       got4;                               // M74: the last 04 read returned a held record
    initial begin got4 = 1'b0; op7 = 1'b0; rq_tog = 1'b0; end
    reg [3:0] reg08f;                             // M70: sixteenths of the level
    reg [3:0] mode;                               // M64: {raw, src[2:0]}, "0D xx"
    reg       holden;                             // M65d: "0D xx" bit 4
    reg [7:0] reg09;                              // M66: {H, 2'b0, edge}
    reg       src;                                // M66: "06 xx" bit 0
    reg [2:0] reg0a;                              // M67: {M69 average, time order, peak detect}
    initial reg0a = 3'd0;
    reg        fast;                              // M72: the fast engine's codes
    reg [1:0]  reg0f;
    initial begin fast = 1'b0; reg0f = 2'b11; end
    wire       f_full, f_hit, f_armed;
    wire [9:0] f_waddr;
    wire [7:0] f_rd1, f_rd2;
`ifndef STREAM_BITMAP
    wire [23:0] fc_total;
    wire [7:0] fc_stamp;
    // Two SPI stamp bytes bracket the three gate-held data bytes.
    // Reject a change or an invalid gate in software. Each boundary
    // has at least eight SPI clocks of margin.
`endif
    reg [15:1] npost;                             // M68: "0B hh ll", bit 0 is always 0
    reg        pos_tog;                           // toggles with every write of it
    initial begin npost = 15'd256; pos_tog = 1'b0; end
    initial begin mode = 4'd0; holden = 1'b0; reg09 = 8'h00; src = 1'b0; end
    wire clkout, clkoutp, clkoutd, clkoutd3, lock;
    reg [6:0] frames;
    reg       full_s1, full_s2, fvalid, rd_tog, drdy;
    reg       ack_tog, ack_s1, ack_s2;               // M65: refill acknowledged (osc -> sclk)
    initial begin
        op = 8'h00; reg01 = 8'h10; reg08 = 8'hAD; reg08f = 4'd0; frames = 7'd0;
        full_s1 = 1'b0; full_s2 = 1'b0; fvalid = 1'b0; rd_tog = 1'b0; drdy = 1'b0;
        ack_tog = 1'b0; ack_s1 = 1'b0; ack_s2 = 1'b0;
    end
    wire full;                                    // osc domain, below
    reg        full_r;                            // M65: declared early (diag byte 8)
    reg [9:0]  pre;
    reg [15:0] post;
    reg        armed, hit;
    reg        rq1, rq2, rq3, rqp, asked;         // M74: rqp = request waiting, asked = it fired
    wire       f_asked;
    initial begin rq1 = 1'b0; rq2 = 1'b0; rq3 = 1'b0; rqp = 1'b0; asked = 1'b0; end
    reg [11:0] prev1;
    reg [9:0]  waddr, base3;
    initial base3 = 10'h3FD;
    // PLL counter results (osc domain, below), read quasi-statically
    reg        lock_s, lock_lost;
    reg [5:0] win = 0;
    reg [WBITS-1:0] wcnt = 0;
    // osc-domain diagnostics, read quasi-statically in the 0x05 window
    reg [7:0] d_r, seen1, seen0, fills, d2_r, seen1b, seen0b;
    initial begin d_r = 8'h00; seen1 = 8'h00; seen0 = 8'h00; fills = 8'h00;
                  d2_r = 8'h00; seen1b = 8'h00; seen0b = 8'h00; end
    always @(posedge sclk) begin
        sr      <= {sr[5:0], si};
        full_s1 <= full;                          // sync; settled by edge 7
        full_s2 <= full_s1;
        ack_s1  <= ack_tog; ack_s2 <= ack_s1;      // same settling as full
        if (!csn && cnt == 16'd7) begin
            op     <= {sr, si};
            // M65: a record handed over by a 05 read stays invalid until the osc
            // domain has acknowledged the refill (it clears `full` in the same cycle)
            fvalid <= full_s2 && (ack_s2 == rd_tog);
            // M74: 04 and 05 only; the echo of 0E is how software knows this design
            op7    <= sr[6] || (sr == 7'h02 && full_s2 && (ack_s2 == rd_tog) && (fast ? f_asked : asked));
            if ({sr, si} == 8'h04) frames <= frames + 7'd1;
        end
        if (!csn && cnt == 16'd15 && op == 8'h01)
begin reg01 <= {sr, si};              // timebase write "01 xx"
`ifdef STREAM_BITMAP
                  // The streaming image uses the slow ADC engine exclusively.
                  fast <= 1'b0;
`else
                  fast  <= {sr, si} < 8'h07 || {sr, si} == 8'h08;
`endif
              end
        if (!csn && cnt == 16'd15 && op == 8'h0F)
            reg0f <= {sr[0], si};
        // M65: trigger level "08 cc"; M70: "08 cc ff". Between the two bytes the
        // osc domain sees cc.0, for one SPI byte.
        if (!csn && cnt == 16'd15 && op == 8'h08) begin
            reg08  <= {sr, si};
            reg08f <= 4'd0;
        end
        if (!csn && cnt == 16'd23 && op == 8'h08)
            reg08f <= sr[6:3];
        if (!csn && cnt == 16'd15 && op == 8'h06)
            src   <= si;
        if (!csn && cnt == 16'd15 && op == 8'h09)
            reg09 <= {sr, si};
        if (!csn && cnt == 16'd15 && op == 8'h0C)
            rq_tog <= ~rq_tog;
        if (!csn && cnt == 16'd15 && op == 8'h0A)
            reg0a <= {sr[1:0], si};
        // M68: the osc domain may use a half-written value; pos_tog then
        // restarts the fill, which throws away whatever that did.
        if (!csn && cnt == 16'd15 && op == 8'h0B)
            npost[15:8] <= {sr, si};
        if (!csn && cnt == 16'd23 && op == 8'h0B) begin
            npost[7:1] <= sr;
            pos_tog    <= ~pos_tog;
        end
        // M67: start address. waddr is frozen while a record is held (fvalid)
        if (!csn && cnt == 16'd8)
            base3 <= (fvalid && reg0a[1]) ? (fast ? f_waddr : waddr) - 10'd3 : 10'h3FD;
        if (!csn && cnt == 16'd15 && op == 8'h0D)
            {holden, mode} <= {sr[3:0], si};      // low 5 bits of "0D xx"
        if (!csn && cnt == 16'd0)
            drdy <= 1'b0;
        else if (!csn && cnt == LAST_BIT && (op == 8'h04 || op == 8'h05) && fvalid) begin
            if (op == 8'h04) drdy   <= 1'b1;      // M65d: one strobe per pair, on the 04
            else if (got4)   rd_tog <= ~rd_tog;   // M65: handover ends after the 05
        end
        // M74: a record completed between the two reads is not the 04's: until
        // 2026-12-19 the 05 ended its handover all the same, and it was lost.
        if (!csn && cnt == LAST_BIT && (op == 8'h04 || op == 8'h05))
            got4 <= op == 8'h04 && fvalid;
    end
    // Streaming is opt-in. 30 01 selects CH1, 30 03 selects the test ramp,
    // 30 00 returns both ports to the trigger recorder. SPI 31 reads a bank.
    // The SPI clock can stop. Generate PC0 from osc-domain ownership, not
    // from an SPI edge. Tags remain stable from publication through release.
    reg stream = 0, pattern = 0, re = 0, re2 = 0, test_src = 0;
    // Instrument-only 30 81: continuous slow-recorder samples. One
    // SPI 31 bank is 256 simultaneous CH1/CH2 pairs, oldest first.
`ifdef STREAM_BITMAP
    wire waterfall = 0;
`else
    reg wf_select = 0, wf1 = 0, wf2 = 0;
    always @(posedge sclk)
        if (!csn && cnt == 15 && op == 8'h30) wf_select <= sr[6];
    always @(posedge osc) begin wf1 <= wf_select; wf2 <= wf1; end
    wire waterfall = wf2 && re2;
`endif
    // Monitor control is programmed with production stopped. Write 32 (low),
    // 33 (high), 34 (bit 0 differential, 1 use CH2, 2 inverted polarity),
    // then 30 05. Values remain stable until 30 00 and the next setup.
    // 35 loads the integer CH1 decimator while stopped. 30 bit 3 selects
    // the variable-length repeat bitmap. CAN and legacy transfers stay 520 bytes.
`ifdef STREAM_BITMAP
    reg [5:0] divisor = 50;
`else
    // Only the startup pattern and the post-test refill use this
    // clock in the instrument image. Both request divisor 12.
    localparam [5:0] divisor = 12;
`endif
`ifdef STREAM_BITMAP
    // Eight 512-byte banks per plane. A producer may reuse a bank
    // only after its release toggle has crossed back from SCLK.
    localparam BANK_BITS = 3;
    localparam MIN_DIV = 2;
`else
    localparam BANK_BITS = 1;
    localparam MIN_DIV = 12;
`endif
    localparam BANKS = 1 << BANK_BITS;
    reg [BANK_BITS-1:0] wr_bank = 0, rd_bank = 0;
    reg valid_bank = 0;
    // Diagnostic bytes 18:19 identify the active image. The instrument
    // image retains fast capture and CAN. The streaming image trades
    // fast capture for the optional lossless encoder, keeping raw V1.
`ifdef STREAM_BITMAP
    localparam BITMAP_SUPPORTED = 1'b1;
    reg repeat_test = 0, adaptive = 0, triangle = 0;
    reg [1:0] encodings [0:BANKS-1];
    wire [1:0] encoding = encodings[rd_bank];
`else
    localparam BITMAP_SUPPORTED = 1'b0;
    wire repeat_test = 0, triangle = 0, adaptive = 0;
    wire [1:0] encoding = 0;
`endif
    reg codec = 0;
    reg [9:0] sizes [0:BANKS-1];
    wire [9:0] stored = sizes[rd_bank];
    wire [9:0] extent = codec ? stored : 10'd512;
    wire [12:0] last_stream_bit = {extent,3'b000} + 13'd63;
    reg [7:0] can_low = 0, can_high = 0;
    reg [2:0] can_src = 0;
    reg can_sel = 0;
    reg [BANKS-1:0] clipped = 0;
    reg [BANKS-1:0] published = 0, ps1 = 0, ps2 = 0, released = 0, rs1 = 0, rs2 = 0;
    reg [15:0] tags [0:BANKS-1];
    reg [15:0] block_no = 0;
    wire [15:0] tag = tags[rd_bank];
    always @(posedge sclk) begin
        ps1 <= published; ps2 <= ps1;
        if (!csn && cnt == 7)
            valid_bank <= ps2[rd_bank] != released[rd_bank];
        if (!csn && cnt == 15 && op == 8'h30) begin
            stream <= si;
            pattern <= sr[0];
`ifdef STREAM_BITMAP
            adaptive <= sr[4];
            triangle <= sr[5];
            repeat_test <= sr[3]; // bit 4, stable before re2
`endif
            codec <= BITMAP_SUPPORTED && sr[2] && !sr[1];
`ifdef STREAM_BITMAP
            if (!si) divisor <= 50;
`endif
`ifdef GEN_EDGE
            // Resident CAN Monitor loads can_top. Omit the legacy packed
            // monitor in this build and advertise a different capability.
            can_sel <= 0;
`else
            can_sel <= sr[1];
`endif
            if (!si) begin released <= 0; rd_bank <= 0; end
        end
        if (!csn && !stream && cnt == 15) begin
            case (op)
`ifdef STREAM_BITMAP
                8'h35: if ({sr[4:0],si} >= MIN_DIV && {sr[4:0],si} <= 50)
                           divisor <= {sr[4:0],si};
`endif
                8'h32: can_low <= {sr,si};
                8'h33: can_high <= {sr,si};
                8'h34: can_src <= {sr[1:0],si};
            endcase
        end
        // A truncated transaction does not free or advance the bank.
        if (!csn && stream && op == 8'h31 && cnt == {3'b0,last_stream_bit} && valid_bank) begin
            released[rd_bank] <= ~released[rd_bank];
            rd_bank <= rd_bank + 1'b1;
        end
    end
`ifndef GEN_EDGE
    assign drdy_n = re2 ? (published == rs2) : ~drdy;
`else
    // GEN reserves PC0 exclusively. Write 36 01 to park, program the
    // stopped comparator (32/33/34), then 36 03 to arm. Toggle bit 2 to
    // acknowledge. Return through park before release. 37 reads A0 plus
    // the synchronized command echo, event bit 3 and missed bit 4.
    // The thresholds and source remain stable across the armed interval.
    reg [2:0] gen_cmd = 0, gen_meta = 0, gen_sync = 0;
    reg [4:0] gen_s1 = 0, gen_s2 = 0;
    wire gen_event, gen_miss;
    always @(posedge sclk) begin
        if (!csn && !stream && cnt == 15 && op == 8'h36)
            gen_cmd <= {sr[1:0],si};
        gen_s1 <= {gen_miss,gen_event,gen_sync};
        gen_s2 <= gen_s1;
    end
    always @(posedge osc) begin
        gen_meta <= gen_cmd;
        gen_sync <= gen_meta;
    end
    gen_edge gen_detector(osc,gen_sync,can_src[1] ? d_r : d2_r,
                          can_low,can_high,can_src[2],gen_event,gen_miss);
    assign drdy_n = gen_sync[0] ? !gen_event :
                    re2 ? (published == rs2) : ~drdy;
`endif

    // Record read: rdata after edge e holds sample ((e + 2) >> 3) - 3, i.e.
    // the byte whose bits launch on edges 8k-1 .. 8k+6.
    // M69: {whole, fraction}; the fraction uses the half of each block RAM
    // that 1024 x 8 left empty.
`ifdef STREAM_BITMAP
    reg [7:0] mem [0:512*BANKS-1], mem2 [0:512*BANKS-1];
`else
    reg [15:0] mem [0:1023], mem2 [0:1023];
`endif
    reg  [15:0] rd1;
    wire [7:0]  rdata  = fast ? (op[4] ? 8'h00 : f_rd1) : op[4] ? rd1[7:0] : rd1[15:8];
    wire [15:0] c2    = cnt + 16'd2;
    wire [9:0]  raddr = c2[12:3] + base3;       // base3 = start - 3
    wire [8:0] str_addr = c2[11:3] - 9'd8;

    reg  [15:0] rd2;
    wire [7:0]  rdata2 = fast ? (op[4] ? 8'h00 : f_rd2) : op[4] ? rd2[7:0] : rd2[15:8];
`ifdef STREAM_BITMAP
    always @(posedge sclk) rd1 <= {mem[{rd_bank,str_addr}],8'b0};
    always @(posedge sclk) rd2 <= {mem2[{rd_bank,str_addr}],8'b0};
`else
    // A word spans two successive bytes in paired mode.
    always @(posedge sclk) rd1 <= mem[stream ? {rd_bank,str_addr[8:1],str_addr[0] && !wf_select} : raddr];
    always @(posedge sclk) rd2 <= mem2[stream ? {rd_bank,str_addr} : raddr];
`endif

    wire [15:0] j    = cnt + 16'd1;
    wire [12:0] bidx = j[15:3];
    wire [2:0]  bpos = 3'd7 - j[2:0];
    reg  [7:0]  bval;
    // M65d: the diagnostic byte is selected one edge early (c2 = next edge's j),
    // like rdata: the full mux into so_q was the slowest SCLK path (~63 MHz).
    reg  [7:0]  diag_q;
    always @(posedge sclk) case (c2[15:3])
                 13'd3:   diag_q <= 8'hA5;
                 // Parallel bus bring-up masks are diagnostic-only. The
                 // production marker replaces these four fields with the
                 // reserved 0x80 response, freeing LUTs for the divider.
`ifdef ADC_PAD_DIAGNOSTICS
                 13'd4:   diag_q <= seen1;   // left bus (CH1 record)
                 13'd5:   diag_q <= seen0;
                 13'd6:   diag_q <= seen1b;  // right bus (CH2 record)
                 13'd7:   diag_q <= seen0b;
`endif
                 13'd8:   diag_q <= {armed, hit, full_r, holden, mode};
                 13'd9:   diag_q <= d_r;
                 13'd10:  diag_q <= d2_r;
`ifdef ADC_PAD_DIAGNOSTICS
                 13'd11:  diag_q <= fills;
`endif
                 13'd12:  diag_q <= {iob7b, ior1b, 1'b0, reg0a[1:0], 3'd0};
                 13'd13:  diag_q <= {lock_s, lock_lost, win};
                 // 14..21 used to report uncalibrated PLL counters.
                 // Stream design marker; clock verification uses a known tone.
                 13'd14:  diag_q <= 8'h53;
                 13'd15:  diag_q <= 8'h01;
                 13'd18:  diag_q <= 8'hD2;
                 13'd19:  diag_q <= {2'b0,{5{BITMAP_SUPPORTED}},1'b1};
                 13'd16:  diag_q <= 8'hCA;
`ifdef GEN_EDGE
                 13'd17:  diag_q <= 8'h02;
`else
                 13'd17:  diag_q <= 8'h01;
`endif

                 13'd24:  diag_q <= npost[15:8];
                 13'd25:  diag_q <= {npost[7:1], 1'b0};
                 13'd26:  diag_q <= {5'b10000, reg0a};
                 13'd27:  diag_q <= reg08;
                 13'd28:  diag_q <= {reg08f, 4'd0};
                 13'd29:  diag_q <= {1'b1, f_armed, f_hit, f_full, fast, fast ? f_asked : asked, reg0f};
`ifndef STREAM_BITMAP
                 13'd30:  diag_q <= 8'hC1;
                 13'd20:  diag_q <= fc_stamp;
                 13'd21:  diag_q <= fc_total[23:16];
                 13'd22:  diag_q <= fc_total[15:8];
                 13'd23:  diag_q <= fc_total[7:0];
                 13'd31:  diag_q <= fc_stamp;
`endif
                 default: diag_q <= 8'h80;
    endcase
    reg [7:0] str_q;
    always @(posedge sclk) begin
        case (c2[15:3])
            3: str_q <= valid_bank && stream ? 8'hD3 : 8'h00;
            4: str_q <= tag[7:0];
            5: str_q <= tag[15:8];
            6: str_q <= codec ? stored[7:0] : {7'd0,can_sel && clipped[rd_bank]};
            7: str_q <= codec ? {encoding,4'b0,stored[9:8]} : 0;
            default: str_q <= 0;
        endcase
    end
    always @* begin
        if (bidx == 13'd0)      bval = {1'b0, frames};
        else if (bidx == 13'd1) bval = 8'hC3;
        else if (bidx == 13'd2) bval = {op7, op[6:0]};
        else case (op)
            8'h04, 8'h14: bval = rdata;
            8'h05, 8'h15: bval = rdata2;
            8'h0E:   bval = diag_q;
`ifdef GEN_EDGE
            8'h37:   bval = {3'b101,gen_s2};
`endif
            8'h31:   bval = bidx < 8 ? str_q :
`ifndef STREAM_BITMAP
                            wf_select && bidx[0] ? rd1[7:0] :
`endif
                            (extent[9] ? rd1[15:8] : rd2[15:8]);
            default: case (bidx[1:0])
                         2'd3: bval = 8'h54;
                         2'd0: bval = 8'h50;
                         2'd1: bval = 8'h30;
                         default: bval = 8'h31;
                     endcase
        endcase
    end

    reg so_q;
    initial so_q = 1'b0;
    always @(posedge sclk or posedge csn_r)
        if (csn_r) so_q <= 1'b0;
        else     so_q <= bval[bpos];
    assign so = csn ? 1'b1 : so_q;

    // ======================= OSC domain: capture ============================
    // M63c: the first build forwarded osc through an ODDR (stock's shape, but
    // stock clocks it from a PLL spine). The ADC never answered: CH1 codes did
    // not move for DC steps of -1..+2 V. apicula's GW1N-2 IOLOGIC is as
    // unvalidated as its segment map, so the ADC clock now comes from a plain
    // fabric flop, with the rate selectable over SPI ("0D xx"):
    //   0 = osc/2 (12.5 MHz)  1 = osc/4  2 = held LOW  3 = held HIGH
    // 2 and 3 are the negative controls: an unclocked AD9288 must freeze.
    // The sample is taken on the osc edge where the ADC clock falls, i.e. a
    // full osc period (40 ns) after it rose; AD9288 tPD is a few ns.
    reg [3:0] m1, m2;
    reg [1:0] ph;
    reg       adc_q;
    initial begin m1 = 4'd0; m2 = 4'd0; ph = 2'd0; adc_q = 1'b0; end
    wire [1:0] phn = ph + 2'd1;
    always @(posedge osc) begin
        m1 <= mode; m2 <= m1;
        ph <= phn;
        adc_q <= phn[0];
    end
    // M73: both converter clocks leave through the output register beside their
    // pin, as stock's do, in antiphase (in phase, CH1 reads wrong). Sent through
    // ordinary logic at 125 MHz the pulse lost its shape on the way and CH2
    // gave wrong codes. The registers run on CLKOUTD, so the slow engine's
    // 12.5 MHz is counted out there: in step with adc_q to within a clock, and
    // moved only when it is further off, so the two never jitter. It rises
    // about when adc_q does; the bus is read half a period later.
    // "0D" bits 2..0: 0 = 12.5 MHz, 3 = held high, 4 = 125 MHz always.
    reg  [2:0] qs, md1, md2;
    reg  [3:0] ec;
    reg        fs1, fs2, enc, hi_p, lo_p, hi_n, lo_n;
    initial begin qs = 3'd0; ec = 4'd0; enc = 1'b0; fs1 = 1'b0; fs2 = 1'b0; md1 = 3'd0; md2 = 3'd0;
                  hi_p = 1'b0; lo_p = 1'b0; hi_n = 1'b1; lo_n = 1'b1; end
    wire full_rate = fs2 || md2 == 3'd4;
    always @(posedge clkoutd) begin
        qs  <= {qs[1:0], adc_q};
        ec  <= (qs[1] && !qs[2] && ec > 4'd1 && ec != 4'd9) ? 4'd1 : ec == 4'd9 ? 4'd0 : ec + 4'd1;
        enc <= ec > 4'd5 || ec == 4'd0;
        fs1 <= fast; fs2 <= fs1; md1 <= m1[2:0]; md2 <= md1;
        hi_p <=  (full_rate || enc || md2 == 3'd3); lo_p <=  (!full_rate && (enc || md2 == 3'd3));
        hi_n <= !(full_rate || enc || md2 == 3'd3); lo_n <= !(!full_rate && (enc || md2 == 3'd3));
    end
`ifdef SIM_BEHAV
    reg oh_p, ol_p, oh_n, ol_n, nofast;           // +nofast stops CLKOUTD
    initial begin nofast = $test$plusargs("nofast"); oh_p = 0; ol_p = 0; oh_n = 0; ol_n = 0; end
    always @(posedge clkoutd) begin oh_p <= hi_p; ol_p <= lo_p; oh_n <= hi_n; ol_n <= lo_n; end
    assign adc_clk = nofast ?  adc_q : clkoutd ? oh_p : ol_p;
    assign ior1a   = nofast ? !adc_q : clkoutd ? oh_n : ol_n;
`else
    ODDR u_enc2 (.D0(hi_p), .D1(lo_p), .TX(1'b0), .CLK(clkoutd), .Q0(adc_clk), .Q1());
    ODDR u_enc1 (.D0(hi_n), .D1(lo_n), .TX(1'b0), .CLK(clkoutd), .Q0(ior1a), .Q1());
`endif
    wire raw  = m2[3];
    reg        he1, he2, holding;                 // M65d
    initial begin he1 = 1'b0; he2 = 1'b0; holding = 1'b0; end
    wire s_en = raw || ph[0];

    always @(posedge osc) if (s_en) begin d_r <= adc_d; d2_r <= adc2; end

    reg [7:0]  tb1, tb2;
    reg [11:0] lv1, lv2;                          // M70: 8.4, as everything it is compared with
    // M65 trigger state (osc domain)
    initial begin pre = 10'd0; post = 16'd0; armed = 1'b0; hit = 1'b0; prev1 = 12'h000;
                  lv1 = 12'hAD0; lv2 = 12'hAD0; end
    // M65b: the comparator sees the RAW ADC byte against reg 0x08. The -28 of
    // EXP-56 is the firmware's own record offset (FPGA_ADC_OFFSET): the record
    // buffer is raw - 28, so the trigger lands at code - 28 THERE.
    wire [11:0] lvl  = lv2;
    reg        tog1, tog2, tog3;
    reg [14:0] div;
    reg        we;
    reg [7:0]  wdata, wdata2;
    reg [7:0]  wfr, wfr2;                         // M69: their fractions
    // M66: the trigger looks at the selected channel's sample being written
    reg [7:0]  eg1, eg2;
    reg [11:0] lo, hi;
    reg        src1, src2, qlo, qhi, pv;
    reg        lv_tog;
    initial lv_tog = 1'b0;
    initial begin eg1 = 8'h00; eg2 = 8'h00; lo = 12'hAD0; hi = 12'hAD0; src1 = 1'b0; src2 = 1'b0;
                  qlo = 1'b0; qhi = 1'b0; pv = 1'b0; end
    // M67 peak detect: d2_r / d_r are the previous ADC sample (one s_en old)
    reg  [2:0] fm1, fm2;
    reg        fl, pfirst;
    reg  [7:0] mn1, mx1, mn2, mx2, hx1, hx2;
    initial begin fm1 = 3'd0; fm2 = 3'd0; fl = 1'b0; pfirst = 1'b1; mn1 = 8'd0; mx1 = 8'd0;
                  mn2 = 8'd0; mx2 = 8'd0; hx1 = 8'd0; hx2 = 8'd0; end
    wire       pk    = fm2[0] && !raw;
    wire [7:0] mn1n  = (pfirst || d2_r < mn1) ? d2_r : mn1;
    wire [7:0] mx1n  = (pfirst || d2_r > mx1) ? d2_r : mx1;
    wire [7:0] mn2n  = (pfirst || d_r  < mn2) ? d_r  : mn2;
    wire [7:0] mx2n  = (pfirst || d_r  > mx2) ? d_r  : mx2;
    wire       te    = pk ? s_en : we;            // trigger looks at every ADC sample
    wire [11:0] ts   = pk ? {src2 ? d_r : d2_r, 4'd0}
                          : src2 ? {wdata2, wfr2[7:4]} : {wdata, wfr[7:4]};   // fractions are 0 unless averaging
    wire       lt    = ts < lvl;
    wire       fire  = (eg2[1:0] == 2'd1) ? (qlo && !lt) :
                       (eg2[1:0] == 2'd2) ? (qhi &&  lt) :
                                            (pv && ((prev1 < lvl) != lt));
    initial begin
        tb1 = 8'h10; tb2 = 8'h10; tog1 = 1'b0; tog2 = 1'b0; tog3 = 1'b0;
        div = 15'd0; waddr = 10'd0; we = 1'b0; full_r = 1'b0; wdata = 8'h00;
    end
    // M71: converter readings per sample, less one. They come at 12.5 MS/s, or
    // 6.25 MS/s with the osc/4 converter clock.
    reg  [14:0] dtab;
    wire [14:0] dlast = raw ? 15'd0 : (m2[2:0] == 3'd1) ? (dtab >> 1) : dtab;
    always @* case (tb2)
        8'h07:   dtab = 15'd0;                    // 12.5 MS/s
        8'h09:   dtab = 15'd4;                    //  2.5 MS/s
        8'h0A:   dtab = 15'd9;                    // 1.25 MS/s
        8'h0B:   dtab = 15'd24;                   //  500 kS/s
        8'h0C:   dtab = 15'd49;                   //  250 kS/s
        8'h0D:   dtab = 15'd99;                   //  125 kS/s
        8'h0E:   dtab = 15'd249;                  //   50 kS/s
        8'h0F:   dtab = 15'd499;                  //   25 kS/s
        8'h11:   dtab = 15'd2499;                 //    5 kS/s
        8'h12:   dtab = 15'd4999;                 //  2.5 kS/s
        8'h13:   dtab = 15'd9999;                 // 1.25 kS/s
        8'h14:   dtab = 15'd24999;                //  500  S/s
        default: dtab = 15'd999;                  // 12.5 kS/s
    endcase

    // M69 averaging. Sum the first 2^k samples of the interval, then shift left
    // 12 - k times in the time left over, so the mean is always the top 16 of
    // 20 bits. The adder's carry into the upper half waits for the osc cycle
    // between two samples: 8 + 12 bits instead of a 20-bit ripple.
    reg         av;                               // averaging in force
    reg  [14:0] nsum;                             // ones above the 2^k range
    reg  [3:0]  nsh, shl;
    wire        avok = tb2 >= 8'h0B;              // M71: enough readings to average
    reg  [7:0]  alo1, alo2;
    reg         acy1, acy2;
    reg  [11:0] ahi1, ahi2;
    initial begin av = 1'b0; shl = 4'd0; alo1 = 8'd0; alo2 = 8'd0; acy1 = 1'b0; acy2 = 1'b0;
                  ahi1 = 12'd0; ahi2 = 12'd0; wfr = 8'd0; wfr2 = 8'd0; end
    always @* case (tb2)
        8'h0B:   begin nsum = 15'h7FF0; nsh = 4'd8; end      //   16 of   25
        8'h0C:   begin nsum = 15'h7FE0; nsh = 4'd7; end      //   32 of   50
        8'h0D:   begin nsum = 15'h7FC0; nsh = 4'd6; end      //   64 of  100
        8'h0E:   begin nsum = 15'h7F80; nsh = 4'd5; end      //  128 of  250
        8'h0F:   begin nsum = 15'h7F00; nsh = 4'd4; end      //  256 of  500
        8'h11:   begin nsum = 15'h7800; nsh = 4'd1; end      // 2048 of 2500
        8'h12, 8'h13, 8'h14:
                 begin nsum = 15'h7000; nsh = 4'd0; end      // 4096 of 5000 .. 25000
        default: begin nsum = 15'h7E00; nsh = 4'd3; end      //  512 of 1000
    endcase
    wire        summing = ~|(div & nsum);
    wire [11:0] hyst = av ? {7'd0, eg2[7:4], 1'b0} : {4'd0, eg2[7:4], 4'd0};

    // M68 trigger position
    reg         pt1, pt2, pt3;
    initial begin pt1 = 1'b0; pt2 = 1'b0; pt3 = 1'b0; end
    wire [15:0] nn      = raw ? 16'd512 : {npost, 1'b0};
    wire [9:0]  prelast = (|nn[15:10]) ? 10'd0 : ~nn[9:0];    // 1023 - N, not below 0
    wire [15:0] postn   = post + 16'd1;
    wire [15:0] ne      = (asked && (|nn[15:10])) ? 16'd1024 : nn;
    wire        last    = we && hit && postn == ne;           // writing the record's last sample
    wire        trig    = raw || (pk ? (fl && !waddr[0]) : fire);

    always @(posedge osc) begin
        pt1  <= pos_tog; pt2 <= pt1; pt3 <= pt2;
        tb1  <= reg01;  tb2  <= tb1;              // quasi-static; 2-flop sync
        lv1  <= {reg08, reg08f};  lv2  <= lv1;
        tog1 <= rd_tog; tog2 <= tog1; tog3 <= tog2;
        rq1  <= rq_tog; rq2  <= rq1;  rq3  <= rq2;
        if (rq3 != rq2) rqp <= 1'b1;
        he1  <= holden; he2  <= he1;
        eg1  <= reg09;  eg2  <= eg1;
        src1 <= src;    src2 <= src1;
        fm1  <= reg0a;  fm2  <= fm1;
        lo   <= (lv2 > hyst) ? lv2 - hyst : 12'h010;
        hi   <= (lv2 > 12'hFF0 - hyst) ? 12'hFF0 : lv2 + hyst;
        // osc/4 (a diagnostic ADC clock) halves the samples per interval: no averaging
        av   <= fm2[2] && !fm2[0] && !raw && m2[2:0] != 3'd1 && avok;
        if (lv1 != lv2 || src1 != src2) lv_tog <= ~lv_tog;        // M72: restarts the fast fill
        we   <= 1'b0;
        if (!s_en) begin
            ahi1 <= ahi1 + {11'd0, acy1}; acy1 <= 1'b0;
            ahi2 <= ahi2 + {11'd0, acy2}; acy2 <= 1'b0;
        end
        if (((re || re2) && !(waterfall && re)) || tog3 != tog2 || fm1[0] != fm2[0] || fm1[2] != fm2[2] || tb1 != tb2 || pt3 != pt2) begin  // pair read: hold, then refill
            fl <= 1'b0; pfirst <= 1'b1;
            alo1 <= 8'd0; ahi1 <= 12'd0; acy1 <= 1'b0; shl <= nsh;
            alo2 <= 8'd0; ahi2 <= 12'd0; acy2 <= 1'b0;
            holding <= he2 && !raw;
            full_r <= 1'b0; div <= 15'd0; ack_tog <= tog2;
            if (raw) waddr <= 10'd0;              // M65: ring continues (stock); raw stays linear
            pre <= 10'd0; post <= 16'd0; armed <= 1'b0; hit <= 1'b0;
            rqp <= 1'b0; asked <= 1'b0;
            qlo <= 1'b0; qhi <= 1'b0; pv <= 1'b0;
            seen1 <= 8'h00; seen0 <= 8'h00; fills <= fills + 8'd1;
            seen1b <= 8'h00; seen0b <= 8'h00;
        end else if (holding) begin               // M65d: buffer frozen, nothing armed
            // Pre/post counters are otherwise idle during the hold.
            pre <= pre + 1'b1;
            if (&pre) post <= postn;
            if ({post,pre} == HOLD - 1 || raw || !he2) begin
                pre <= 0; post <= 0; holding <= 1'b0;
            end
        end else begin
            if (s_en) begin seen1 <= seen1 | adc_d; seen0 <= seen0 | ~adc_d;
                            seen1b <= seen1b | adc2; seen0b <= seen0b | ~adc2; end
            if (te) begin
                prev1 <= ts; pv <= 1'b1;
                if (pk && armed && fire) fl <= 1'b1;
                // qualified = seen beyond the hysteresis band since the last crossing
                if (!lt) qlo <= 1'b0; else if (ts < lo)  qlo <= 1'b1;
                if (lt)  qhi <= 1'b0; else if (ts >= hi) qhi <= 1'b1;
            end
            if (we && !waterfall) begin
                waddr <= waddr + 10'd1;
                if (!armed) begin
                    pre <= pre + 10'd1;
                    if (pre == prelast) armed <= 1'b1;        // enough fresh pre-trigger samples
                end else if (!hit) begin
                    if (trig || (rqp && !(pk && waddr[0]))) begin hit <= 1'b1; asked <= !trig; post <= 16'd1; end
                end else begin
                    post <= postn;
                    if (last) full_r <= 1'b1;                 // trigger + N-1 more
                end
            end
            if (lv1 != lv2 || src1 != src2) begin     // history is for the old setting
                qlo <= 1'b0; qhi <= 1'b0; pv <= 1'b0; fl <= 1'b0;
            end
            if (s_en) begin
                mn1 <= mn1n; mx1 <= mx1n; mn2 <= mn2n; mx2 <= mx2n; pfirst <= 1'b0;
            end
            if (s_en && !full_r && !last) begin
                if (summing) begin
                    {acy1, alo1} <= {1'b0, alo1} + {1'b0, d2_r};
                    {acy2, alo2} <= {1'b0, alo2} + {1'b0, d_r};
                end else if (shl != 4'd0) begin
                    {ahi1, alo1} <= {ahi1[10:0], alo1, 1'b0};
                    {ahi2, alo2} <= {ahi2[10:0], alo2, 1'b0};
                    shl <= shl - 4'd1;
                end
                if (div >= dlast) begin
                    alo1 <= 8'd0; ahi1 <= 12'd0; acy1 <= 1'b0; shl <= nsh;
                    alo2 <= 8'd0; ahi2 <= 12'd0; acy2 <= 1'b0;
                    wfr  <= av ? {ahi1[3:0], alo1[7:4]} : 8'd0;
                    wfr2 <= av ? {ahi2[3:0], alo2[7:4]} : 8'd0;
                    // M64i: CH1 is the RIGHT bus (IOR1A-clocked), CH2 the left
                    div <= 15'd0; we <= 1'b1; wdata <= adc2;
                    wdata2 <= raw ? {adc_q, ph, m2[2:0], 2'b00} : adc_d;
                    if (pk && !waddr[0]) begin       // window ends: min now, max next
                        wdata <= mn1n; wdata2 <= mn2n; hx1 <= mx1n; hx2 <= mx2n;
                        pfirst <= 1'b1;
                    end else if (pk) begin
                        wdata <= hx1; wdata2 <= hx2;
                    end else if (av) begin
                        wdata <= ahi1[11:4]; wdata2 <= ahi2[11:4];
                    end
                end else
                    div <= div + 15'd1;
            end
        end
    end
    // CH1 uses IOR1B for bit 7 (see adc2 above). Average D
    // readings per output. A restoring divide uses eight spare osc
    // ticks instead of a large combinational divider on this small part.
    reg [5:0] phase50 = 0;
    reg [13:0] sum50 = 25, quotient = 0;
    reg [3:0] steps = 0;
    reg [8:0] column = 0;
    reg skip = 0;
`ifdef STREAM_BITMAP
    // Keep the ADC pins off the adder carry path. Accumulate the registered
    // CH1 sample one oscillator tick later, with its own matching enable.
    // The first average must not include a stale sample from before START.
    reg adc_valid = 0;
    always @(posedge osc) adc_valid <= re2 && s_en;
    wire [13:0] total50 = sum50 + d2_r;
`else
    // Only the dedicated USB image needs the variable divider.
    // Instrument 30 01 is the post-RAM-test refill: keep the last
    // raw code in each group. Scope averaging uses the other engine.
    wire [13:0] total50 = {6'b0,adc2};
`endif
    wire [6:0] trial = quotient[13:7];
    wire [6:0] diff50 = trial - {1'b0,divisor}; // negative iff MSB set (trial < 2*D)
    wire busy = published[wr_bank] != rs2[wr_bank];
    wire discard = column == 0 ? busy : skip;
    // d2_r and d_r are the registered CH1/CH2 values before the 50-sample
    // audio averager. Never subtract unsigned codes at 8 bits: negative
    // differences would wrap into the dominant range. The selected threshold
    // depends on the previous level, giving hysteresis on noisy edges.
    // Samples arrive at least 4 osc ticks apart. Write each literal
    // immediately and the bitmap byte one tick later. Only publish on
    // the following tick so the last byte is stable before the CDC toggle.
    reg [8:0] literals = 0;
    reg [7:0] prev_sample = 0, bitmap = 0;
    reg [6:0] mask_addr = 0;
    reg mask_last = 0;
    reg mask_wr = 0, commit = 0;
    reg [BANK_BITS-1:0] mask_bank = 0;
    wire [7:0] sense = can_src[1] ? d_r : d2_r;
    wire [8:0] delta = {1'b0,sense} - {1'b0,can_src[0] ? d_r : 8'd0};
    reg above = 0;
    wire high_now = !delta[8] && delta[7:0] >= (above ? can_low : can_high);
    wire rail = (&sense || ~|sense) || (can_src[0] && (&d_r || ~|d_r));
    reg [2:0] bitpos = 0;
    reg [7:0] pack8 = 0;
    reg clip_seen = 0;
    // Mode bits are stable before the double synchronized enable arrives.
    // Commit the octet on the intervening osc tick after its last bit.
    reg pack_valid = 0;
    wire put_byte = waterfall ? we : can_sel ? (!s_en && bitpos == 0 && pack_valid) : steps == 1;
    wire push = re2 && put_byte && !discard;
    wire [7:0] pattern_code = repeat_test ? {2'b0,column[8:3]} : column[7:0] ^ {7'd0,column[8]};
    wire [7:0] triangle_code = {block_no[2],column[4:0] ^ {5{column[5]}},block_no[1:0]};
    wire [7:0] sample8 = can_sel ? pack8 : test_src ?
                          (triangle ? triangle_code : pattern_code ^ block_no[7:0]) : quotient[7:0];

    // Estimate costs from a prefix of each bank and choose a predictor for
    // the next bank. Each bank starts with an absolute literal. Guessing
    // wrong affects only length, never reconstruction or the raw fallback.
    reg [1:0] coding = 0; // 0 repeat bitmap, 1 first difference, 2 second, 3 exact slope
    reg [7:0] prev_step = 0;
    reg [7:0] cost_repeat = 0, cost_step = 0, cost_curve = 0, cost_exact = 0;
    wire [7:0] step = sample8-prev_sample;
    wire [7:0] curve = step-prev_step;
    wire small_step = step==0 || step==1 || step==255;
    wire small_curve = curve==0 || curve==1 || curve==255;
    wire [7:0] residue = coding[1] ? curve : step;
    wire packed2 = ^coding;
    wire literal = column==0 || (packed2 ? !(coding[1] ? small_curve : small_step) : residue!=0);
    wire [1:0] symbol = literal ? 3 : residue==0 ? 0 : residue[7] ? 2 : 1;
    wire [8:0] capacity = packed2 ? 384 : 448;
    wire [8:0] nlit = literals + (literal && literals < capacity);
    wire [9:0] coded_size = {1'b0,nlit} + (packed2 ? 10'd128 : 10'd64);
    wire best_one = cost_exact < cost_repeat;
    wire best_two = cost_curve < cost_step;
    wire [1:0] choice = (best_one ? cost_exact : cost_repeat) <= (best_two ? cost_curve : cost_step) ?
                        (best_one ? 3 : 0) : (best_two ? 2 : 1);
    always @(posedge osc) begin
        if (!re2) coding <= triangle ? 3 : 0;
        else if (push && adaptive) begin
            if (column==0) begin
                // The 128-byte symbol plane costs 16 extra bytes per 128 samples.
                cost_repeat <= 0; cost_exact <= 0; cost_step <= 16; cost_curve <= 16;
            end else if (column<128) begin
                cost_repeat <= cost_repeat + (step!=0);
                cost_step <= cost_step + !small_step;
                cost_curve <= cost_curve + !small_curve;
                cost_exact <= cost_exact + (curve!=0);
            end
            if (&column) coding <= choice;
        end
    end
    // With only 2*D ticks per average, D=2,4 use a shift and D=3
    // consumes two bits per tick. The remainder is at most 2, making
    // the next trial at most 11. Append two quotient bits each time.
    wire by3 = BITMAP_SUPPORTED && divisor==3;
    wire by4 = BITMAP_SUPPORTED && divisor==4, by2 = BITMAP_SUPPORTED && divisor==2;
    wire [3:0] trial3 = quotient[9:6];
    wire [1:0] digit3 = trial3>=9 ? 3 : trial3>=6 ? 2 : trial3>=3 ? 1 : 0;
    wire [1:0] rem3 = trial3[1:0] + digit3; // subtract 3*digit modulo 4
    wire group_end = phase50 == 1;
    always @(posedge osc) begin
        re <= stream; re2 <= re; test_src <= pattern;
        rs1 <= released; rs2 <= rs1;
        if (!re2) begin
            phase50 <= divisor; sum50 <= divisor[5:1];
            mask_wr <= 0; commit <= 0; literals <= 0; steps <= 0;
            bitpos <= 0; above <= 0; pack_valid <= 0; clip_seen <= 0;
            column <= 0; wr_bank <= 0; published <= 0; block_no <= 0;
        end else begin
`ifdef STREAM_BITMAP
            if (adc_valid) begin
`else
            if (s_en) begin
`endif
                phase50 <= group_end ? divisor : phase50 - 1'b1;
                sum50 <= group_end ? {9'd0,divisor[5:1]} : total50;
                if (group_end) begin
                    quotient <= by2 ? total50>>1 : by4 ? total50>>2 : total50;
                    steps <= !BITMAP_SUPPORTED || by2 || by4 ? 1 : by3 ? 5 : 9;
                end
            end
            if (steps != 0) steps <= steps - 1'b1;
            if (BITMAP_SUPPORTED && steps > 1)
                quotient <= by3 ? {4'd0,rem3,quotient[5:0],digit3} :
                            {diff50[6] ? trial[5:0] : diff50[5:0], quotient[6:0], !diff50[6]};
            if (s_en && can_sel) begin
                above <= high_now;
                pack8 <= {pack8[6:0],!(high_now ^ can_src[2])};
                clip_seen <= clip_seen | rail;
                bitpos <= bitpos + 1'b1;
                pack_valid <= 1;
            end
            mask_wr <= push && codec && (packed2 ? &column[1:0] : &column[2:0]);
            mask_last <= &column;
            commit <= mask_wr && mask_last;
            if (commit) published[mask_bank] <= ~published[mask_bank];
            if (push && codec) begin
                mask_addr <= packed2 ? column[8:2] : {1'b0,column[8:3]};
                mask_bank <= wr_bank;
                bitmap <= packed2 ? {symbol,bitmap[7:2]} : {!literal,bitmap[7:1]};
                prev_step <= column==0 ? 0 : step;
                prev_sample <= sample8;
                literals <= &column ? 0 : nlit;
                if (&column) begin
                    sizes[wr_bank] <= coded_size;
`ifdef STREAM_BITMAP
                    encodings[wr_bank] <= coded_size[9] ? 0 : coding;
`endif
                end
            end
            if (put_byte) begin
                if (column == 0) skip <= busy;
                column <= column + (waterfall ? 9'd2 : 9'd1);
                if (&column[8:1] && (column[0] || waterfall)) begin
                    clip_seen <= 0;
                    block_no <= block_no + 1'b1;
                    if (!discard) begin
                        tags[wr_bank] <= block_no;
                        clipped[wr_bank] <= clip_seen;
                        if (!codec) published[wr_bank] <= ~published[wr_bank];
                        wr_bank <= wr_bank + 1'b1;
                    end
                end
            end
        end
    end
`ifdef STREAM_BITMAP
    wire lit_wr = push && codec && literal && literals < capacity;
    wire [8:0] lit_addr = literals + (packed2 ? 9'd128 : 9'd64);
    wire [BANK_BITS+8:0] enc_addr = mask_wr ? {mask_bank,2'b0,mask_addr} :
                                     {wr_bank,lit_addr};
    always @(posedge osc) if (push) mem[{wr_bank,column}] <= sample8;
    always @(posedge osc) if (mask_wr || lit_wr)
        mem2[enc_addr] <= mask_wr ? bitmap : sample8;
`else
    always @(posedge osc) if (re2 ? push : we)
        mem[re2 ? {wr_bank,column} : waddr] <= waterfall ? {wdata,wdata2} :
            re2 ? {sample8,8'b0} : {wdata,wfr};
    // Reuse CH2 RAM only while CH1 owns both capture ports. When
    // 64 + literals >= 512 the raw bank wins and no literal wraps.
    wire lit_wr = push && codec && literal && literals < 448;
    wire [9:0] enc_addr = mask_wr ? {mask_bank,2'b0,mask_addr} :
                                     {wr_bank,literals+9'd64};
    always @(posedge osc) if (re2 ? (mask_wr || lit_wr) : we)
        mem2[re2 ? enc_addr : waddr] <= re2 ? {mask_wr ? bitmap : sample8,8'b0} : {wdata2,wfr2};
`endif
    assign full = fast ? f_full : full_r;

    fastcap u_fast (
        .clk(clkoutd), .run(fast), .code(reg01[3:0]), .nn({npost, 1'b0}), .edge_sel(reg09[1:0]),
        .src(src), .lvl(lv2), .lo(lo), .hi(hi), .chg(lv_tog), .pos(pos_tog), .rd(rd_tog), .rq(rq_tog),
        .adc1(adc2), .adc2(adc_d), .neg(reg0f),
`ifndef STREAM_BITMAP
        .fc_gate(win[0]), .fc_total(fc_total), .fc_stamp(fc_stamp),
`endif
        .full(f_full), .hit(f_hit), .armed(f_armed), .asked(f_asked), .waddr(f_waddr),
        .rclk(sclk), .raddr(raddr), .q1(f_rd1), .q2(f_rd2));

    // ======================= PLL + frequency counters =======================
    // Stock's rPLL. The parameters below only satisfy yosys' generic rPLL
    // model; build.sh replaces the whole configuration with the 39 fields
    // decoded from stock's tile (RAW_* injection, gowin_pack M41 path). The
    // dynamic-adjust ports stay unconnected (M42: tying them collides with the
    // arch's default rail arcs).
    rPLL #(
        .FCLKIN("25.0"), .IDIV_SEL(0), .FBDIV_SEL(1), .ODIV_SEL(8)
    ) u_pll (
        .CLKIN(osc), .CLKFB(1'b0), .RESET(1'b0), .RESET_P(1'b0),
        .FBDSEL(), .IDSEL(), .ODSEL(), .PSDA(), .DUTYDA(), .FDLY(),
        .CLKOUT(clkout), .CLKOUTP(clkoutp), .CLKOUTD(clkoutd),
        .CLKOUTD3(clkoutd3), .LOCK(lock)
    );

    // Expose the running window itself instead of counting a
    // synchronous divide of the same oscillator against itself.
    always @(posedge osc) begin
        wcnt <= wcnt + 1'b1;
        if (&wcnt) win <= win + 1'b1;
    end
    reg [1:0] lk = 0;
    initial begin lock_s = 0; lock_lost = 0; end
    always @(posedge osc) begin
        lk <= {lk[0], lock};
        lock_s <= lk[1];
        if (lock_s && !lk[1]) lock_lost <= 1'b1;
    end
endmodule

// M72: the fast recorder. Every clock takes one reading of both buses; one in
// 1, 2, 5 or 25 is kept. The trigger compares a kept sample three samples after
// it was taken, so the counters below start three early. Ring buffer, record
// format and handover are the slow engine's, which also acknowledges the
// handover for both: it restarts on every one, and later than this does.
module fastcap (
    input  wire        clk, run,
    input  wire [3:0]  code,
    input  wire [15:0] nn,                        // samples from the trigger to the end
    input  wire [1:0]  edge_sel,
    input  wire        src,
    input  wire [11:0] lvl, lo, hi,               // 8.4, from the osc domain, quasi-static
    input  wire        chg, pos, rd,              // toggles: each restarts the fill
    input  wire        rq,                        // M74, toggle: no trigger came, fire
    input  wire [7:0]  adc1, adc2,
    input  wire [1:0]  neg,
`ifndef STREAM_BITMAP
    input wire fc_gate,
    output wire [23:0] fc_total,
    output wire [7:0] fc_stamp,
`endif
    output reg         full, hit, armed,
    output reg         asked,                     // it was the request that fired
    output reg  [9:0]  waddr,
    input  wire        rclk,
    input  wire [9:0]  raddr,
    output reg  [7:0]  q1, q2
);
    // Both clock edges of both buses; `neg` picks the one in the middle of the
    // converter's valid window, which only the bench can tell.
    wire [7:0] p1, p2, n1, n2;
    reg [7:0] p1r, p2r, a1, a2;
    reg [1:0] ng1, ng2;
    // The first registers sit in the tile beside their pads: placed freely they
    // ended up 3 to 19 tiles away, so one bus's bits arrived ns apart, of 8.
    pad2 #("X18Y1",  0) u_a7 (.clk(clk), .d(adc1[7]), .p(p1[7]), .n(n1[7]));
    pad2 #("X18Y2",  0) u_a6 (.clk(clk), .d(adc1[6]), .p(p1[6]), .n(n1[6]));
    pad2 #("X18Y2",  1) u_a5 (.clk(clk), .d(adc1[5]), .p(p1[5]), .n(n1[5]));
    pad2 #("X18Y4",  0) u_a4 (.clk(clk), .d(adc1[4]), .p(p1[4]), .n(n1[4]));
    pad2 #("X18Y4",  1) u_a3 (.clk(clk), .d(adc1[3]), .p(p1[3]), .n(n1[3]));
    pad2 #("X18Y10", 0) u_a2 (.clk(clk), .d(adc1[2]), .p(p1[2]), .n(n1[2]));
    pad2 #("X18Y10", 1) u_a1 (.clk(clk), .d(adc1[1]), .p(p1[1]), .n(n1[1]));
    pad2 #("X18Y12", 0) u_a0 (.clk(clk), .d(adc1[0]), .p(p1[0]), .n(n1[0]));
    pad2 #("X1Y5",   0) u_b7 (.clk(clk), .d(adc2[7]), .p(p2[7]), .n(n2[7]));
    pad2 #("X1Y5",   1) u_b6 (.clk(clk), .d(adc2[6]), .p(p2[6]), .n(n2[6]));
    pad2 #("X1Y10",  0) u_b5 (.clk(clk), .d(adc2[5]), .p(p2[5]), .n(n2[5]));
    pad2 #("X1Y10",  1) u_b4 (.clk(clk), .d(adc2[4]), .p(p2[4]), .n(n2[4]));
    pad2 #("X1Y14",  0) u_b3 (.clk(clk), .d(adc2[3]), .p(p2[3]), .n(n2[3]));
    pad2 #("X1Y14",  1) u_b2 (.clk(clk), .d(adc2[2]), .p(p2[2]), .n(n2[2]));
    pad2 #("X1Y16",  0) u_b1 (.clk(clk), .d(adc2[1]), .p(p2[1]), .n(n2[1]));
    pad2 #("X1Y16",  1) u_b0 (.clk(clk), .d(adc2[0]), .p(p2[0]), .n(n2[0]));
    always @(posedge clk) begin
        p1r <= p1; p2r <= p2;
        ng1 <= neg; ng2 <= ng1;
        a1 <= ng2[0] ? n1 : p1r; a2 <= ng2[1] ? n2 : p2r;
    end

    // Settings. Everything that changes a record also restarts the fill, so a
    // half-arrived value never survives into one.
    reg  [3:0]  c1, c2;
    reg  [2:0]  t1, t2, t3;
    reg         r1, r2, restart, s1, s2;
    reg  [1:0]  e1, e2;
    reg         er, ef, eb;                       // rising, falling, either
    reg  [4:0]  dl;
    reg  [15:0] n_1, rem0;                        // N - 7: samples still to write at the hit, less one
    reg         bor;
    reg  [7:0]  pre0;                             // (1028 - N) / 8
    wire [10:0] pre_w = 11'd1028 - {1'b0, n_1[9:0]};
    initial begin c1 = 0; c2 = 0; t1 = 0; t2 = 0; t3 = 0; r1 = 0; r2 = 0; restart = 1; end
    always @(posedge clk) begin
        c1 <= code; c2 <= c1; t1 <= {chg, pos, rd}; t2 <= t1; t3 <= t2; r1 <= run; r2 <= r1;
        s1 <= src; s2 <= s1; e1 <= edge_sel; e2 <= e1; n_1 <= nn;
        er <= e2 == 2'd1; ef <= e2 == 2'd2; eb <= !(e2[1] ^ e2[0]);
        restart <= !r2 || t2 != t3 || c1 != c2;
        dl <= c2[3] ? 5'd24 : c2[2:0] == 3'd6 ? 5'd4 : c2[2:0] == 3'd5 ? 5'd1 : 5'd0;
        {bor, rem0[7:0]} <= {1'b0, n_1[7:0]} - 9'd7;
        rem0[15:8] <= n_1[15:8] - {7'd0, bor};
        pre0 <= (n_1[15:10] != 6'd0) ? 8'd0 : pre_w[10:3];
    end

    reg  [4:0]  d;
    reg  [5:0]  settle;                           // the converters have just changed clock
    reg         go, d0, ep, en;                   // en: this clock's reading is kept
    always @(posedge clk) begin
        d <= d0 ? dl : d - 5'd1; d0 <= d0 ? dl == 5'd0 : d == 5'd1;
        ep <= d0; en <= ep;
        if (restart) begin settle <= 6'd0; go <= 1'b0; end
        else begin settle <= settle + {5'd0, !settle[5]}; go <= settle[5]; end
    end

`ifndef STREAM_BITMAP
    ch1_counter counter(.clk(clk), .run(r2), .window(fc_gate), .sample(a1), .level(lvl[11:4]),
                        .total(fc_total), .stamp(fc_stamp));
`endif
    // Sample k enters x on step k and is written on step k + 1. It is compared
    // on steps k + 2 to k + 4, fr says it fired on k + 5, hit follows on k + 6.
    reg  [7:0]  x1, x2, t;
    wire        lt, below, nabove;
    reg         ltp, pv, qlo, qhi, fr;
    reg  [3:0]  vld;                              // lt, below, nabove are of this fill
    reg         st, wc;                           // a step of the record, see the counters
    always @(posedge clk) if (en) begin x1 <= a1; x2 <= a2; t <= s2 ? x2 : x1; end
    lt3 u_lt (.clk(clk), .en(en), .t(t), .lvl(lvl), .q(lt));
    lt3 u_lo (.clk(clk), .en(en), .t(t), .lvl(lo),  .q(below));
    lt3 u_hi (.clk(clk), .en(en), .t(t), .lvl(hi),  .q(nabove));
    always @(posedge clk)
        if (restart) begin pv <= 1'b0; qlo <= 1'b0; qhi <= 1'b0; vld <= 4'd0; fr <= 1'b0; end
        else if (st) begin
            vld <= {vld[2:0], 1'b1};
            fr  <= vld[3] && ((er && qlo && !lt) || (ef && qhi && lt) || (eb && pv && ltp != lt));
            if (vld[3]) begin
                ltp <= lt; pv <= 1'b1;
                qlo <= lt && (below || qlo); qhi <= !lt && (!nabove || qhi);
            end
        end

    // Counters: the low 3 bits on every step; the rest every 8th, on a flag
    // registered a step ahead, so it has 8 steps to settle. The wait before
    // arming is rounded up to 8: a longer fill does no harm, a shorter one
    // leaves the end of the previous record in this one.
    reg  [2:0]  q;                                // M74: the request, then waiting
    reg         qp;
    initial begin q = 3'd0; qp = 1'b0; asked = 1'b0; end
    always @(posedge clk) begin
        q <= {q[1:0], rq};
        qp <= !restart && (qp || q[2] != q[1]);
    end
    reg  [2:0]  wl, pl, rl;
    reg  [6:0]  wh;
    reg  [7:0]  pre;
    reg  [12:0] rh;
    // Register the borrow with rhz. The counter changes at most once in
    // eight record steps, and the arm + hit pipeline guarantees a settling
    // clock after loading rem0. Splitting the decrement shortens the fast
    // critical path without changing trigger position or counter width.
    reg rh_borrow = 0;
    reg         pc, pz, rz, rhz;                  // pl == 7, pre == 0, rl == 0, rh == 0
    // st: a step of the record, en of a fill that is not full. wc: st, and
    // wl == 7. Both are registers: a counter enabled by logic on this clock
    // took extra steps on the chip (2026-12-18).
    wire        last = st && hit && rz && rhz;
    wire        stn  = ep && go && !full && !last;
    always @* waddr = {wh, wl};
    initial begin d = 0; settle = 0; go = 0; en = 0; full = 0; hit = 0; armed = 0; wl = 0; wh = 0; wc = 0;
                  d0 = 0; ep = 0; st = 0;
                  pv = 0; qlo = 0; qhi = 0; fr = 0; vld = 0; pl = 0; pc = 0; pre = 0; pz = 0;
                  rl = 0; rh = 0; rz = 0; rhz = 0; end
    always @(posedge clk) begin
        pz <= pre == 8'd0; rhz <= rh == 13'd0;
        rh_borrow <= rh[7:0] == 0;
        st <= stn; wc <= stn && (st ? wl == 3'd6 : wl == 3'd7);
        if (st) wl <= wl + 3'd1;
        if (wc) wh <= wh + 7'd1;
        if (restart) begin
            full <= 1'b0; hit <= 1'b0; armed <= 1'b0; asked <= 1'b0;
        end else if (!go) begin
            pl <= 3'd0; pc <= 1'b0; pre <= pre0;
            rl <= rem0[2:0]; rz <= rem0[2:0] == 3'd0; rh <= rem0[15:3];
        end else if (st) begin
            pl <= pl + 3'd1; pc <= pl == 3'd6;
            if (pc) begin if (pz) armed <= 1'b1; else pre <= pre - 8'd1; end
            if ((fr || qp) && armed) hit <= 1'b1;
            if (!fr && qp && armed && !hit) asked <= 1'b1;
            if (hit) begin
                rl <= rl - 3'd1; rz <= rl == 3'd1;
                if (rz) begin
                    rh[7:0] <= rh[7:0] - 8'd1;
                    if (rh_borrow) rh[12:8] <= rh[12:8] - 5'd1;
                end
            end
            if (last) full <= 1'b1;
        end
    end

    reg [7:0] m1 [0:1023];
    reg [7:0] m2 [0:1023];
    always @(posedge clk) if (st) m1[waddr] <= x1;
    always @(posedge clk) if (st) m2[waddr] <= x2;
    always @(posedge rclk) q1 <= m1[raddr];
    always @(posedge rclk) q2 <= m2[raddr];
endmodule

// One data pin, taken on both clock edges by registers at a fixed place:
// DFF0/1 of the tile on the rising edge, DFF2/3 on the falling one.
// M72: q = t < lvl (8.4) three steps later, one LUT per step. lvl only moves
// together with a restart of the fill.
module lt3 (input wire clk, en, input wire [7:0] t, input wire [11:0] lvl, output reg q);
    reg  [11:0] l;
    reg  [8:0]  c;                                // lvl rounded up
    reg         cy;
    reg  [3:0]  a, e;
    reg         h, eh, w;
    integer i;
    always @(posedge clk) begin
        l <= lvl;
        {cy, c[3:0]} <= {1'b0, l[7:4]} + {4'd0, |l[3:0]};
        c[8:4] <= {1'b0, l[11:8]} + {4'd0, cy};
        if (en) begin
            for (i = 0; i < 4; i = i + 1) begin
                a[i] <= t[2*i +: 2] < c[2*i +: 2]; e[i] <= t[2*i +: 2] == c[2*i +: 2];
            end
            h <= a[3] || (e[3] && a[2]); eh <= e[3] && e[2]; w <= a[1] || (e[1] && a[0]);
            q <= c[8] || h || (eh && w);
        end
    end
endmodule

module pad2 #(parameter TILE = "X1Y5", parameter IDX = 0) (
    input wire clk, d, output wire p, n           // n: the falling-edge reading, moved to the rising edge
);
`ifdef SIM_BEHAV
    reg pq = 1'b0, nq = 1'b0, nr = 1'b0;
    always @(posedge clk) pq <= d;
    always @(negedge clk) nq <= d;
    always @(posedge clk) nr <= nq;
    assign p = pq; assign n = nr;
`else
    wire nq;                                      // half a clock to get out: next register in the same tile
    generate if (IDX == 0) begin : g0
        (* keep, BEL = {TILE, "/DFF0"} *) DFF  u_p (.D(d), .CLK(clk), .Q(p));
        (* keep, BEL = {TILE, "/DFF2"} *) DFFN u_n (.D(d), .CLK(clk), .Q(nq));
        (* keep, BEL = {TILE, "/DFF4"} *) DFF  u_r (.D(nq), .CLK(clk), .Q(n));
    end else begin : g1
        (* keep, BEL = {TILE, "/DFF1"} *) DFF  u_p (.D(d), .CLK(clk), .Q(p));
        (* keep, BEL = {TILE, "/DFF3"} *) DFFN u_n (.D(d), .CLK(clk), .Q(nq));
        (* keep, BEL = {TILE, "/DFF5"} *) DFF  u_r (.D(nq), .CLK(clk), .Q(n));
    end endgenerate
`endif
endmodule

// 10-stage ripple divider: works at any input rate a single flop can toggle
// at, because each later stage only sees the previous stage's output.
module rdiv1024 (input wire clk, output wire msb);
    reg [9:0] q;
    initial q = 10'd0;
    always @(posedge clk) q[0] <= ~q[0];
    genvar i;
    generate for (i = 1; i < 10; i = i + 1) begin : g
        always @(negedge q[i-1]) q[i] <= ~q[i];
    end endgenerate
    assign msb = q[9];
endmodule
`default_nettype wire

// PC0 is level-latched because SCLK can stop indefinitely between frames.
// Wait for the opposite side after arm even if the input is already high.
module gen_edge(input wire clk,input wire [2:0] cmd,input wire [7:0] sample,
                input wire [7:0] low,high,input wire falling,
                output reg hit=0,output reg missed=0);
    reg ready=0, ack=0;
    always @(posedge clk) begin
        ack <= cmd[2];
        if (cmd[1:0]!=3) begin
            ready <= 0;
            hit <= 0;
            missed <= 0;
        end else begin
            if (ack!=cmd[2]) hit <= 0;
            if (falling ? sample>=high : sample<=low) ready <= 1;
            if (ready && (falling ? sample<=low : sample>=high)) begin
                ready <= 0;
                if (hit) missed <= 1;
                else hit <= 1;
            end
        end
    end
endmodule

// Count rising crossings on ADC1 independently of capture handovers.
// The 125 MHz PLL never stops. Only report complete gates with the fast
// ADC clock active and the trigger level stable. A 4-code dead band
// suppresses chatter. Firmware differences adjacent cumulative totals.
module ch1_counter (
    input wire clk, run, window,
    input wire [7:0] sample, level,
    output reg [23:0] total = 0,
    output reg [7:0] stamp = 0
);
    reg [5:0] ref2=0, prev=0;
    reg above=0, below=0, armed=0, pulse=0;
    always @(posedge clk) begin
        ref2 <= level[7:2]; prev <= ref2;
        above <= sample[7:2] > ref2; below <= sample[7:2] < ref2;
        if (below) armed <= 1;
        if (above) armed <= 0;
        pulse <= above && armed;
    end

    // Pipeline each carry. Capture the next byte one cycle later.
    // Complete all bytes within 16 ns, well inside one SPI byte.
    reg [2:0] sync=0;
    wire gate=sync[2]!=sync[1];
    reg [7:0] a=0,b=0,c=0;
    reg ab=0,bc=0;
    reg [1:0] delayed=0;

    always @(posedge clk) begin
        if (pulse) a <= a+1'b1;
        if (ab) b <= b+1'b1;
        if (bc) c <= c+1'b1;
        ab <= pulse && &a; bc <= ab && &b;
        delayed <= {delayed[0],gate};
        if (gate) total[7:0] <= a;
        if (delayed[0]) total[15:8] <= b;
        if (delayed[1]) total[23:16] <= c;
    end

    // Use both transitions of the existing 2^20-tick oscillator window.
    reg clean=0;
    always @(posedge clk) begin
        sync <= {sync[1:0],window};
        if (gate) begin
            stamp <= {clean && run,stamp[6:0]+1'b1};
            clean <= 1;
        end
        if (!run || prev!=ref2) clean <= 0;
    end
endmodule
