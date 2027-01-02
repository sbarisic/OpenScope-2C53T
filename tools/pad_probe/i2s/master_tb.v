// Test the wire, including chip-select loss and SCLK stopping between blocks.
`timescale 1ns/1ps
module padtest;
    wire [3:0] pins;
    reg sclk=1, si=1, csn=1, osc=0;
    wire so, ready_n, adc_clk, ch1clk;
    reg [7:0] level=8'd205;
    cap3_top dut(.iq_pins(pins),.sclk(sclk),.si(si),.csn(csn),.so(so),.drdy_n(ready_n),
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

    integer n,j;
    reg [11:0] expected;
    time stamp;
    initial begin
        #2500;
        frame(8'h0E,0,36);
        if (pins!==4'bzzzz || {rx[18],rx[19],rx[32],rx[33]}!==32'hd201b9f0) $fatal(1,"idle");
        for (n=2; n<=16; n=n+1) begin
            expected=12'h5a7;
            fork
                frame(n==16 ? 8'hd1 : 8'hd0+n,0,5);
                begin
                    wait (pins[1]===0);
                    for (j=0; j<(n==2 ? 4096 : 32); j=j+1) begin
                        @(posedge pins[1]);
                        if (j>0 && $time-stamp!=n*8) $fatal(1,"period");
                        stamp=$time;
                        if ({pins[0],pins[2],pins[3]}!=={expected[11],expected[7],expected[3]}) $fatal(1,"data");
                        expected={expected[10:0],expected[11]^expected[10]^expected[9]^expected[3]^(expected[10:0]==0)};
                    end
                end
            join
            if (n==2 && expected!=12'h5a7) $fatal(1,"period PRBS");
            if (n==16) begin
                force dut.win=6'd31;
                #500;
                release dut.win;
            end else frame(8'hd0,0,5);
            if (pins!==4'bzzzz) $fatal(1,"park");
        end
        $display("PASS master 15 rates, full PRBS period, idle, stop, timeout");
        $finish;
    end
    initial begin #200000; $fatal(1,"timeout"); end
endmodule
