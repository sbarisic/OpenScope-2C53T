// Independent mode-3 master. Compare every response with scalar arithmetic.
`timescale 1ns/1ps
module tb;
    reg sclk=1,csn=1,si=0,osc=0;
    wire so;
    doom_link dut(.*);
    integer halfperiod=20;
    always #(halfperiod) osc=~osc;
    reg [7:0] tx[0:511],rx[0:511],raw[0:319],expected[0:319];
    integer tag=0, prior=0, got=0, corrupt=0;
    reg [31:0] c;
    function [31:0] fold(input [31:0] start,input[7:0] x);
        integer i;
        begin
            fold=start;
            for(i=7;i>=0;i=i-1) fold=(fold<<1)^((fold[31]^x[i])?32'h04c11db7:0);
        end
    endfunction
    task burst(input integer n);
        integer i,j;
        begin
            #51; csn=0;
            for(i=0;i<n;i=i+1) for(j=7;j>=0;j=j-1) begin
                #8; sclk=0; si=tx[i][j]; #8;
                rx[i][j]=so; sclk=1;
            end
            #9; csn=1;
        end
    endtask
    task command(input integer op,slot,pos,step,n,bytes);
        integer i,k,j,stop,tries,packed_n;
        reg [7:0] bits,last;
        begin
            tx[0]=0;
            burst(6);
            tries=0;
            while(rx[1]!==8'h5a && tries<200) begin burst(6); tries=tries+1; end
            if(tries==200 || rx[2]!==tag[7:0] || rx[3][7]) $fatal(1,"status tag %x/%x flags %x",rx[2],tag,rx[3]);
            packed_n={rx[3][0],rx[4]};
            stop=18+(bytes>packed_n?bytes:packed_n);
            if(stop==18) stop=19;
            for(i=bytes;i<stop-18;i=i+1) tx[i+18]=0;
            tx[0]=op; tx[1]=tag+1;
            {tx[2],tx[3]}=slot;
            {tx[4],tx[5],tx[6],tx[7]}=pos;
            {tx[8],tx[9],tx[10],tx[11]}=step;
            {tx[12],tx[13]}=n; {tx[14],tx[15]}=bytes; {tx[16],tx[17]}=stop;
            c=32'hffffffff;
            for(i=0;i<stop;i=i+1) c=fold(c,tx[i]);
            {tx[stop],tx[stop+1],tx[stop+2],tx[stop+3]}=c^corrupt;
            burst(stop+4);
            c=32'hffffffff;
            for(i=1;i<stop+4;i=i+1) c=fold(c,rx[i]);
            if(c!==0) $fatal(1,"reply crc %x",c);
            if(corrupt==0 && op!=224) tag=tag+1;
            j=0;
            for(i=0;i<prior;i=i+1) begin
                if(rx[3][6] && (i%8)==0) begin bits=rx[18+j]; j=j+1; end
                if(!rx[3][6] || !bits[i%8]) begin last=rx[18+j]; j=j+1; end
                if(last!==expected[i]) $fatal(1,"pixel %d got %x want %x",i,last,expected[i]);
            end
            if(j!==packed_n) $fatal(1,"length %d want %d",packed_n,j);
            if(prior>0 && bytes>0) got=got+1;
            if(!corrupt) prior=0;
        end
    endtask
    integer i,j,t;
    reg [31:0] p,d;
    initial begin
        for(t=0;t<2;t=t+1) begin
            for(i=0;i<256;i=i+1) tx[18+i]=255-i;
            corrupt=1; command(210,0,0,0,256,256); corrupt=0;
            command(210,0,0,0,256,256);
            for(j=0;j<16;j=j+1) begin
                for(i=0;i<256;i=i+1) tx[18+i]=i;
                command(209,j*256,0,0,256,256);
            end
            for(j=1;j<=320;j=j+1) begin
                p=$random; d=j%3==0?0:$random;
                command(j%2?211:212,0,p,d,j,0);
                prior=j;
                for(i=0;i<j;i=i+1) begin
                    expected[i]=255-(j%2?p[31:25]:{p[11:10],p[31:26]});
                    p=p+d;
                end
            end
            // Short sprite prefixes exercise both the single-byte DMA
            // case and reads that share a packet with a much longer reply.
            for(j=1;j<=128;j=j*2) begin
                for(i=0;i<j;i=i+1) tx[18+i]=(i+j)&255;
                command(209,128,0,0,j,j);
                command(211,128,0,1<<25,j,0);
                prior=j;
                for(i=0;i<j;i=i+1) expected[i]=255-((i+j)&255);
            end
            tx[18]=254; tx[19]=37;
            for(i=2;i<17;i=i+1) tx[18+i]=255;
            command(209,0,0,0,128,17);
            command(211,0,0,1<<25,168,0);
            prior=168;
            for(i=0;i<168;i=i+1) expected[i]=218;
            halfperiod=5;
        end
        command(224,0,0,0,0,0);
        if(!got) $fatal(1,"no overlap");
        $display("PASS duplex columns, spans, upload, busy, CRC and raw fallback"); $finish;
    end
endmodule
