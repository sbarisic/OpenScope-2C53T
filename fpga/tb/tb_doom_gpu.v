module tb;
  reg clk=1, cs=1, mosi=0;
  wire miso;
  doom_gpu dut(clk,cs,mosi,miso);
  reg [7:0] tex[0:4095], lut[0:2047];
  reg [31:0] sum;
  integer i,k;
  task automatic exchange(input [7:0] data, input [7:0] expected, input integer source);
    integer b;
    reg [7:0] got;
    begin
      for(b=7;b>=0;b=b-1) begin
        #8 clk=0; mosi=data[b]; #8 got[b]=miso; clk=1;
        if(source!=2) sum=(sum<<1)^((sum[31]^(source?expected[b]:data[b]))?32'h04c11db7:0);
      end
      if((source!=0 || dut.field>=2) && got!==expected) $fatal(1,"got %h expected %h op %x phase %d",got,expected,dut.op,dut.phase);
    end
  endtask
  task automatic packet(input [7:0] op,input [15:0] base,input [31:0] start,delta,input integer n);
    integer j,idx;
    reg [31:0] p;
    reg [7:0] v;
    begin
      #50 cs=0; sum='1;
      exchange(op,0,0); exchange(8'hb1,0,0);
      exchange(base>>8,0,0);exchange(base,0,0);
      for(j=3;j>=0;j=j-1) exchange(start>>(8*j),0,0);
      for(j=3;j>=0;j=j-1) exchange(delta>>(8*j),0,0);
      exchange(n>>8,0,0);exchange(n,0,0); p=start;
      for(j=0;j<n;j=j+1) begin
        case(op)
          'hd1: exchange(tex[base+j],0,0);
          'hd2: exchange(lut[base+j],0,0);
          'hd0: exchange(0,'ha7,1);
          default: begin
            idx=op=='hd4 ? (((p>>4)&4032)|(p>>26)):((base&3968)|(p>>25));
            v=lut[((base>>12)*256)+tex[idx]];
            exchange(0,v,1);p=p+delta;
          end
        endcase
        if(j==3) #101;
      end
      for(j=3;j>=0;j=j-1) exchange(0,sum>>(8*j),2);
      #25 cs=1; #10;
      if(miso!==1'bz) $fatal(1,"MISO not released");
    end
  endtask
  initial begin
    #20 cs=0; exchange('hd3,0,0); #10 cs=1;
    packet('hd0,0,0,0,1);
    for(i=0;i<4096;i=i+1) tex[i]=$random;
    for(i=0;i<2048;i=i+1) lut[i]=$random;
    for(i=0;i<4096;i=i+256) packet('hd1,i,0,0,256);
    for(i=0;i<2048;i=i+256) packet('hd2,i,0,0,256);
    packet('hd3,0,0,-1,1);
    packet('hd4,0,-1,-1,320);
    for(k=0;k<100;k=k+1) packet(k%2?'hd3:'hd4,$random&16'h7f80,$random,$random,k*5);
    $display("PASS 100 random draws, all slots, stalled clock, abort, CRC");$finish;
  end
endmodule
