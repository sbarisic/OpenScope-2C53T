    // E7 <phase increment (BE)> <session> <test:1 shift:2 divisor:5>
    // E6 reads signature. No scope acquisition commands can arm this receiver.
    // Keep the instrument boot test and raw CH1 capture on an independent
    // dual-clock RAM. 0x30 selects stopped, ADC or the memory test ramp.
    reg enabled=0,pattern=0,rd_bank=0,ready_spi=0;
    reg [1:0] published=0,released=0,ps1=0,ps2=0,rs1=0,rs2=0;
    reg [1:0] enable_sync=0;
    reg [7:0] capture_mem[0:1023];
    reg [8:0] index=0;
    reg [7:0] block_no=0;
    reg [3:0] dec=0;
    reg [7:0] tag[0:1];
    wire bank=block_no[0];
    always @(posedge osc) begin
        enable_sync<={enable_sync[0],enabled};
        rs1<=released;rs2<=rs1;
        if(!enable_sync[1])begin
            index<=0;block_no<=0;published<=0;dec<=0;
        end else if(adc_q)begin
            dec<=dec==11 ? 0:dec+1'b1;
            if(dec==11 && published[bank]==rs2[bank])begin
                capture_mem[{bank,index}]<=pattern ? index[7:0]^{7'd0,index[8]}^block_no : sample;
                index<=index+1'b1;
                if(index==511)begin
                    tag[bank]<=block_no;
                    published[bank]<=!published[bank];
                    block_no<=block_no+1'b1;
                end
            end
        end
    end
    reg [7:0] raw=0;
    wire [12:0] fetch=bitno+3;
    always @(posedge sclk) begin
        ps1<=published;ps2<=ps1;
        raw<=capture_mem[{rd_bank,fetch[11:3]-9'd8}];
        if(!csn && bitno==7) ready_spi<=ps2[rd_bank]!=released[rd_bank];
        if(!csn && bitno==15 && op==8'h30)begin
            enabled<=si;pattern<=rx[0];
            if(!si)begin released<=0;rd_bank<=0;end
        end
        if(!csn && bitno==4159 && op==8'h31 && enabled && ready_spi)begin
            released[rd_bank]<=!released[rd_bank];rd_bank<=!rd_bank;
        end
    end
    reg [7:0] answer=0;
    reg outbit=0;
    wire [12:0] pick=bitno+2;
    wire [12:0] nextbit=bitno+1;
    always @(posedge sclk) begin
        if(pick[12:3]==1) answer<=8'hc3;
        else if(pick[12:3]==2) answer<=op;
        else if(op==8'h31)begin
            case(pick[12:3])
              3:answer<=ready_spi ? 8'hd3:0;
              4:answer<=tag[rd_bank];
              5,6,7:answer<=0;
              default:answer<=raw;
            endcase
        end else if(op==8'h0e)begin
            case(pick[12:3])
              3:answer<=8'ha5;
              14:answer<=8'h53;
              15,17,19:answer<=1;
              16:answer<=8'hca;
              18:answer<=8'hd2;
              32:answer<=8'hbb;
              default:answer<=0;
            endcase
        end else if(op==8'he6) case(pick[12:3])
          1:answer<=8'hc3;
          2:answer<=op;
          3:answer<=8'h57;
          4:answer<=8'h49;
          5:answer<=8'h01;
          6:answer<=mailbox[15:8];
          7:answer<=mailbox[7:0];
          default:answer<=0;
        endcase
        else answer<=0;
        outbit<=answer[~nextbit[2:0]];
    end
    assign so=csn ? 1'b1 : outbit;
    assign drdy_n=published==rs2;

    wire run=cfg[4:0]>=10 && cfg[4:0]<=25;
    reg [4:0] div=0;
    wire latch=adc_q && div==cfg[4:0]-1'b1 && run;
    always @(posedge osc)
        if(change || !run) div<=0;
        else if(adc_q) div<=latch ? 0 : div+1'b1;
    wire [7:0] iv,qv;
    wire valid;
    iq_cic i_filter(osc,adc_q,latch,cfg[6:5],realpart,iv,valid);
    iq_cic q_filter(osc,adc_q,latch,cfg[6:5],product,qv,);

    // Independent producer, 16 banks. A busy bank loses exactly 240 samples
    // and still advances the source sequence. Publish metadata last.
    reg [15:0] mem[0:2047];
    reg [7:0] pub=0,taken=0,t1=0,t2=0;
    reg [2:0] wb=0,rb=0;
    reg [7:0] col=0;
    reg [15:0] seq=0;
    reg [2:0] warm=0;
    reg skip=0;
    reg [4:0] finish=0;
    wire drop=col==0 ? pub[wb]!=t2[wb] : skip;
    wire [15:0] datum=cfg[7] ? {seq[7:0],col} : {qv,iv};
    // Reflected CRC-16, initial FFFF. Shift in LSB first on each word.
    reg [15:0] crc=16'hffff;
    reg [4:0] bits=0;
    wire [15:0] step=(crc>>1)^(crc[0]?16'ha001:16'h0);
    reg [10:0] wa=0;
    reg [15:0] wd=0;
    reg we=0;
    always @(posedge osc) if(we) mem[wa]<=wd;
    always @(posedge osc) begin
        we<=0;
        t1<=taken; t2<=t1;
        if(bits!=0) begin bits<=bits-1'b1;crc<=step;end
        if(change) begin col<=0; warm<=0; seq<=0; finish<=0;bits<=0;end
        else if(finish!=0) begin
            finish<=finish-1'b1;
            if(!skip) case(finish)
                4:begin wa<={wb,8'd0};wd<=seq;we<=1;end
                3:begin wa<={wb,8'd1};wd<=~seq;we<=1;end
                2:begin wa<={wb,8'd2};wd<=cfg[15:0];we<=1;end
                1:begin
                    wa<={wb,8'd3};wd<=crc;we<=1;
                    pub[wb]<=!pub[wb];wb<=wb+1'b1;
                end
            endcase
            if(finish==1) seq<=seq+1'b1;
        end else if(valid && run) begin
            if(warm!=7) warm<=warm+1'b1;
            else begin
                skip<=drop;
                if(!drop) begin wa<={wb,col+8'd4};wd<=datum;we<=1;end
                crc<=(col==0 ? 16'hffff:crc)^datum;
                bits<=16;
                if(col==239) begin finish<=18;col<=0;end
                else col<=col+1'b1;
            end
        end
    end

    // Link gap detector from triple. Only TCK is an input. TDO/TDI/TMS
    // release on every gap, even if a read was interrupted.
    reg [2:0] link_sample=0;
    reg [7:0] quiet=255;
    reg link_reset=0;
    always @(posedge clkoutd) begin
        link_sample<={link_sample[1:0],link_clk};
        if(link_sample[2]!=link_sample[1]) quiet<=0;
        else if(!(&quiet)) quiet<=quiet+1'b1;
        link_reset<=quiet[7:4]==8;
    end
    reg [10:0] count=0;
    reg link_active=0;
    always @(negedge link_clk or posedge link_reset)
        if(link_reset) begin count<=0; link_active<=0; end
        else begin count<=count+1'b1; link_active<=1;end

    reg [15:0] p1=0,p2=0,rd,shift;
    reg ready=0;
    wire [7:0] addr=count[10:3]-8'd2-(count[2:0]==0);
    always @(posedge link_clk) rd<=mem[{rb,addr}];
    always @(negedge link_clk) begin
        p1<=pub;p2<=p1;
        if(count==7) ready<=p2[rb]!=taken[rb];

        if(count[2:0]==0) begin
            if(count==16) shift<=ready ? 16'hdce5 : 16'h315a;
            else shift<=rd;
        end else shift<=shift>>2;
        if(count==1980 && ready) begin
            taken[rb]<=!taken[rb];rb<=rb+1'b1;
        end
    end
    assign link_d0=link_active ? shift[0]:1'bz;
    assign link_d1=link_active ? shift[1]:1'bz;
    assign link_d2=link_active ? ^shift[1:0]:1'bz;
endmodule

// Third-order CIC. At R<=25 the full-scale gain fits 27 signed bits.
// Compute the three comb differences two bits per tick in 14 ticks.
module iq_cic(input wire clk,en,latch,input wire [1:0] gain,
    input wire signed [13:0] value,output reg [7:0] result,output reg valid);
    reg [27:0] a=0,b=0,c=0,s=0,d0=0,d1=0,d2=0,z=0;
    reg [3:0] left=0;
    reg [2:0] carry=0;
    wire [2:0] r0={1'b0,s[1:0]}+{1'b0,~d0[1:0]}+carry[0];
    wire [2:0] r1={1'b0,r0[1:0]}+{1'b0,~d1[1:0]}+carry[1];
    wire [2:0] r2={1'b0,r1[1:0]}+{1'b0,~d2[1:0]}+carry[2];
    wire signed [16:0] scaled=$signed(z[27:11]) >>> {~gain,1'b0};
    reg done=0;
    initial valid=0;
    always @(posedge clk) begin
        if(en) begin a<=a+{{14{value[13]}},value}; b<=b+a; c<=c+b;end
        done<=left==1;
        valid<=done;
        result<=(&scaled[16:7] || !(|scaled[16:7])) ? scaled[7:0] :
            scaled[16] ? 8'h80 : 8'h7f;
        if(latch) begin left<=14;s<=c;carry<=7;end
        else if(left!=0) begin
            left<=left-1'b1;s<=s>>2;
            carry<={r2[2],r1[2],r0[2]};
            d0<={s[1:0],d0[27:2]};d1<={r0[1:0],d1[27:2]};
            d2<={r1[1:0],d2[27:2]};z<={r2[1:0],z[27:2]};
        end
    end
endmodule
`default_nettype wire
