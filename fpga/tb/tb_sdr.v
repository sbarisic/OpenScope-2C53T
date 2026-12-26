// Exercise actual CDC, command framing, abort, loss and complex mixer.
`timescale 1ns/1ps
module tb_sdr;
    reg sclk=1,csn=1,si=0,osc=0;
    wire so,ready_n,ac,bc;
    reg [7:0] adc=128;
    sdr_top dut(sclk,si,csn,osc,adc[7],1'b0,{1'b0,adc[6:0]},8'b0,so,ready_n,ac,bc);
    always #20 osc=~osc;
    integer n=0;
    reg tone=0;
    always @(negedge osc) if(dut.adc_q && tone) begin
        adc=128+$rtoi(90.0*$cos(6.28318530718*172000*n/12500000.0));
        n=n+1;
    end
    reg [7:0] rx[0:515];
    task automatic byteio(input integer i,input [7:0] x);
        integer b;
        begin for(b=7;b>=0;b=b-1) begin
            #8 sclk=0; si=x[b]; #8 rx[i][b]=so; sclk=1;
        end end
    endtask
    task automatic tune(input [7:0] gen,input [7:0] mode);
        reg [31:0] f;
        begin f=32'd55662776;
        csn=0; byteio(0,8'hd1); byteio(1,f[31:24]); byteio(2,f[23:16]);
        byteio(3,f[15:8]); byteio(4,f[7:0]); byteio(5,gen); byteio(6,mode);
        #20 csn=1; #12000; end
    endtask
    integer k,m,seq;
    task automatic readbank(input integer count);
        integer j;
        begin
            wait(!ready_n); #250 csn=0; byteio(0,8'hd2);
            for(j=1;j<count;j=j+1) byteio(j,0);
            #20 csn=1; #300;
            if(rx[1]!==8'hc3 || rx[2]!==8'hd2 || rx[3]!==8'hd4) $fatal(1,"bad header");
        end
    endtask
    initial begin #30000000 $fatal(1,"timeout"); end
    initial begin
        #200 csn=0; byteio(0,8'hd0);
        for(k=1;k<6;k=k+1) byteio(k,0);
        #20 csn=1; #100;
        if({rx[1],rx[2],rx[3],rx[4]}!==32'hc3d05101) $fatal(1,"signature");
        if(rx[5]!==5) $fatal(1,"wide capability");
        tune(7,2); readbank(16); #5700000;
        for(k=0;k<5;k=k+1) begin
            readbank(516); seq={rx[6][6:0],rx[5],rx[4]};
            if(rx[7]!==7 || (k<4 && seq!==k) || (k==4 && seq<5)) $fatal(1,"bank %d %d",k,seq);
            for(m=0;m<127;m=m+1)
                if({rx[11+4*m],rx[10+4*m],rx[9+4*m],rx[8+4*m]}!=={seq[15:0],m[15:0]})
                    $fatal(1,"bank data %d %d",k,m);
        end
        tone=1; tune(8,1);
        for(k=0;k<2;k=k+1) begin
            readbank(516);
            if(rx[7]!==8 || rx[4]!==k) $fatal(1,"generation");
            for(m=0;m<127;m=m+1)
                $display("IQ %d %d",$signed({rx[9+4*m],rx[8+4*m]}),$signed({rx[11+4*m],rx[10+4*m]}));
        end
        tune(9,5);
        for(k=0;k<2;k=k+1) begin
            readbank(516);
            if(rx[7]!==9 || rx[4]!==k) $fatal(1,"wide generation");
            for(m=0;m<127;m=m+1)
                $display("FM %d %d",$signed({rx[9+4*m],rx[8+4*m]}),$signed({rx[11+4*m],rx[10+4*m]}));
        end
        tune(10,1); readbank(516);
        if(rx[7]!==10 || rx[4]!==0) $fatal(1,"legacy retune");
        $display("PASS sdr"); $finish;
    end
endmodule
