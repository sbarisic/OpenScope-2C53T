// GPU display qualification. SPI mode 3, 16 bits MSB first. Launch
// on the previous rising edge as on the 2C53T capture engine.
// CS high abandons a stripe. No free-running clocks or ADC pin drivers.
module gpu_test(input wire sclk, csn, si, output wire so);
    wire clear;
`ifdef SIM_BEHAV
    assign clear=csn;
`else
    LUT1 #(.INIT(2'b10)) cs_buf(.I0(csn),.F(clear));
`endif
    reg [3:0] phase;
    reg [2:0] field;
    reg [14:0] sr;
    reg [15:0] tx;
    reg [8:0] x;
    reg [7:0] y,frame;
    reg [2:0] pat;
    reg valid,outbit;
    reg raster,ack,capability;
    reg [8:0] pos;
    reg [15:0] expected;
    // The following header acknowledges the payload and full frame/row
    // tag. Abandoning a partial transfer must not repeat a previous ACK.
    reg [10:0] previous;
    reg complete,report_complete;
    initial complete=1'b0;
    wire [15:0] pixel;
    wire [3:0] result;
    wire [15:0] word_in={sr,si};
`ifdef GPU_INDEX_TEST
    reg store_ids,read_ids,short_row;
    wire [8:0] length=short_row?9'd160:9'd320;
    gpu_span render(sclk,clear,raster && field==4 && pos<length,phase==15,
                    store_ids,read_ids,phase[3],short_row,word_in,pos,y[0],expected,pixel,result);
`else
    wire [8:0] length=320;
    gpu_span render(sclk,clear,raster && field==4 && pos<320,phase==15,word_in,pos,y[0],expected,pixel,result);
`endif
    wire [7:0] dx=x[7:0]-frame;
    reg [15:0] color,prepared;
    always @* begin
        case(pat)
        0: color=16'hf800;
        1: color=16'h07e0;
        2: color=16'h001f;
        3: color={{5{x[5]}},{6{x[6]}},{5{x[7]}}};
        4: color=(x[3]^y[3])?16'hffff:0;
        5: color={x[8:4],y[7:2],x[7:3]^y[7:3]};
        6: color=(x==0 || x==319 || y==0 || y==239)?16'hffff:
                 {x[8:0],y[6:0]}^{y[7],15'b0};
        default: color=(dx==y || dx==y+8'd1) ? 16'hffff :
                       {dx[7:3],y[7:2],dx[7:3]^y[7:3]};
        endcase
    end
    always @(posedge sclk or posedge clear)
        if(clear) begin phase<=0; field<=0; end
        else begin
            phase<=phase+1'b1;
            if(phase==15 && field!=4) field<=field+1'b1;
        end
    always @(posedge sclk) begin
        // Consume an ACK on the first rising edge of the next transaction.
        // An aborted header or a partial extra word cannot resurrect it.
        if(field==0 && phase==0) begin
            report_complete<=complete;
            complete<=0;
        end
        if(field==4 && raster && pos==length) complete<=0;
        sr<={sr[13:0],si};
        prepared<=color;
        // First bit of each response is staged before the last command
        // bit arrives. Send fixed ID, then version and config echo.
`ifdef GPU_INDEX_TEST
        // At phase 14 the first pixel is available, at phase 6 the second.
        if(phase==6 && field==4 && read_ids) tx[7:0]<=pixel[7:0];
`endif
        if(phase==14) case(field)
            0: tx<=16'h4751;
            1: tx<=raster||ack?{result,report_complete,previous}:capability?16'h0204:16'h0001;
            2: tx<={raster||ack?5'h13:5'h00,pat,y};
`ifdef GPU_INDEX_TEST
            default: tx<=read_ids ? {pixel[7:0],8'd0} : raster ? pixel : valid ? prepared : 16'hdead;
`else
            default: tx<=raster ? pixel : valid ? prepared : 16'hdead;
`endif
        endcase
        if(phase==15) begin
            case(field)
            0: begin
                capability<=word_in==16'h4707;
                valid<=word_in==16'h4701;
`ifdef GPU_INDEX_TEST
                raster<=word_in==16'h4704 || word_in==16'h4705 || word_in==16'h4706;
                short_row<=word_in==16'h4705;
                read_ids<=word_in==16'h4705 || word_in==16'h4706;
`else
                raster<=word_in==16'h4704;
`endif
                ack<=word_in==16'h4703;
            end
            1: begin pat<=sr[9:7]; y<={sr[6:0],si}; x<=0; end
            2: begin
                frame<={sr[6:0],si};
`ifdef GPU_INDEX_TEST
                store_ids<=word_in[15];
`endif
            end
            default: if(raster) begin
                if(field==3) begin expected<=word_in;pos<=0;end
                else begin
                    if(pos==length-1'b1) begin previous<={pat,y};complete<=1;end
                    if(pos<length) pos<=pos+1'b1;
                end
                x<=x+1'b1;
            end else if(x==319) begin x<=0;y<=y+1'b1;end else x<=x+1'b1;
            endcase
        end
        outbit<=tx[~(phase+4'd1)];
    end
    assign so=csn ? 1'b1 : outbit;
endmodule
