// SCLK is the only clock. Render row N while shifting out N-1.
// RGB and Z are synchronous simple dual-port memories. Mirroring RGB
// gives the blender a read port independent of presentation.
module gpu_span(
    input wire clk,reset,enabled,strobe,
`ifdef GPU_INDEX_TEST
    input wire store_ids,read_ids,halfword,short_row,
`endif
    input wire [15:0] data,
    input wire [8:0] pos,
    input wire row,
    input wire [15:0] expected,
    output reg [15:0] pixel,
    output reg [3:0] result
);
    reg [15:0] lines[0:1023],depth[0:511],surface[0:511];
    reg [15:0] atlas[0:63];
    // Four texels per word with little-nibble order. Coordinates wrap at 32.
    reg [15:0] texels[0:1023];
    (* ram_style="distributed" *) reg [15:0] palette[0:127];
    // Material spans share the synchronous texture read with legacy UVs.
    // The light coordinate uses unsigned Q3.8, with signed increments.
    // The encoder bounds both endpoints before submitting the span.
    reg [1:0] page0,page;
    // 2.1: page-local mip coordinates, quadrant offset and ordered light.
    reg [5:0] filter0,filter_mode;
    reg [10:0] light0,light,dlight0,dlight;
    reg [2:0] ramp;
    reg material0,material,coverage0,coverage;
    reg [15:0] packed_pixel,v0,dv0,vt,dv,zcur,dz,dz0;
    reg [1:0] lane;
    reg indexed,smooth_fill;
    reg [15:0] red,green,blue,dr,dg,db,dr0,dg0,db0;
    wire [15:0] shaded={red[15:11],green[15:10],blue[15:11]};
    wire [3:0] index=packed_pixel[{lane,2'b0}+:4];
    // Register the lookup before the blender. The longest single-tuple
    // span is 61 pixels, leaving clocks 62 and 63 for both write stages.
    reg [15:0] sample_rgb,solid,old_rgb,wz;
    reg [8:0] wa;
    reg put,save_z,mix,use_tex;
    reg [7:0] tag;
    reg [15:0] z0,c0,pattern,texture_bits;
    reg [15:0] a,b,c;
    // CRC-16/XMODEM, MSB first. data[0] is the current MOSI bit.
    reg [15:0] checksum;
    wire [15:0] next_crc={checksum[14:0],1'b0}^
                          ((checksum[15]^data[0])?16'h1021:16'h0000);
    reg [1:0] errors;
    reg [8:0] x,last,addr;
    reg [15:0] ink,z,origin,stride,u,delta;
    reg [5:0] texrow;
    reg [3:0] flags;
    wire [4:0] tx_u=filter_mode[0] ? {filter_mode[2],u[12:9]} :
                    filter_mode[1] ? {filter_mode[2],1'b0,u[12:10]} : u[12:8];
    wire [4:0] tx_v=filter_mode[0] ? {filter_mode[3],vt[12:9]} :
                    filter_mode[1] ? {filter_mode[3],1'b0,vt[12:10]} : vt[12:8];
    wire issue=strobe && enabled && pos[1:0]==3;
    reg active,commit,bit_on;
`ifdef GPU_INDEX_TEST
    // Each command has its own palette entry. The high bit selects
    // the half-bright texel. Keep the two RGB memories for blending.
    reg [6:0] tuple_id;
    always @(posedge clk) if(issue && a[15]) tuple_id<=pos[8:2];
    wire [7:0] token=indexed && material ? {1'b1,ramp,index} : {flags[1]&&!bit_on,tuple_id};
    wire [8:0] request=read_ids?{pos[7:0],halfword}:pos;
    wire [9:0] out_addr={~row,enabled?(request+9'd1):9'd0};
    wire at_end=short_row?pos==159:pos==319;
`else
    wire [9:0] out_addr={~row,enabled?(pos+9'd1):9'd0};
    wire at_end=pos==319;
`endif
    wire [9:0] in_addr={row,wa};
    wire [15:0] lit=use_tex?sample_rgb:solid;
    wire [15:0] flat_rgb=(flags[1]&&!bit_on) ? ((ink&16'hf7de)>>1) : ink;
    wire [15:0] half_mix=((lit&16'hf7de)>>1)+((old_rgb&16'hf7de)>>1);
    wire [15:0] rgb=mix?half_mix:lit;
    // Coverage uses the delayed screen address paired with the synchronous
    // texel. A rejected sample leaves both colour and depth untouched, so
    // stippled alpha is compatible with the 8-bit return palette.
    wire accept=enabled && commit && (!indexed || !coverage || addr[0]!=filter_mode[5]) &&
                 (z>=z0 || z==0) && (!flags[0] || (indexed?index!=0:bit_on));
    always @(posedge clk) begin
        pixel<=lines[out_addr];
        z0<=depth[x];
        c0<=surface[x];
        pattern<=atlas[texrow];
        packed_pixel<=texels[{page,tx_v,tx_u[4:2]}];
        lane<=tx_u[1:0];
        ramp<=light[10:8]+{2'b0,filter_mode[4] && light[10:8]!=7 &&
                           light[7:6]>{x[0]^filter_mode[5],filter_mode[5]}};
        if(issue && a==16'h1000 && b<1024) texels[b[9:0]]<=c;
        if(issue && ((a==16'h3000 && b<16) || (a==16'h3100 && b<128))) palette[b[6:0]]<=c;
        sample_rgb<=palette[{ramp,index}];
        solid<=flat_rgb;old_rgb<=c0;wa<=addr;wz<=z;
        save_z<=!flags[2];mix<=flags[3];use_tex<=indexed;
`ifdef GPU_INDEX_TEST
        tag<=token;
`endif
        if(put && enabled) begin
`ifdef GPU_INDEX_TEST
            lines[in_addr]<=store_ids?{8'd0,tag}:rgb;
`else
            lines[in_addr]<=rgb;
`endif
            surface[wa]<=rgb;
            if(save_z) depth[wa]<=wz;
        end
        if(issue && a==16'h2000 && b<64) atlas[b[5:0]]<=c;
    end

    // Delay the write address by the RAM read latency.
    always @(posedge clk or posedge reset)
        if(reset) begin active<=0;commit<=0;put<=0;end
        else begin
            put<=accept;
            commit<=active;
            if(active) active<=x!=last;
            else if(issue && a[15] && b[8:0]<320 && a[8:0]<=b[8:0])
                active<=1;
        end

    always @(posedge clk) begin
        if(!enabled) begin
            checksum<=0;
            errors<=0;
            coverage0<=0;origin<=0;page0<=0;filter0<=0;light0<=0;dlight0<=0;material0<=0;
            stride<=256;v0<=0;dv0<=0;dz0<=0;dr0<=0;dg0<=0;db0<=0;
        end
        if(enabled) checksum<=next_crc;
        if(enabled && strobe) begin
            case(pos[1:0])
            0:a<=data;
            1:begin b<=data; texrow<=data[14:9];end
            2:c<=data;
            default:begin
                if(a[15]) begin
                    if(active || commit || put) errors[0]<=1;
                    if(b[8:0]>=320 || a[8:0]>b[8:0]) errors[1]<=1;
                end else if(a==16'h4000) begin origin<=b;stride<=c;v0<=data;end
                else if(a==16'h5000) begin dr0<=b;dg0<=c;db0<=data;end
                else if(a==16'h6000) begin dv0<=b; dz0<=c;end
                // 2.2 horizontal material. The last word packs Q3.3 light,
                // integer V, and a signed five-bit increment in Q3.8 units.
                // Reuses existing setup registers and the four resident pages.
                else if(a[15:9]==7'h39) begin
                    origin<=b;stride<=c;v0<={3'b0,data[9:5],8'd0};dv0<=0;
                    page0<=a[1:0];filter0<=a[7:2];coverage0<=a[8];
                    light0<={data[15:10],5'b0};dlight0<={{6{data[4]}},data[4:0]};
                    material0<=1;
                    if(a[3:2]==3) errors[1]<=1;
                end
                else if(a==16'h7000 || a==16'h7100) begin
                    coverage0<=0;filter0<=a[8]?b[7:2]:0;
                    page0<=b[1:0];light0<=c[10:0];dlight0<=data[10:0];material0<=1;
                    if((a[8]?(b>=256 || b[3:2]==3):b>=4) || c>=2048) errors[1]<=1;
                end
                else if(a==16'h3100) begin if(b>=128) errors[1]<=1;end
                else if(a==16'h1000) begin if(b>=1024) errors[1]<=1;end
                else if(a==16'h3000) begin if(b>=16) errors[1]<=1;end
                else if(a!=0 && (a!=16'h2000 || b>=64)) errors[1]<=1;
            end
            endcase
        end
        if(active) begin
            addr<=x;light<=light+dlight;
            if(smooth_fill) ink<=shaded;
            red<=red+dr;green<=green+dg;blue<=blue+db;
            bit_on<=texture_bits[u[11:8]];
            x<=x+1'b1;
            u<=u+delta; vt<=vt+dv;
            z<=zcur;
            zcur<=zcur+dz;
        end else if(issue && a[15]) begin
            x<=a[8:0]; last<=b[8:0]; zcur<=c; ink<=data;
            smooth_fill<=b[15];dr<=dr0;dg<=dg0;db<=db0;
            red<={data[15:11],11'h400};
            green<={data[10:5],10'h200};
            blue<={data[4:0],11'h400};
            coverage<=coverage0;filter_mode<=filter0;page<=page0;light<=light0;dlight<=dlight0;material<=material0;
            indexed<=a[10];vt<=v0;dv<=dv0;dz<=a[9]?dz0:0;
            texture_bits<=pattern; flags<=a[14:11]; u<=origin;delta<=stride;
        end
        if(enabled && strobe && at_end)
            // The final tuple is reserved for pipeline drain.
            result<={next_crc!=expected,active||commit||put||a!=0,errors[1:0]};
    end
endmodule
