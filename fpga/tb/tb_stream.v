// Test the wire, including chip-select loss and SCLK stopping between blocks.
`timescale 1ns/1ps
module tb_stream;
    reg sclk=1, si=1, csn=1, osc=0;
    wire so, ready_n, adc_clk, ch1clk;
    reg [7:0] level=8'd205;
    cap3_top dut(.sclk(sclk),.si(si),.csn(csn),.so(so),.drdy_n(ready_n),
        .osc(osc),.adc_clk(adc_clk),.adc_d(8'h11),.adc2_d({1'b1,level[6:0]}),
        .ior1a(ch1clk),.ior1b(level[7]),.iob7b(1'b0));
    always #20 osc=~osc;
    reg [7:0] rx[0:1026];
    reg alternate=0;
`ifdef STREAM_BITMAP
    localparam TEST_DIV=50, MAX_DIV=50;
`else
    localparam TEST_DIV=12, MAX_DIV=12;
`endif
    always @(negedge osc) if (alternate && dut.s_en) level <= ~level;
    task frame(input [7:0] op,input [7:0] arg,input integer len);
        integer i,b; reg [7:0] tx;
        begin
            #120 csn=0;
            for (i=0;i<len;i=i+1) begin
                tx=i==0 ? op : arg;
                for (b=7;b>=0;b=b-1) begin
                    #8 sclk=0; si=tx[b];
                    #8 rx[i][b]=so; sclk=1;
                end
            end
            #9 csn=1; #300;
        end
    endtask
    task readbank(input integer idx,input integer ramp);
        integer i; reg [7:0] expected;
        begin
            wait(!ready_n); frame('h31,0,520);
            if ({rx[1],rx[2],rx[3],rx[5],rx[4]} !== {24'hC331D3,idx[15:0]})
                $fatal(1,"bad header %x %x %x %x %x",rx[1],rx[2],rx[3],rx[5],rx[4]);
            for(i=0;i<512;i=i+1) begin
                expected=alternate ? 8'd128 : ramp ? (i ^ idx ^ (i>>8)) : level;
                if(rx[8+i]!==expected) $fatal(1,"block %d sample %d got %d expected %d",idx,i,rx[8+i],expected);
            end
        end
    endtask
`ifdef STREAM_BITMAP
    // Change the ADC after a completed average. Exactly n distinct runs
    // should use n literals, including the first sample in the bank.
    task run_lengths(input integer n);
        integer i, len, literal_index;
        reg [7:0] decoded, expected;
        begin
            level=0; #2000;
            frame('h35,12,2); frame('h30,9,2);
            for (i=1;i<n;i=i+1) begin
                @(posedge osc);
                while (!(dut.re2 && dut.s_en && dut.group_end)) @(posedge osc);
                @(negedge osc); level=i;
            end
            wait(!ready_n);
            len=(n>=448) ? 512 : 64+n;
            frame('h31,0,len+7); // abort one byte short, retry the same bank
            frame('h31,0,len+8);
            if ({rx[5],rx[4]}!==0 || {rx[7],rx[6]}!==len) $fatal(1,"bad size %d",n);
            literal_index=72;
            for (i=0;i<512;i=i+1) begin
                expected=i<n ? i : n-1;
                if (len==512) decoded=rx[8+i];
                else if (!rx[8+i/8][i%8]) begin
                    decoded=rx[literal_index]; literal_index=literal_index+1;
                end
                if (decoded!==expected) $fatal(1,"bitmap decode %d at %d",n,i);
            end
            if (len<512 && literal_index!=len+8) $fatal(1,"literal count");
            frame('h30,0,2); #2000;
        end
    endtask
`endif
    // CH2 is 17. With a 20..24-code differential threshold,
    // a low, high, in-band and low sample must pack as 1001.
    time first;
    reg drive_can = 0;
    integer seq = 0;
    always @(negedge osc) if (drive_can && dut.s_en && dut.re2) begin
        case (seq % 4)
            0: level <= 8'd5;
            1: level <= 8'd50;
            2: level <= 8'd39;
            3: level <= 8'd29;
        endcase
        seq <= seq + 1;
    end
    task monitor(input [7:0] src, input [7:0] expected);
        integer i;
        begin
            frame('h32,20,2); frame('h33,24,2);
            frame('h34,src,2); frame('h30,5,2);
            wait(!ready_n); first=$time;
            frame('h31,0,518); frame('h31,0,520);
            if ({rx[3],rx[5],rx[4]} !== 24'hD30000) $fatal(1,"CAN tag");
            if (rx[6] !== (level==255)) $fatal(1,"clip");
            for (i=0;i<512;i=i+1)
                if (rx[8+i] !== expected) $fatal(1,"CAN packing %d %x %x",i,rx[8+i],expected);
            wait(!ready_n);
            if ($time-first!=327680) $fatal(1,"CAN period");
            frame('h30,0,2); #2000;
        end
    endtask
    // Check full-precision group sums through the actual dual-bank wire.
    // The testbench observes the ADC bus, never the DUT accumulator.
    integer divisor, total, observed, pos, ix;
    reg [7:0] decoded, prior, speed;
    reg native_test=0;
    reg [7:0] reference[0:511];
    always @(negedge osc) if (native_test) begin
        if (!dut.s_en) begin
            // Change the pins after the sampling edge. A pipelined adder
            // must use the latched byte, never this intervening value.
            level <= level ^ 8'hdb;
        end else if ((divisor==6 || divisor==8) && pos<64) begin
            // Alternate through the 1023/1024 carry boundary in the
            // rounded accumulator. Include every possible final carry.
            level <= (1024-divisor/2)/divisor +
                (observed==divisor-1 ? (pos%16)-4 : 0);
        end else if (pos==64) level <= 0;
        else if (pos==65) level <= 255;
        else level <= (level*73 + 19) & 255;
    end
    always @(posedge osc) if (native_test && dut.re2 && dut.s_en && pos<512) begin
        total=total+level;
        observed=observed+1;
        if (observed==divisor) begin
`ifdef STREAM_BITMAP
            reference[pos]=(total+divisor/2)/divisor;
`else
            reference[pos]=level;
`endif
            pos=pos+1; total=0; observed=0;
        end
    end
`ifndef STREAM_BITMAP
    integer wf_count, wf_phase, wf_bank;
    reg wf_test=0;
    always @(negedge osc) if (wf_test && dut.waterfall && dut.s_en) begin
        wf_phase=wf_phase+1;
        if (wf_phase==250) begin
            level=(wf_count*37+41)&255;
            wf_count=wf_count+1;
            wf_phase=0;
        end
    end
`endif
    initial begin #250000000; $fatal(1,"timeout"); end

    initial begin
        #2000; frame(1,'h0C,2); frame('h0D,0,2);
        // Pre-scheduler RAM check. Hold the full ring before the first
        // read, then overwrite both slow capture halves with ADC data.
        frame('h30,0,2); frame('h35,12,2); frame('h30,3,2);
        #(dut.BANKS == 8 ? 5000000 : 2000000);
        for (ix=0; ix<dut.BANKS; ix=ix+1) readbank(ix,1);
        frame('h30,0,2);
`ifndef STREAM_BITMAP
        frame('h35,12,2); frame('h30,1,2); #2000000;
        frame('h30,0,2);
        for (ix=0; ix<1024; ix=ix+1)
            if (dut.mem[ix] !== {level,8'h00}) $fatal(1,"boot residue at %d",ix);
`endif
        if (dut.stream || dut.re2 || dut.published || dut.divisor!==TEST_DIV) $fatal(1,"boot release");
        frame('h30,3,2);
        frame('h0E,0,16);
        if (rx[14] !== 8'h53 || rx[15] !== 1) $fatal(1,"design marker");
        wait(!ready_n); first=$time;
        frame('h31,0,519); readbank(0,1);
        wait(!ready_n); if($time-first!=40960*TEST_DIV) $fatal(1,"bad period");
`ifdef STREAM_BITMAP
        // Block 1 is ready. Fill the other seven banks, skip two,
        // then drain in order across the wrap and verify recovery.
        #17500000;
        for (ix=1;ix<=8;ix=ix+1) readbank(ix,1);
        readbank(11,1);
`else
        // Hold both banks over two whole block periods. Block 3 must be lost.
        #1040000; readbank(1,1); readbank(2,1); readbank(5,1);
`endif
        frame('h30,0,2); #2000;
        frame('h30,1,2); readbank(0,0);
        frame('h30,0,2); level=8'd7; #2000;
        frame('h30,1,2); readbank(0,0);
        frame('h30,0,2);
        if(dut.re2 || dut.published!=0) $fatal(1,"exit failed");
`ifdef STREAM_BITMAP
        level=0; alternate=1;
        frame('h30,1,2); readbank(0,0);
        frame('h30,0,2); alternate=0;
`endif
        frame('h0E,0,18);
`ifndef STREAM_BITMAP
        frame('h0E,0,20);
        if ({rx[18],rx[19]} !== 16'hD201) $fatal(1,"instrument image marker");
`endif
`ifdef GEN_EDGE
        if ({rx[16],rx[17]} !== 16'hCA02) $fatal(1,"GEN version");
`else
        if ({rx[16],rx[17]} !== 16'hCA01) $fatal(1,"CAN version");
`endif
`ifdef STREAM_BITMAP
        frame('h0E,0,20);
        if ({rx[18],rx[19]} !== 16'hD23F) $fatal(1,"streaming image marker");
        // Analog input path. A zigzag changes every sample and initially
        // fills the raw bank. Its next block uses 2-bit differences. Stop
        // changing, then verify the encoder switches back to repeats.
        level=0; #2000; frame('h35,5,2);
        fork
            begin : adc_ramp
                integer k;
                for (k=1;k<=1024;k=k+1) begin
                    @(posedge osc);
                    while (!(dut.re2 && dut.s_en && dut.group_end)) @(posedge osc);
                    @(negedge osc); level=k&1;
                end
            end
            begin
                frame('h30,41,2);
                wait(!ready_n); frame('h31,0,520);
                if ({rx[7],rx[6]}!==512) $fatal(1,"raw ramp fallback");
                for (pos=0;pos<512;pos=pos+1)
                    if (rx[8+pos]!=={7'b0,pos[0]}) $fatal(1,"ADC ramp %d",pos);
                wait(!ready_n); frame('h31,0,136); // leave last literal unread
                frame('h31,0,137);
                if ({rx[7],rx[6],rx[8],rx[136]}!==32'h40816700) $fatal(1,"step header");
                for (pos=1;pos<128;pos=pos+1)
                    if (rx[8+pos]!==8'h66) $fatal(1,"step symbol %d",pos);
            end
        join
        wait(!ready_n); frame('h31,0,137);
        if ({rx[7],rx[6],rx[8],rx[136]}!==32'h40810300) $fatal(1,"step hold");
        wait(!ready_n); frame('h31,0,73);
        if ({rx[7],rx[6],rx[8],rx[72]}!==32'h0041fe00) $fatal(1,"repeat after step");
        frame('h30,0,2); #2000;
        // Source 5 is a triangle with 4-code steps and 16 reversals.
        // Check the actual wire with an independent, block-local decoder.
        frame('h35,2,2); frame('h30,107,2);
        for (ix=0;ix<10;ix=ix+1) begin
            wait(!ready_n);
            if (ix>0 && $time-first!=81920) $fatal(1,"D=2 block spacing");
            first=$time; frame('h31,0,8);
            if (rx[7]!==8'hc0 || rx[6]!==96) $fatal(1,"triangle length %x %x",rx[7],rx[6]);
            total=rx[6]+8; frame('h31,0,total);
            if ({rx[5],rx[4]}!==ix[15:0]) $fatal(1,"triangle tag");
            observed=72;
            for (pos=0;pos<512;pos=pos+1) begin
                if (rx[8+pos/8][pos%8]) decoded=prior+speed;
                else begin decoded=rx[observed]; observed=observed+1; end
                speed=pos==0 ? 0 : decoded-prior; prior=decoded;
                if (decoded!=={ix[2],pos[4:0] ^ {5{pos[5]}},ix[1:0]})
                    $fatal(1,"triangle at %d",pos);
            end
            if (observed!=total) $fatal(1,"literal length");
        end
        frame('h30,0,2); #2000;
        // Exercise all eight compressed banks with a repeatable pattern.
        frame('h35,5,2); frame('h30,27,2);
        for (ix=0;ix<17;ix=ix+1) begin
            wait(!ready_n); frame('h31,0,136);
            if ({rx[7],rx[6],rx[5],rx[4]}!=={16'd128,ix[15:0]}) $fatal(1,"repeat header");
            for (pos=0;pos<64;pos=pos+1)
                if (rx[8+pos]!==8'hfe || rx[72+pos] !== (pos[7:0]^ix[7:0])) $fatal(1,"repeat data");
        end
        frame('h30,0,2); #2000;
        run_lengths(7); run_lengths(447); run_lengths(448); run_lengths(512);
        // Exercise V2 under the same CS framing as the MCU, including
        // a header-only read that must leave the bank retryable.
        level=255; #1000;
        frame('h35,25,2); frame('h30,9,2);
        wait(!ready_n); first=$time;
        frame('h31,0,8); frame('h31,0,73);
        if ({rx[7],rx[6],rx[8],rx[71],rx[72]} !== 40'h0041feffff)
            $fatal(1,"encoded constant");
        wait(!ready_n); if ($time-first!=1024000) $fatal(1,"500k period");
        frame('h30,0,2); #2000;
        frame('h35,12,2); frame('h30,11,2); readbank(0,1);
        if ({rx[7],rx[6]}!==512) $fatal(1,"literal length");
        frame('h30,0,2); #2000;
`endif
        frame('h35,25,2); frame('h30,3,2);
        wait(!ready_n); first=$time; readbank(0,1);
        wait(!ready_n); if ($time-first!=(dut.BITMAP_SUPPORTED ? 1024000 : 491520)) $fatal(1,"native period");
        readbank(1,1); frame('h30,0,2); #2000;
`ifdef GEN_EDGE
        frame('h36,1,2); frame('h32,100,2); frame('h33,120,2);
        frame('h34,0,2); level=150; #1000; frame('h36,3,2);
        frame('h37,0,4);
        if (rx[3]!==8'ha3 || !ready_n) $fatal(1,"arm %x",rx[3]);
        level=80; #500; level=130; #500;
        if (ready_n) $fatal(1,"missed crossing");
        frame('h37,0,4);
        if (rx[3]!==8'hab) $fatal(1,"latch");
        frame('h36,7,2);
        if (!ready_n) $fatal(1,"ack");
        frame('h36,1,2); frame('h36,0,2);
`else
        level=255; #1000; monitor(0,0);
        level=35; #1000; monitor(1,255);
        monitor(0,0); monitor(2,255); monitor(6,0);
        level=5; seq=1; #500; drive_can=1;
        // Allow the initial low to pass through the input register.
        monitor(1,8'h99); drive_can=0;
`endif
        for (divisor=dut.MIN_DIV;divisor<=MAX_DIV;divisor=divisor+1) begin
            frame('h35,divisor,2);
            observed=0; pos=0; total=0; native_test=1;
            frame('h30,1,2);
            wait (!ready_n); frame('h31,0,520);
            if (pos!=512) $fatal(1,"early publication");
            for (ix=0;ix<512;ix=ix+1)
                if (rx[ix+8]!==reference[ix]) $fatal(1,"divisor %d sample %d got %d expected %d",divisor,ix,rx[ix+8],reference[ix]);
            native_test=0;
            frame('h30,0,2); #2000;
        end
`ifndef STREAM_BITMAP
        // Waterfall: six consecutive hops, including ring wrap, a
        // truncated transaction, and crossings in both directions.
        frame(1,'h0e,2); #2000;
        wf_test=1; wf_count=0; wf_phase=0;
        frame('h30,'h81,2);
        for (wf_bank=0;wf_bank<6;wf_bank=wf_bank+1) begin
            wait(!ready_n);
            if (wf_bank && $time-first!=5120000) $fatal(1,"Waterfall cadence");
            first=$time;
            if (wf_count!=(wf_bank+1)*256) $fatal(1,"Waterfall count %d",wf_count);
            if (wf_bank==2) frame('h31,0,519);
            frame('h31,0,520);
            if ({rx[3],rx[5],rx[4]} !== {8'hd3,wf_bank[15:0]}) $fatal(1,"Waterfall tag");
            for (ix=0;ix<256;ix=ix+1)
                if (rx[8+2*ix]!==((ix*37+41)&255) || rx[9+2*ix]!==8'h11)
                    $fatal(1,"Waterfall pair %d %x %x",ix,rx[8+2*ix],rx[9+2*ix]);
        end
        wf_test=0; frame('h30,0,2); #2000;
        frame(1,'h0c,2); #2000;
        // Switching back with the same timebase must still arm a fresh record.
        level=8'd43; #2500000; level=8'd231; #2500000;
        frame(4,0,1027);
        if (ready_n!==0) $fatal(1,"normal capture did not rearm");
        frame(5,0,1027);
        if (rx[3]!==8'h11) $fatal(1,"CH2 changed");
`endif
        $display("PASS stream"); $finish;
    end
endmodule
