`timescale 1ns/1ps
module padtest;
 reg ck=1,sclk=1,si=0,csn=1,osc=0;
 wire [2:0] data;
 wire so;
 reg [7:0] level=147;
 sdr_top dut(.link_clk(ck),.link_d2(data[2]),.link_d1(data[1]),.link_d0(data[0]),
    .osc(osc),.si(si),.csn(csn),.sclk(sclk),.so(so),.adc2_d(level),
    .adc_d(8'd0),.ior1b(level[7]),.iob7b(1'b0));
 always #20 osc=~osc;
 reg [63:0] rx;
 task command(input [63:0] tx);
 integer i;
 begin
   #200 csn=0;
   for(i=63;i>=0;i=i-1) begin #10 sclk=0;si=tx[i]; #10 rx[i]=so;sclk=1;end
   #10 csn=1;#500;
 end
 endtask
 reg [15:0] words[0:249];
 task read(input integer n);
 integer i;
 begin
   #3300;
   if(data!==3'bzzz)$fatal(1,"not idle");
   for(i=0;i<n;i=i+1)begin
      #6.25 ck=0;#6.25 ck=1;
      if(i>=16 && (i<24 || words[2]==16'hdce5) && i<1976 && (^data)!==0)$fatal(1,"parity");
      words[i/8][2*(i%8)+:2]=data[1:0];
   end
 end
 endtask
 integer i,j,b;
 reg [15:0] crc;
 initial begin
   #4000;
   command(64'h3003000000000000);
   #1300000;
   for(b=0;b<2;b=b+1)begin
      csn=0;
      for(i=0;i<520;i=i+1)begin
        for(j=7;j>=0;j=j-1) begin #10 sclk=0;si=i ? 1 : (8'h31>>j)&1; #10 rx[j]=so;sclk=1;end
        if(i==3 && rx[7:0]!==8'hd3)$fatal(1,"not ready");
        if(i==4 && rx[7:0]!==b)$fatal(1,"bad bank");
        if(i>=8 && rx[7:0]!==(((i-8)^((i-8)>>8)^b)&255))$fatal(1,"ramp %d %h",i,rx[7:0]);
      end
      #10 csn=1; #400;
   end
   command(64'h3000000000000000);
   command(64'he600000000000000);
   if(rx[55:16]!==40'hc3e6574901)$fatal(1,"spi %h",rx);
   read(2000); if(words[2]!==16'h315a)$fatal(1,"empty");
   command(64'he700000000119900);
   #520000;
   read(1000);
   for(b=0;b<2;b=b+1)begin
     read(2000);
     if(words[2]!==16'hdce5 || words[3]!==b || words[5]!==16'h1199)$fatal(1,"header %h %h %h",words[2],words[3],words[5]);
     crc=16'hffff;
     for(i=0;i<240;i=i+1)begin
       if(words[7+i]!=={b[7:0],i[7:0]})$fatal(1,"word %d %h",i,words[7+i]);
       crc=crc^words[7+i];
       for(j=0;j<16;j=j+1)crc=(crc>>1)^(crc[0]?16'ha001:0);
     end
     if(crc!==words[6])$fatal(1,"CRC");
     #480000;
   end
   command(64'he700000000220a00);
   #4050000;
   for(i=0;i<10;i=i+1)begin
     if(i==8) #400000;
     read(2000);
     if(words[2]!==16'hdce5)$fatal(1,"unexpected empty %d",i);
     if(words[5]==16'h220a && (words[7]!==16'h0004 || words[246]!==16'h0004))$fatal(1,"DC IQ %h %h",words[7],words[246]);
   end
   if(words[3]<=18)$fatal(1,"gap not counted");
   $display("PASS IQ SPI, CRC, burst restart, sample ordering, DC gain, FIFO overflow");$finish;
 end
endmodule
