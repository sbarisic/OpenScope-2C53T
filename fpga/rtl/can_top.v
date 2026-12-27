// 12.5 MS/s CAN decision capture. No protocol decisions or ACK drive.
`default_nettype none
module can_top(input wire sclk,si,csn,osc,ior1b,iob7b,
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
    reg [7:0] op=0,lo=0,hi=0,wake_threshold=0;
    reg [6:0] sr=0;
    reg [2:0] src=0;
    reg run=0,test=0;
    reg [1:0] taken=0,pub=0,p1=0,p2=0,t1=0,t2=0;
    reg rb=0,wb=0,ready=0;
    always @(posedge sclk or posedge csn_r)
        if(csn_r) bitno<=0; else bitno<=bitno+1'b1;
    always @(posedge sclk) begin
        p1<=pub; p2<=p1;
        if(!csn) begin
            sr<={sr[5:0],si};
            if(bitno==7) begin
                op<={sr,si};
                ready<=p2[rb]!=taken[rb];
            end
            if(bitno==15) case(op)
                8'h30: begin
                    run<=si; test<=sr[0];
                    if(!si) begin taken<=0; rb<=0; end
                end
                8'h32: if(!run) lo<={sr,si};
                8'h33: if(!run) hi<={sr,si};
                8'h35: if(!run) wake_threshold<={sr,si};
                8'h34: if(!run) src<={sr[1:0],si};
            endcase
            if(bitno==4159 && op==8'h31 && ready && run) begin
                taken[rb]<=!taken[rb]; rb<=!rb;
            end
        end
    end

    // Thresholds are stable from before RUN until after STOP. The
    // comparator uses registered converter values at the full ADC rate.
    reg [7:0] d1=0,d2=0;
    reg above=0,en1=0,en=0;
    wire [7:0] sense=src[1]?d2:d1;
    wire [8:0] delta={1'b0,sense}-{1'b0,src[0]?d2:8'd0};
    wire high_now=!delta[8] && delta[7:0]>=(above?lo:hi);
    wire rail=(&sense || ~|sense) || (src[0] && (&d2 || ~|d2));
    // SWCAN: a separate amplitude comparator leaves the data slicer intact.
    // Qualify 128 consecutive samples (10.24 us), even across bank seams.
    // One bit per bank; adjacent asserted banks form one burst on the MCU.
    reg [6:0] hv_count=0;
    reg wake=0;
    wire hv=|wake_threshold && src==0 && !test && d1>=wake_threshold;
    reg [11:0] pos=0;
    wire value=test?pos[0]:!(high_now ^ src[2]);
    reg [6:0] bits=0;
    reg [15:0] seq=0;
    reg [23:0] meta[0:1];
    reg [7:0] lenlo[0:1];
    reg [7:0] raw[0:1023],spans[0:1023];
    reg skip=0,clip=0,flush=0,level=0;
    reg [6:0] count=0;
    reg [9:0] nr=0;
    wire drop=pos==0 ? pub[wb]!=t2[wb] : skip;
    wire edge_or_full=level!=value || &count;
    // Write the last run on the spare half-cycle. If 512 or more runs
    // were needed, send the original packed decisions instead.
    wire emit=flush || (adc_q && pos!=0 && edge_or_full);
    wire [9:0] total=nr+1'b1;
    assign drdy_n=pub==t2;
    always @(posedge osc) begin
        en1<=run; en<=en1;
        t1<=taken; t2<=t1;
        if(adc_q) begin d1<={ior1b,adc2_d[6:0]}; d2<=adc_d; end
        if(!en) begin
            pos<=0; nr<=0; seq<=0; pub<=0; wb<=0;
            flush<=0; above<=0; clip<=0; wake<=0; hv_count<=0;
        end else begin
            if(emit && !skip && !nr[9]) begin
                spans[{wb,nr[8:0]}]<={level,count};
                nr<=total;
            end
            if(adc_q) begin
                if(!hv) hv_count<=0;
                else if(&hv_count) wake<=1;
                else hv_count<=hv_count+1'b1;
                above<=high_now;
                bits<={bits[5:0],value};
                if(&pos[2:0] && !drop) raw[{wb,pos[11:3]}]<={bits,value};
                skip<=drop;
                clip<=clip || (rail && !test);
                count<=(pos==0 || edge_or_full)?0:count+1'b1;
                level<=value;
                pos<=pos+1'b1;
                flush<=&pos;
            end else if(flush) begin
                if(!skip) begin
                    meta[wb]<={4'd0,wake,!total[9] && total[8],!total[9],clip,seq ^ (test ? (wb ? 16'haaaa : 16'h5555) : 16'd0)};
                    lenlo[wb]<=total[9]?0:total[7:0];
                    pub[wb]<=!pub[wb]; wb<=!wb;
                end
                seq<=seq+1'b1;
                flush<=0; nr<=0; clip<=0; wake<=0;
            end
        end
    end

    // Publication crosses two flops before snapshotting the bank.
    // Header and payload stay immutable until the last clock of a pop.
    wire [12:0] fetch=bitno+3,pick=bitno+2,nextbit=bitno+1'b1;
    wire [8:0] addr=fetch[11:3]-9'd8;
    reg [7:0] raw_q,span_q,tx;
    reg [23:0] h;
    reg [7:0] size;
    reg outbit=0,pad;
    always @(posedge sclk) begin
        h<=meta[rb]; size<=lenlo[rb];
        raw_q<=raw[{rb,addr}]; span_q<=spans[{rb,addr}];
        pad<=addr>={h[18],size};
        case(pick[12:3])
            1:tx<=8'hc3;
            2:tx<=op;
            3:tx<=op==8'h0e ? 8'ha5 : ready ? 8'hd3 : 0;
            4:tx<=h[7:0];
            5:tx<=h[15:8];
            6:tx<=h[23:16];
            7:tx<=size;
            default:tx<=op==8'h0e ? (pick[12:3]==16 ? 8'hca : 8'h03) :
                       h[17] ? (pad?0:span_q) : raw_q;
        endcase
        outbit<=tx[~nextbit[2:0]];
    end
    assign so=csn ? 1'b1 : outbit;
endmodule
`default_nettype wire
