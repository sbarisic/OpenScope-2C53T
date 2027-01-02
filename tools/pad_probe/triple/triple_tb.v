// No select. Verify identical PRBS phase after gaps and both clock idle levels.
`timescale 1ns/1ps
module padtest;
    reg ck=1; wire d2,d1,d0; reg [22:0] a,b,c;
    reg sclk=1, si=1, csn=1, osc=0;
    wire so, ready_n, adc_clk, ch1clk;
    reg [7:0] level=8'd205;
    cap3_top dut(.link_d2(d2),.link_clk(ck),.link_d1(d1),.link_d0(d0),.sclk(sclk),.si(si),.csn(csn),.so(so),.drdy_n(ready_n),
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

    integer k,j;
    real half_ns;
    initial begin
      #3500;
      for(j=0;j<4;j=j+1) begin
        ck=j!=2;
        #3100;
        if ({d2,d1,d0}!==3'bzzz) $fatal(1,"idle drive");
        frame(8'h0E,0,36);
        if ({rx[14],rx[15],rx[16],rx[17],rx[18],rx[19],rx[32],rx[33]} !== {56'h5301CA02D201BA,8'hA5})
          $fatal(1,"diag %h %h",rx[32],rx[33]);
        a=23'h5a7369; b=23'h362c5b; c=23'h6e8531;
        half_ns=j==2 ? 100.0 : (j==3 ? 12.5 : 6.25);
        if(!ck) begin #5; ck=1; end
        for(k=0;k<(j==0 ? 32768 : 513);k=k+1) begin
            #(half_ns) ck=0;
            a={a[21:0],a[22]^a[17]}; b={b[21:0],b[22]^b[17]};
            c={c[21:0],c[22]^c[17]};
            #(half_ns) ck=1;
            if ({d2,d1,d0}!=={c[22],a[22],b[22]}) $fatal(1,"bad data at %d",k);
        end
        if(j==2) begin #100; ck=0; end
        #1500;
        if ({d2,d1,d0}!==3'bzzz) $fatal(1,"clock stop");
      end
      $display("PASS PRBS23 x3, no CS, 5/40/80 MHz, quiet release, restart, SPI diagnostic");
      $finish;
    end
endmodule
