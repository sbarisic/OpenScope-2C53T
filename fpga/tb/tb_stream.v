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
    reg native_test=0;
    reg [7:0] reference[0:511];
    always @(negedge osc) if (native_test && dut.s_en)
        level <= (level*73 + 19) & 255;
    always @(posedge osc) if (native_test && dut.re2 && dut.s_en && pos<512) begin
        total=total+level;
        observed=observed+1;
        if (observed==divisor) begin
            reference[pos]=(total+divisor/2)/divisor;
            pos=pos+1; total=0; observed=0;
        end
    end
    initial begin #120000000; $fatal(1,"timeout"); end

    initial begin
        #2000; frame(1,'h0C,2); frame('h0D,0,2); frame('h30,3,2);
        frame('h0E,0,16);
        if (rx[14] !== 8'h53 || rx[15] !== 1) $fatal(1,"design marker");
        wait(!ready_n); first=$time;
        frame('h31,0,519); readbank(0,1);
        wait(!ready_n); if($time-first!=2048000) $fatal(1,"bad period");
        // Hold both banks over two whole block periods. Block 3 must be lost.
        #4300000; readbank(1,1); readbank(2,1); readbank(5,1);
        frame('h30,0,2); #2000;
        frame('h30,1,2); readbank(0,0);
        frame('h30,0,2); level=8'd7; #2000;
        frame('h30,1,2); readbank(0,0);
        frame('h30,0,2);
        if(dut.re2 || dut.published!=0) $fatal(1,"exit failed");
        level=0; alternate=1;
        frame('h30,1,2); readbank(0,0);
        frame('h30,0,2); alternate=0;
        frame('h0E,0,18);
        if ({rx[16],rx[17]} !== 16'hCA01) $fatal(1,"CAN version");
`ifdef STREAM_BITMAP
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
        wait(!ready_n); if ($time-first!=1024000) $fatal(1,"native period");
        readbank(1,1); frame('h30,0,2); #2000;
        level=255; #1000; monitor(0,0);
        level=35; #1000; monitor(1,255);
        monitor(0,0); monitor(2,255); monitor(6,0);
        level=5; seq=1; #500; drive_can=1;
        // Allow the initial low to pass through the input register.
        monitor(1,8'h99); drive_can=0;
        for (divisor=12;divisor<=50;divisor=divisor+1) begin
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
        // Switching back with the same timebase must still arm a fresh record.
        level=8'd43; #2500000; level=8'd231; #2500000;
        frame(4,0,1027);
        if (ready_n!==0) $fatal(1,"normal capture did not rearm");
        frame(5,0,1027);
        if (rx[3]!==8'h11) $fatal(1,"CH2 changed");
        $display("PASS stream"); $finish;
    end
endmodule
