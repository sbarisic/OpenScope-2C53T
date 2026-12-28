module tb;
reg sclk=1,csn=0,si=0;
wire so;
gpu_test dut(.*);
reg [15:0] got;
reg [15:0] data[0:319],check,want;
integer i;
task word(input [15:0] value);
    integer k;
    begin
        for(k=15;k>=0;k=k-1) begin
            #8 sclk=0;si=value[k];#7 got[k]=so;#1 sclk=1;
        end
    end
endtask
task start(input integer y,checksum);
    begin
        #10 csn=1;#30 csn=0;
        word('h4704);word(y);if(got!=='h4751) $fatal(1,"id");
        word(0);
        if(y==1 && got!==16'h0800) $fatal(1,"status %h",got);
        word(checksum); if(got!==(y[15:0]|16'h9800)) $fatal(1,"echo");
    end
endtask
task draw(input integer row);
    integer j;
    begin
        check=0;
        for(i=0;i<320;i=i+1) begin
            check=check^data[i];
            for(j=0;j<16;j=j+1) check=(check<<1)^(check[15]?16'h1021:0);
        end
        start(row,check);
        for(i=0;i<320;i=i+1) begin
            word(data[i]);
            if(row==1) begin
                want=16'h001f;
                if(i>=40 && i<120) want=16'hf800;
                if(i>=120 && i<136) want=(i&1)?16'h07e0:16'h03e0;
                if(i>=136 && i<140) want=16'h780f;
                if(i==140) want=16'hffee;
                if(i==141) want=16'h9090;
                if(i==142 || i==143) want=16'hffff;
                if(i==144 || i==145) want=16'haaaa;
                if(i>=146 && i<151) want=16'h2004+(i-146)*16'h081f;
                if(got!==want) $fatal(1,"pixel %d %h want %h",i,got,want);
            end
        end
    end
endtask
// A partial header must never let a later read recover the previous
// transaction's ACK. A stray clock after the last bit invalidates it too.
task edge_count(input integer n);
    integer bitno;
    begin
        for(bitno=0;bitno<n;bitno=bitno+1) begin
            #8 sclk=0;si=bitno<16?((16'h4704>>(15-bitno))&1):0;#8 sclk=1;
        end
    end
endtask
task verify_abort(input integer n,input integer excess);
    integer j;
    begin
        start(22,0);
        for(j=0;j<320;j=j+1) word(0);
        if(!excess) begin #10 csn=1;#30 csn=0;end
        edge_count(n);
        #10 csn=1;#30 csn=0;
        word('h4703);word(0);word(0);
        if(n==0 && got!==16'h0816) $fatal(1,"lost ACK %h",got);
        if(n!=0 && got[11]!==0) $fatal(1,"stale ACK %h after %d clocks excess %d",got,n,excess);
    end
endtask
integer n;
initial begin
    for(i=0;i<320;i=i+1) data[i]=0;
    data[0]='h8000;data[1]=319;data[2]=0;data[3]=31;
    data[4]='h2000;data[5]=12;data[6]='haaaa;
    data[24]='h8028;data[25]=119;data[26]=400;data[27]='hf800;
    data[32]='h8028;data[33]=119;data[34]=100;data[35]='hffff;
    data[40]='h9078;data[41]=135+(12<<9);data[42]=100;data[43]='h07e0;
    data[44]='he088;data[45]=139;data[46]=100;data[47]='hf800;
    data[48]='h1000;data[49]=0;data[50]='h1234;
    data[52]='h3000;data[53]=4;data[54]='hffee;
    data[56]='h3000;data[57]=3;data[58]='h9090;
    data[60]='h848c;data[61]=141;data[62]=300;
    data[64]='h6000;data[66]='hfffe;
    data[68]='h828e;data[69]=145;data[70]=40;data[71]='hffff;
    data[72]='h808e;data[73]=145;data[74]=37;data[75]='haaaa;
    // +1 red, +1 green and -1 blue per pixel.
    data[76]='h5000;data[77]='h0800;data[78]='h0400;data[79]='hf800;
    data[80]='h8092;data[81]='h8096;data[82]=100;data[83]='h2004;
    draw(0);draw(1);
    start(2,1);for(i=0;i<320;i=i+1) word(0);
    #1 if(dut.result!==8) $fatal(1,"checksum");
    data[1]=400;draw(3);
    #1 if(dut.result!==2) $fatal(1,"bounds");
    data[1]=319;data[4]='h8000;draw(4);
    #1 if(!dut.result[0]) $fatal(1,"overlap");
    data[4]='h2000;data[316]='h3000;draw(5);
    #1 if(dut.result!==4) $fatal(1,"drain slot");
    data[316]=0;draw(6);
    start(7,check);
    for(i=0;i<320;i=i+1) word(i==26?data[27]:i==27?data[26]:data[i]);
    #1 if(!dut.result[3]) $fatal(1,"swapped words");
    start(8,0);word(0);
    #10 csn=1;#30 csn=0;
    word('h4704);word(9);word(0);
    if(got[11]!==0) $fatal(1,"partial row was acknowledged");
    word(0);for(i=0;i<321;i=i+1) word(0);
    #10 csn=1;#30 csn=0;
    word('h4704);word(10);word(0);
    if(got[11]!==0) $fatal(1,"overlong row was acknowledged");
    for(n=0;n<65;n=n+1) verify_abort(n,0);
    for(n=1;n<18;n=n+1) verify_abort(n,1);
    // Last texel of each page, ramps 7..0 in descending order.
    for(n=0;n<4;n=n+1) begin
        for(i=0;i<320;i=i+1) data[i]=0;
        data[0]='h1000;data[1]=256*n+255;data[2]=(n+12)<<12;
        for(i=0;i<8;i=i+1) begin
            data[4+4*i]='h3100;data[5+4*i]=16*i+12+n;
            data[6+4*i]='hc000+16*i+12+n;
        end
        draw(24);
        for(i=0;i<320;i=i+1) data[i]=0;
        data[0]='h7000;data[1]=n;data[2]=1792;data[3]='hff00;
        data[4]='h4000;data[5]=31<<8;data[7]=31<<8;
        data[8]='h8400;data[9]=7;data[10]=500;
        draw(25);
        start(26,0);
        for(i=0;i<320;i=i+1) begin
            word(0);
            if(i<8 && got!==('hc000+16*(7-i)+12+n))
                $fatal(1,"page %d pixel %d returned %h",n,i,got);
        end
    end
    // Page 3, texel F. A -8 gradient crosses ramp 7 to 6 at x=1.
    // The following masked span covers odd pixels only, leaving the others.
    for(i=0;i<320;i=i+1) data[i]=0;
    data[0]='h7203;data[1]=31<<8;data[3]=(56<<10)+(31<<5)+24;
    data[4]='h8400;data[5]=7;data[6]=600;
    data[8]='h7303;data[9]=31<<8;data[11]=(8<<10)+(31<<5);
    data[12]='h8c00;data[13]=7;data[14]=700;
    draw(27);start(28,0);
    for(i=0;i<320;i=i+1) begin
        word(0);
        if(i<8 && got!==(i[0]?'hc01f:i==0?'hc07f:'hc06f))
            $fatal(1,"compact material pixel %d returned %h",i,got);
    end
    $display("PASS span engine");$finish;
end
endmodule
