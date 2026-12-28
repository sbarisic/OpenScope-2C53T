// Replay 240 command packets and compare 76,800 returned pixels.
module tb;
reg sclk=1,csn=0,si=0;
wire so;
gpu_test dut(.*);
reg [15:0] got;
reg [15:0] trace[0:159617];
integer i,y;
task word(input [15:0] value);
    integer k;
    begin
        for(k=15;k>=0;k=k-1) begin
            #8 sclk=0;si=value[k];#7 got[k]=so;#1 sclk=1;
        end
    end
endtask
initial begin
    $readmemh("out/gpu/trace.hex",trace);
    for(y=0;y<18;y=y+1) begin
        #10 csn=1;#30 csn=0;
        word('h4704);word(236+y);word(0);
        if(y>0 && got!==(2048+235+y)) $fatal(1,"texture status");
        word(trace[321*y]);
        for(i=0;i<320;i=i+1) word(trace[321*y+1+i]);
    end
    for(y=0;y<=240;y=y+1) begin
        #10 csn=1;#30 csn=0;
        word('h4704);word(y);if(got!=='h4751) $fatal(1,"id");
        word(0);
        if(got!==(2048+(y?y-1:253))) $fatal(1,"status %h row %d",got,y);
        word(y==240?0:trace[5778+y*641]);if(got!==(y[15:0]|16'h9800)) $fatal(1,"echo");
        for(i=0;i<320;i=i+1) begin
            word(y==240?0:trace[5778+y*641+1+i]);
            if(y && got!==trace[5778+(y-1)*641+321+i])
                $fatal(1,"row %d col %d %h want %h",y-1,i,got,trace[5778+(y-1)*641+321+i]);
        end
    end
    $display("PASS GPU trace");$finish;
end
endmodule
