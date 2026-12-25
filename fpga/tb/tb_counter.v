// Scale the input gate for simulation. Exercise carries, ADC chatter and invalid gates.
`timescale 1ns/1ps
module tb_counter;
    reg clk=0, run=1;
    reg [7:0] adc=0,level=128;
    reg window=0;
    always #1600000 window=!window;
    wire [23:0] total;
    wire [7:0] stamp;
    ch1_counter dut(clk,run,window,adc,level,total,stamp);
    always #4 clk = !clk;
    integer n=0, start=0, i;
    reg [23:0] last;
    reg [6:0] seq;
    reg [1:0] mode=0;
    always @(negedge clk) begin
        n=n+1;
        case(mode)
            0: adc=n%25<12 ? 90 : 172; // 5 MHz
            1: adc=n[0] ? 128 : 131; // no transitions beyond dead band
            2: adc=n[0] ? 80 : 160; // worst case
        endcase
    end
    task advance;
        begin
            seq=stamp[6:0];
            wait(stamp[6:0]!=seq);
            repeat (4) @(posedge clk);
            if(start && n-start!=200000) $fatal(1,"gate %d",n-start);
            start=n;
        end
    endtask
    initial begin
        #16000000; $fatal(1,"timeout");
    end
    initial begin
        advance; last=total;
        advance;
        if(!stamp[7] || total-last!==24'd8000) $fatal(1,"5 MHz %d",total-last);
        mode=1; advance; last=total;
        advance;
        if(total!==last) $fatal(1,"noise");
        mode=2; advance; last=total;
        advance;
        if(total-last!==24'd100000) $fatal(1,"carries %d",total-last);
        #40 run=0; advance;
        if(stamp[7]) $fatal(1,"clock disabled");
        run=1; advance;
        level=140; advance;
        if(stamp[7]) $fatal(1,"level change");
        $display("PASS counter");
        $finish;
    end
endmodule
