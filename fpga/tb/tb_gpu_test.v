module tb;
reg sclk=1, csn=0, si=0;
wire so;
gpu_test dut(.*);
reg [15:0] got;
integer i,p,j,x,y,d,want;
task word(input [15:0] data);
    integer k;
    begin
        for(k=15;k>=0;k=k-1) begin
            #8 sclk=0; si=data[k]; #7 got[k]=so; #1 sclk=1;
        end
    end
endtask
task stripe(input integer pattern,row,n);
    begin
        #10 csn=1; #20 csn=0;
        word('h4701);
        word(pattern*256+row); if(got!=='h4751) $fatal(1,"id %h",got);
        word(17); if(got!==1) $fatal(1,"version");
        word(0); if(got!==(pattern*256+row)) $fatal(1,"echo");
        for(j=0;j<n;j=j+1) begin
            word(0);
            x=j%320; y=row+j/320; d=(x-17)&255;
            case(pattern)
            0:want='hf800;
            1:want='h07e0;
            2:want=31;
            3:want=((x&32)?'hf800:0)|((x&64)?'h7e0:0)|((x&128)?31:0);
            4:want=((x^y)&8)?65535:0;
            5:want=(x/16)*2048+(y/4)*32+(((x^y)/8)&31);
            6:want=(!x||!y||x==319||y==239)?65535:((x*128+(y%128))^((y/128)*32768));
            7:want=(d==y||d==y+1)?65535:(d/8)*2048+(y/4)*32+((d^y)/8);
            endcase
            if(got!==want[15:0]) $fatal(1,"pat %d pixel %d,%d %h vs %h",pattern,x,y,got,want);
        end
    end
endtask
initial begin
    stripe(5,0,1);
    repeat(7) begin #8 sclk=0; #8 sclk=1; end
    for(p=0;p<8;p=p+1) stripe(p,215,641);
    for(i=0;i<240;i=i+16) stripe(6,i,5120);
    stripe(7,0,38400);stripe(7,120,38400);
    stripe(5,0,76800);
    $display("PASS GPU SPI patterns"); $finish;
end
endmodule
