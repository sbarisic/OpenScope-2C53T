// Standalone CH1 receiver. Same physical ADC and CS workaround as cap3_top.
// SPI mode 3, high byte first on commands. D0 identity, D1 tune (step32,
// generation8, mode8), D2 pop. Mode 0 stops, 1 receives, 2 tests the FIFO.
// Mode 5 selects 250 kIQ/s for FM. D0 byte 5 advertises the wide mode
// while retaining the legacy five-byte identity for rolling upgrades.
// PC0 low means a whole bank exists. Only a complete D2 releases a bank.
`default_nettype none
module sdr_top(input wire sclk,si,csn,osc,ior1b,iob7b,
    input wire [7:0] adc2_d,adc_d, output wire so,drdy_n,ior1a,adc_clk);
    wire csn_r;
`ifdef SIM_BEHAV
    assign csn_r=csn;
`else
    LUT1 #(.INIT(2'b10)) u_cs (.I0(csn),.F(csn_r));
`endif
    reg adc_q=0;
    always @(posedge osc) adc_q<=!adc_q;
`ifdef SIM_BEHAV
    assign ior1a=!adc_q;
    assign adc_clk=adc_q;
`else
    // Keep M73's antiphase converter clocks. The packer injects the stock
    // parameters into this PLL. Re-align the /10 counter to the 25 MHz domain.
    wire clkoutd;
    rPLL #(.FCLKIN("25.0"),.IDIV_SEL(0),.FBDIV_SEL(1),.ODIV_SEL(8)) u_pll (
        .CLKIN(osc),.CLKFB(1'b0),.RESET(1'b0),.RESET_P(1'b0),
        .CLKOUTD(clkoutd),.FBDSEL(),.IDSEL(),.ODSEL(),.PSDA(),.DUTYDA(),.FDLY());
    reg [2:0] qs=0;
    reg [3:0] ec=0;
    reg enc=0, p=0, n=1;
    always @(posedge clkoutd) begin
        qs<={qs[1:0],adc_q};
        ec<=(qs[1]&&!qs[2]&&ec>1&&ec!=9) ? 4'd1 : ec==9 ? 4'd0 : ec+1'b1;
        enc<=ec>5||ec==0;
        p<=enc; n<=!enc;
    end
    ODDR u_enc2 (.D0(p),.D1(p),.TX(1'b0),.CLK(clkoutd),.Q0(adc_clk),.Q1());
    ODDR u_enc1 (.D0(n),.D1(n),.TX(1'b0),.CLK(clkoutd),.Q0(ior1a),.Q1());
`endif
    reg [12:0] bitno=0;
    reg [7:0] op=0;
    reg [47:0] rx=0, mailbox=0;
    reg req=0;
    always @(posedge sclk or posedge csn_r)
        if(csn_r) bitno<=0; else bitno<=bitno+1'b1;
    // Bundled data remain stable for the entire transaction and at least
    // 10 us before the next tune. An aborted command cannot change state.
    always @(posedge sclk) if(!csn) begin
        rx<={rx[46:0],si};
        if(bitno==7) op<={rx[6:0],si};
        if(bitno==55 && op==8'hd1) begin
            mailbox<={rx[46:0],si}; req<=!req;
        end
    end
    reg [2:0] sync=0;
    reg [47:0] cfg=0;
    wire change=sync[2]!=sync[1];
    always @(posedge osc) begin
        sync<={sync[1:0],req};
        if(change) cfg<=mailbox;
    end
    reg [7:0] sample=128;
    reg [31:0] phase=0;
    always @(posedge osc) begin
        if(adc_q) sample<={ior1b,adc2_d[6:0]};
        if(change) phase<=0;
        else if(adc_q) phase<=phase+cfg[47:16];
    end
    function signed [5:0] wave;
        input [7:0] pos;
        begin case(pos)
            8'd0: wave = 6'd31;
            8'd1: wave = 6'd31;
            8'd2: wave = 6'd31;
            8'd3: wave = 6'd31;
            8'd4: wave = 6'd31;
            8'd5: wave = 6'd31;
            8'd6: wave = 6'd31;
            8'd7: wave = 6'd31;
            8'd8: wave = 6'd30;
            8'd9: wave = 6'd30;
            8'd10: wave = 6'd30;
            8'd11: wave = 6'd30;
            8'd12: wave = 6'd30;
            8'd13: wave = 6'd29;
            8'd14: wave = 6'd29;
            8'd15: wave = 6'd29;
            8'd16: wave = 6'd29;
            8'd17: wave = 6'd28;
            8'd18: wave = 6'd28;
            8'd19: wave = 6'd28;
            8'd20: wave = 6'd27;
            8'd21: wave = 6'd27;
            8'd22: wave = 6'd27;
            8'd23: wave = 6'd26;
            8'd24: wave = 6'd26;
            8'd25: wave = 6'd25;
            8'd26: wave = 6'd25;
            8'd27: wave = 6'd24;
            8'd28: wave = 6'd24;
            8'd29: wave = 6'd23;
            8'd30: wave = 6'd23;
            8'd31: wave = 6'd22;
            8'd32: wave = 6'd22;
            8'd33: wave = 6'd21;
            8'd34: wave = 6'd21;
            8'd35: wave = 6'd20;
            8'd36: wave = 6'd20;
            8'd37: wave = 6'd19;
            8'd38: wave = 6'd18;
            8'd39: wave = 6'd18;
            8'd40: wave = 6'd17;
            8'd41: wave = 6'd17;
            8'd42: wave = 6'd16;
            8'd43: wave = 6'd15;
            8'd44: wave = 6'd15;
            8'd45: wave = 6'd14;
            8'd46: wave = 6'd13;
            8'd47: wave = 6'd13;
            8'd48: wave = 6'd12;
            8'd49: wave = 6'd11;
            8'd50: wave = 6'd10;
            8'd51: wave = 6'd10;
            8'd52: wave = 6'd9;
            8'd53: wave = 6'd8;
            8'd54: wave = 6'd8;
            8'd55: wave = 6'd7;
            8'd56: wave = 6'd6;
            8'd57: wave = 6'd5;
            8'd58: wave = 6'd5;
            8'd59: wave = 6'd4;
            8'd60: wave = 6'd3;
            8'd61: wave = 6'd2;
            8'd62: wave = 6'd2;
            8'd63: wave = 6'd1;
            8'd64: wave = 6'd0;
            8'd65: wave = 6'd63;
            8'd66: wave = 6'd62;
            8'd67: wave = 6'd62;
            8'd68: wave = 6'd61;
            8'd69: wave = 6'd60;
            8'd70: wave = 6'd59;
            8'd71: wave = 6'd59;
            8'd72: wave = 6'd58;
            8'd73: wave = 6'd57;
            8'd74: wave = 6'd56;
            8'd75: wave = 6'd56;
            8'd76: wave = 6'd55;
            8'd77: wave = 6'd54;
            8'd78: wave = 6'd54;
            8'd79: wave = 6'd53;
            8'd80: wave = 6'd52;
            8'd81: wave = 6'd51;
            8'd82: wave = 6'd51;
            8'd83: wave = 6'd50;
            8'd84: wave = 6'd49;
            8'd85: wave = 6'd49;
            8'd86: wave = 6'd48;
            8'd87: wave = 6'd47;
            8'd88: wave = 6'd47;
            8'd89: wave = 6'd46;
            8'd90: wave = 6'd46;
            8'd91: wave = 6'd45;
            8'd92: wave = 6'd44;
            8'd93: wave = 6'd44;
            8'd94: wave = 6'd43;
            8'd95: wave = 6'd43;
            8'd96: wave = 6'd42;
            8'd97: wave = 6'd42;
            8'd98: wave = 6'd41;
            8'd99: wave = 6'd41;
            8'd100: wave = 6'd40;
            8'd101: wave = 6'd40;
            8'd102: wave = 6'd39;
            8'd103: wave = 6'd39;
            8'd104: wave = 6'd38;
            8'd105: wave = 6'd38;
            8'd106: wave = 6'd37;
            8'd107: wave = 6'd37;
            8'd108: wave = 6'd37;
            8'd109: wave = 6'd36;
            8'd110: wave = 6'd36;
            8'd111: wave = 6'd36;
            8'd112: wave = 6'd35;
            8'd113: wave = 6'd35;
            8'd114: wave = 6'd35;
            8'd115: wave = 6'd35;
            8'd116: wave = 6'd34;
            8'd117: wave = 6'd34;
            8'd118: wave = 6'd34;
            8'd119: wave = 6'd34;
            8'd120: wave = 6'd34;
            8'd121: wave = 6'd33;
            8'd122: wave = 6'd33;
            8'd123: wave = 6'd33;
            8'd124: wave = 6'd33;
            8'd125: wave = 6'd33;
            8'd126: wave = 6'd33;
            8'd127: wave = 6'd33;
            8'd128: wave = 6'd33;
            8'd129: wave = 6'd33;
            8'd130: wave = 6'd33;
            8'd131: wave = 6'd33;
            8'd132: wave = 6'd33;
            8'd133: wave = 6'd33;
            8'd134: wave = 6'd33;
            8'd135: wave = 6'd33;
            8'd136: wave = 6'd34;
            8'd137: wave = 6'd34;
            8'd138: wave = 6'd34;
            8'd139: wave = 6'd34;
            8'd140: wave = 6'd34;
            8'd141: wave = 6'd35;
            8'd142: wave = 6'd35;
            8'd143: wave = 6'd35;
            8'd144: wave = 6'd35;
            8'd145: wave = 6'd36;
            8'd146: wave = 6'd36;
            8'd147: wave = 6'd36;
            8'd148: wave = 6'd37;
            8'd149: wave = 6'd37;
            8'd150: wave = 6'd37;
            8'd151: wave = 6'd38;
            8'd152: wave = 6'd38;
            8'd153: wave = 6'd39;
            8'd154: wave = 6'd39;
            8'd155: wave = 6'd40;
            8'd156: wave = 6'd40;
            8'd157: wave = 6'd41;
            8'd158: wave = 6'd41;
            8'd159: wave = 6'd42;
            8'd160: wave = 6'd42;
            8'd161: wave = 6'd43;
            8'd162: wave = 6'd43;
            8'd163: wave = 6'd44;
            8'd164: wave = 6'd44;
            8'd165: wave = 6'd45;
            8'd166: wave = 6'd46;
            8'd167: wave = 6'd46;
            8'd168: wave = 6'd47;
            8'd169: wave = 6'd47;
            8'd170: wave = 6'd48;
            8'd171: wave = 6'd49;
            8'd172: wave = 6'd49;
            8'd173: wave = 6'd50;
            8'd174: wave = 6'd51;
            8'd175: wave = 6'd51;
            8'd176: wave = 6'd52;
            8'd177: wave = 6'd53;
            8'd178: wave = 6'd54;
            8'd179: wave = 6'd54;
            8'd180: wave = 6'd55;
            8'd181: wave = 6'd56;
            8'd182: wave = 6'd56;
            8'd183: wave = 6'd57;
            8'd184: wave = 6'd58;
            8'd185: wave = 6'd59;
            8'd186: wave = 6'd59;
            8'd187: wave = 6'd60;
            8'd188: wave = 6'd61;
            8'd189: wave = 6'd62;
            8'd190: wave = 6'd62;
            8'd191: wave = 6'd63;
            8'd192: wave = 6'd0;
            8'd193: wave = 6'd1;
            8'd194: wave = 6'd2;
            8'd195: wave = 6'd2;
            8'd196: wave = 6'd3;
            8'd197: wave = 6'd4;
            8'd198: wave = 6'd5;
            8'd199: wave = 6'd5;
            8'd200: wave = 6'd6;
            8'd201: wave = 6'd7;
            8'd202: wave = 6'd8;
            8'd203: wave = 6'd8;
            8'd204: wave = 6'd9;
            8'd205: wave = 6'd10;
            8'd206: wave = 6'd10;
            8'd207: wave = 6'd11;
            8'd208: wave = 6'd12;
            8'd209: wave = 6'd13;
            8'd210: wave = 6'd13;
            8'd211: wave = 6'd14;
            8'd212: wave = 6'd15;
            8'd213: wave = 6'd15;
            8'd214: wave = 6'd16;
            8'd215: wave = 6'd17;
            8'd216: wave = 6'd17;
            8'd217: wave = 6'd18;
            8'd218: wave = 6'd18;
            8'd219: wave = 6'd19;
            8'd220: wave = 6'd20;
            8'd221: wave = 6'd20;
            8'd222: wave = 6'd21;
            8'd223: wave = 6'd21;
            8'd224: wave = 6'd22;
            8'd225: wave = 6'd22;
            8'd226: wave = 6'd23;
            8'd227: wave = 6'd23;
            8'd228: wave = 6'd24;
            8'd229: wave = 6'd24;
            8'd230: wave = 6'd25;
            8'd231: wave = 6'd25;
            8'd232: wave = 6'd26;
            8'd233: wave = 6'd26;
            8'd234: wave = 6'd27;
            8'd235: wave = 6'd27;
            8'd236: wave = 6'd27;
            8'd237: wave = 6'd28;
            8'd238: wave = 6'd28;
            8'd239: wave = 6'd28;
            8'd240: wave = 6'd29;
            8'd241: wave = 6'd29;
            8'd242: wave = 6'd29;
            8'd243: wave = 6'd29;
            8'd244: wave = 6'd30;
            8'd245: wave = 6'd30;
            8'd246: wave = 6'd30;
            8'd247: wave = 6'd30;
            8'd248: wave = 6'd30;
            8'd249: wave = 6'd31;
            8'd250: wave = 6'd31;
            8'd251: wave = 6'd31;
            8'd252: wave = 6'd31;
            8'd253: wave = 6'd31;
            8'd254: wave = 6'd31;
            8'd255: wave = 6'd31;
        endcase end
    endfunction
    // Share one signed multiplier. I then Q on successive oscillator ticks.
    reg signed [5:0] coeff=0;
    reg signed [7:0] x=0;
    reg signed [13:0] product=0, realpart=0;
    always @(posedge osc) begin
        coeff<=wave(phase[31:24]+(adc_q ? 8'd64 : 8'd0));
        x<=sample^8'h80;
        product<=x*coeff;
        realpart<=product;
    end
    reg [6:0] div=0;
    // Both rates divide the same 12.5 MHz sample clock. Mode changes
    // restart the decimator and discard the first seven outputs below.
    wire latch=adc_q && div==(cfg[2] ? 7'd49 : 7'd124);
    always @(posedge osc) if(change || !cfg[1:0]) div<=0;
        else if(adc_q) div<=latch ? 7'd0 : div+1'b1;
    wire [15:0] iv,qv;
    wire valid;
    sdr_cic i_filter(osc,adc_q,latch,cfg[2],realpart,iv,valid);
    sdr_cic q_filter(osc,adc_q,latch,cfg[2],product,qv,);
    // Four 512-byte banks. Toggle ownership independently. A producer
    // facing an occupied bank drops a WHOLE block and advances its sequence.
    reg [3:0] pub=0, taken=0, t1=0,t2=0;
    reg [1:0] wb=0, rb=0;
    reg [6:0] col=0;
    reg [22:0] seq=0;
    reg [2:0] warm=0;
    reg clip=0, skip=0;
    reg [31:0] mem[0:511];
    wire busy=pub[wb]!=t2[wb];
    wire drop=col==0 ? busy : skip;
    assign drdy_n=pub==t2;
    reg head=0;
    // Address zero is written after the payload, so clipping covers this
    // bank. Previous generations are drained and identified by the host.
    always @(posedge osc) begin
        t1<=taken; t2<=t1;
        head<=0;
        if(change) begin col<=0; warm<=0; seq<=0; clip<=0; end
        else if(head) begin
            if(!skip) begin
                mem[{wb,7'd0}]<={cfg[15:8],clip,seq};
                pub[wb]<=!pub[wb]; wb<=wb+1'b1;
            end
            seq<=seq+1'b1; clip<=0;
        end else begin
            if(sample==0||sample==255) clip<=1;
            if(valid && |cfg[1:0]) begin
                if(warm!=7) warm<=warm+1'b1;
                else begin
                    skip<=drop;
                    if(!drop) mem[{wb,col+7'd1}]<=cfg[1] ?
                        {seq[15:0],9'd0,col} : {qv,iv};
                    head<=col==126;
                    col<=col==126 ? 7'd0 : col+1'b1;
                end
            end
        end
    end
    reg [3:0] p1=0,p2=0;
    reg ready=0;
    wire [12:0] nextbit=bitno+1'b1;
    wire [12:0] fetch=bitno+3;
    reg [31:0] rd;
    reg [7:0] tx;
    reg outbit=0;
    // Synchronous dual-clock RAM. Pipeline address, byte mux and bit mux.
    wire [12:0] pick=bitno+2;
    always @(posedge sclk) begin
        p1<=pub; p2<=p1;
        if(bitno==7) ready<=p2[rb]!=taken[rb];
        if(!csn && bitno==4127 && op==8'hd2 && ready) begin
            taken[rb]<=!taken[rb]; rb<=rb+1'b1;
        end
        rd<=mem[{rb,fetch[11:5]-7'd1}];
        if(pick[12:3]==1) tx<=8'hc3;
        else if(pick[12:3]==2) tx<=op;
        else if(pick[12:3]==3) tx<=op==8'hd0 ? 8'h51 : ready ? 8'hd4 : 0;
        else if(op==8'hd0) tx<=pick[12:3]==5 ? 8'h05 : 8'h01;
        else tx<=rd[pick[4:3]*8+:8];
        outbit<=tx[~nextbit[2:0]];
    end
    assign so=csn ? 1'b1 : outbit;
endmodule

// Three 35-bit modular accumulators, gain R^3. Compute differences
// bit-serially at the reduced rate, leaving at least 65 clocks of slack.
module sdr_cic(input wire clk,en,latch,wide,input wire signed [13:0] value,
               output wire [15:0] result,output reg valid);
    reg [34:0] a=0,b=0,c=0,s=0,d0=0,d1=0,d2=0,z=0;
    reg [5:0] left=0;
    reg [2:0] carry=0;
    wire [1:0] r0={1'b0,s[0]}+{1'b0,!d0[0]}+carry[0];
    wire [1:0] r1={1'b0,r0[0]}+{1'b0,!d1[0]}+carry[1];
    wire [1:0] r2={1'b0,r1[0]}+{1'b0,!d2[0]}+carry[2];
    initial valid=0;
    always @(posedge clk) begin
        if(en) begin a<=a+{{21{value[13]}},value}; b<=b+a; c<=c+b; end
        valid<=left==1;
        if(latch) begin left<=35; s<=c; carry<=7; end
        else if(left!=0) begin
            left<=left-1'b1; s<=s>>1;
            carry<={r2[1],r1[1],r0[1]};
            d0<={s[0],d0[34:1]}; d1<={r0[0],d1[34:1]};
            d2<={r1[0],d2[34:1]}; z<={r2[0],z[34:1]};
        end
    end
    // 128*31*125^3 / 2^18 < 32768, even at full scale.
    // 128*31*50^3 / 2^14 < 32768. Retain four more bits on FM.
    assign result=wide ? z[29:14]+z[13] : z[33:18]+z[17];
endmodule
`default_nettype wire
