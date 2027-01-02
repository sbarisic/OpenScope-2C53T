// Test the wire, including chip-select loss and SCLK stopping between blocks.
`timescale 1ns/1ps
module padtest;
    reg sel=0, ck=0; wire d1,d0; reg [22:0] a,b;
    reg sclk=1, si=1, csn=1, osc=0;
    wire so, ready_n, adc_clk, ch1clk;
    reg [7:0] level=8'd205;
    cap3_top dut(.link_cs(sel),.link_clk(ck),.link_d1(d1),.link_d0(d0),.sclk(sclk),.si(si),.csn(csn),.so(so),.drdy_n(ready_n),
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

    integer k;
    initial begin
      #2500;
      repeat (2) begin
        sel=1; #120;
        if ({d1,d0}!==2'bzz) $fatal(1,"idle drive");
        frame(8'h0E,0,36);
        if ({rx[14],rx[15],rx[16],rx[17],rx[18],rx[19],rx[32],rx[33]} !== {56'h5301CA02D201B8,8'h69})
          $fatal(1,"diag %h %h",rx[32],rx[33]);
        sel=0; a=23'h5a7369; b=23'h362c5b;
        for(k=0;k<65536;k=k+1) begin
            if (k==31) begin sel=1; #2; sel=0; #4.25; end
            else #6.25;
            ck=1;
            if ({d1,d0}!=={a[22],b[22]}) $fatal(1,"bad data at %d",k);
            #6.25 ck=0;
            a={a[21:0],a[22]^a[17]}; b={b[21:0],b[22]^b[17]};
        end
        #1;
      end
      $display("PASS PRBS23 x2, 80 MHz, reset, idle, SPI diagnostic, RS3 markers intact");
      $finish;
    end
endmodule
