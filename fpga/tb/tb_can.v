`timescale 1ns/1ps
module tb_can;
    reg sclk=1,csn=1,si=0,osc=0;
    wire so,ready_n,ac,bc;
    reg [7:0] adc=128,adc_l=100;
    realtime half_sclk=8.333; // SPI3 at 60 MHz, independent of the 25 MHz oscillator
    can_top dut(sclk,si,csn,osc,adc[7],1'b0,{1'b0,adc[6:0]},adc_l,so,ready_n,ac,bc);
    always #20 osc=~osc;
    reg [7:0] rx[0:519];
    task automatic byteio(input integer i,input [7:0] x);
        integer b;
        begin for(b=7;b>=0;b=b-1) begin
            #(half_sclk) sclk=0; si=x[b]; #(half_sclk) rx[i][b]=so; sclk=1;
        end end
    endtask
    task automatic cfg(input [7:0] addr,input [7:0] val);
        begin
            csn=0; byteio(0,addr); byteio(1,val);
            #20 csn=1; #1200;
        end
    endtask
    integer k,m,seq;
    task automatic readbank(input integer count);
        integer j;
        begin
            wait(!ready_n); #250 csn=0; byteio(0,8'h31);
            for(j=1;j<count;j=j+1) byteio(j,0);
            #20 csn=1; #300;
            if(rx[1]!==8'hc3 || rx[2]!==8'h31 || rx[3]!==8'hd3) $fatal(1,"bad header");
        end
    endtask
    // Sample the converter pins independently. Feed the packer a known
    // waveform, including a run split at the very last decision.
    reg [7:0] stimulus[0:4095],stimulus_l[0:4095];
    reg expected[0:4095];
    task automatic check_wave(input integer mode);
        integer i,j,n,len,runs,width,diff;
        reg above,clipped;
        reg [15:0] rnd;
        begin
            cfg(48,0); cfg(52,1);
            // Exercise slower SPI and varying phase, including a read that
            // takes most of a bank at 15 MHz.
            case(mode)
                0: half_sclk=8;
                1: half_sclk=16.667;
                2: half_sclk=33.333;
                default: half_sclk=8.333;
            endcase
            above=0; clipped=0; rnd=16'h2a17;
            runs=0; width=0;
            for(i=0;i<4096;i=i+1) begin
                rnd={rnd[14:0],rnd[15]^rnd[13]^rnd[12]^rnd[10]};
                stimulus_l[i]=100;
                case(mode)
                    0: stimulus[i]=(i>=4080 || !(i & 8)) ? 110 : 130; // 511 runs
                    1: stimulus[i]=(i & 8) ? 130 : 110; // 512 runs
                    2: stimulus[i]=rnd[7:0]; // dense
                    4: begin
                        // Both converters move. Cross zero, touch both
                        // thresholds and clip only the low channel.
                        stimulus_l[i]=i==3137 ? 255 : 70+rnd[5:0];
                        case ((i/19)%6)
                            0: stimulus[i]=stimulus_l[i]-10;
                            1: stimulus[i]=stimulus_l[i]+24;
                            2: stimulus[i]=stimulus_l[i]+25;
                            3: stimulus[i]=stimulus_l[i]+20;
                            4: stimulus[i]=stimulus_l[i]+19;
                            5: stimulus[i]=stimulus_l[i]+21;
                        endcase
                        if(i==3137) stimulus[i]=132;
                    end
                    default: stimulus[i]=i==1042 ? 255 : 118+rnd[3:0]%9;
                endcase
                if(stimulus[i]==0 || stimulus[i]==255 ||
                   stimulus_l[i]==0 || stimulus_l[i]==255) clipped=1;
                diff=stimulus[i];
                diff=diff-stimulus_l[i];
                if(diff>=25) above=1;
                if(diff<20) above=0;
                expected[i]=!above;
                if(i==0 || width==128 || expected[i]!=expected[i-1]) begin
                    width=0; runs=runs+1;
                end
                width=width+1;
            end
            if(mode<2 && runs!=511+mode) $fatal(1,"stimulus");
            adc=stimulus[0]; adc_l=stimulus_l[0]; #200;
            fork
                cfg(48,5);
                begin
                    wait(dut.en);
                    for(i=1;i<4096;i=i+1) begin
                        @(negedge osc); if(!dut.adc_q) @(negedge osc);
                        adc=stimulus[i]; adc_l=stimulus_l[i];
                    end
                end
            join
            readbank(520);
            if({rx[5],rx[4]}!==0 || rx[6][0]!==clipped ||
               rx[6][1]!== (runs<512)) $fatal(1,"wave header %d",mode);
            if(runs<512) begin
                if({rx[6][2],rx[7]}!==runs) $fatal(1,"run count");
                n=0;
                for(i=0;i<runs;i=i+1) begin
                    len=1+rx[8+i][6:0];
                    for(j=0;j<len;j=j+1) begin
                        if(rx[8+i][7]!==expected[n]) $fatal(1,"run %d sample %d",i,n);
                        n=n+1;
                    end
                end
                if(n!=4096) $fatal(1,"expanded length");
                for(i=runs;i<512;i=i+1) if(rx[8+i]!==0) $fatal(1,"padding");
            end else begin
                if({rx[6][2],rx[7]}!==0) $fatal(1,"packed count");
                for(i=0;i<4096;i=i+1)
                    if(rx[8+i/8][7-i%8]!==expected[i]) $fatal(1,"packed sample %d",i);
            end
        end
    endtask
    // Optional end-to-end replay. Each input bit drives one pair of ADC
    // pins. Sample and shift out concurrently, including frame boundaries
    // in the middle of a bank and data-rate switches inside a frame.
    string wavefile,spifile;
    task automatic replay_wire;
        integer f,g,i,j,banks,x,sw;
        begin
            if(!$value$plusargs("spi=%s",spifile)) $fatal(1,"missing output");
            f=$fopen(wavefile,"rb"); g=$fopen(spifile,"wb");
            if(!f || !g || $fseek(f,0,2)) $fatal(1,"wire files");
            banks=$ftell(f)/512;
            if(!banks || $ftell(f)%512 || $rewind(f)) $fatal(1,"wire size");
            sw=$test$plusargs("swcan");
            cfg(48,0);
            if(sw) begin
                cfg(50,136); cfg(51,140); cfg(52,0); cfg(53,169);
            end else begin
                cfg(50,20); cfg(51,25); cfg(52,1);
            end
            x=$fgetc(f);
            adc=sw ? 128 : (x[7] ? 110 : 130); #200;
            fork
                begin
                    cfg(48,5);
                    for(j=0;j<banks;j=j+1) begin
                        readbank(520);
                        if({rx[5],rx[4]}!==j) $fatal(1,"lost bank %d",j);
                        for(k=0;k<520;k=k+1) $fwrite(g,"%c",rx[k]);
                    end
                end
                begin
                    wait(dut.en);
                    for(i=1;i<banks*4096;i=i+1) begin
                        @(negedge osc); if(!dut.adc_q) @(negedge osc);
                        if(i%8==0) x=$fgetc(f);
                        // CH1 at ~193.5 mV/count. The first SOF has a
                        // high-voltage pulse, later dominant bits are ~4.6 V.
                        if(sw) adc=x[7-i%8] ? 128 : (i<4800 ? 190:152);
                        else adc=x[7-i%8] ? 110 : 130;
                    end
                end
            join
            $fclose(f); $fclose(g);
            $display("PASS wire replay %0d SPI banks",banks);
        end
    endtask
    task automatic check_wake;
        begin
            cfg(48,0); adc=128; adc_l=128;
            cfg(50,138); cfg(51,142); cfg(52,0); cfg(53,180);
            cfg(48,5);
            wait(dut.pos==50); adc=160;  // normal dominant
            wait(dut.pos==400); adc=200;
            wait(dut.pos==527); adc=128; // reject a 127-sample overshoot
            wait(dut.pos==4000); adc=180;
            readbank(520);
            if(rx[6][3]!==0) $fatal(1,"early wake");
            readbank(520);
            if(rx[6][3]!==1) $fatal(1,"cross-bank wake");
            adc=128;
            readbank(520);
            if(rx[6][3]!==1) $fatal(1,"held wake");
            readbank(520);
            if(rx[6][3]!==0) $fatal(1,"wake not released");
            wait(dut.pos==1200); adc=190;
            wait(dut.pos==1328); adc=179;
            readbank(520);
            if(rx[6][3]!==1) $fatal(1,"minimum wake");
            cfg(48,0); cfg(53,0); adc=250; cfg(48,5);
            readbank(520);
            if(rx[6][3]!==0) $fatal(1,"disabled wake");
            cfg(48,0); cfg(53,180); cfg(52,1); cfg(48,5);
            readbank(520);
            if(rx[6][3]!==0) $fatal(1,"differential wake");
        end
    endtask
    initial begin #100000000 $fatal(1,"timeout"); end
    initial begin
        if($value$plusargs("wire=%s",wavefile)) begin
            replay_wire;
            $finish;
        end
        #200 csn=0; byteio(0,8'h0e);
        for(k=1;k<18;k=k+1) byteio(k,0);
        #20 csn=1; #100;
        if({rx[16],rx[17]}!==16'hca03) $fatal(1,"signature");
        cfg(48,7); readbank(16); #1400000;
        for(k=0;k<3;k=k+1) begin
            readbank(520); seq={rx[5],rx[4]} ^ ((k&1) ? 16'haaaa : 16'h5555);
            if(rx[6]!==0 || (k<2 && seq!==k) || (k==2 && seq<3)) $fatal(1,"seq");
            for(m=8;m<520;m=m+1) if(rx[m]!==8'h55) $fatal(1,"raw");
        end
        cfg(48,0); cfg(50,20); cfg(51,25); cfg(52,1); cfg(48,5);
        for(k=0;k<10;k=k+1) begin
            readbank(520);
            if({rx[5],rx[4]}!==k || rx[6]!==2 || rx[7]!==32) $fatal(1,"seq/len");
            for(m=8;m<520;m=m+1) if(rx[m]!== (m<40?127:0)) $fatal(1,"level");
        end
        cfg(48,0); adc=50; cfg(48,5);
        wait(dut.pos==4094); adc=140;
        readbank(520);
        if(rx[7]!==33 || rx[39]!==8'hfe || rx[40]!==0) $fatal(1,"last edge");
        cfg(48,0); cfg(52,6); cfg(48,5); readbank(520);
        if(rx[8]!==255) $fatal(1,"inverted L");
        for(k=0;k<5;k=k+1) check_wave(k);
        check_wake;
        $display("PASS can"); $finish;
    end
endmodule
