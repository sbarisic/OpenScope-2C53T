// Test the wire, including chip-select loss and SCLK stopping between blocks.
`timescale 1ns/1ps
module padtest;
    reg [3:0] pad;
    reg sclk=1, si=1, csn=1, osc=0;
    wire so, ready_n, adc_clk, ch1clk;
    reg [7:0] level=8'd205;
    cap3_top dut(.pad_in(pad),.sclk(sclk),.si(si),.csn(csn),.so(so),.drdy_n(ready_n),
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
      for(k=0;k<16;k=k+1) begin
        pad=k[3:0]; #110;
        frame(8'h0E,0,36);
        if ({rx[14],rx[15],rx[16],rx[17],rx[18],rx[19],rx[32],rx[33]} !== {56'h5301CA02D201B7,~pad,pad})
          $fatal(1,"pad=%h got %h %h",pad,rx[32],rx[33]);
      end
      $display("PASS 16/16 input patterns, SPI diagnostic, RS3 markers intact");
      $finish;
    end
endmodule
