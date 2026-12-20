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
    initial begin #40000000; $fatal(1,"timeout"); end
    time first;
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
        // Switching back with the same timebase must still arm a fresh record.
        level=8'd43; #2500000; level=8'd231; #2500000;
        frame(4,0,1027);
        if (ready_n!==0) $fatal(1,"normal capture did not rearm");
        frame(5,0,1027);
        if (rx[3]!==8'h11) $fatal(1,"CH2 changed");
        $display("PASS stream"); $finish;
    end
endmodule
