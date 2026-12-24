// SPI3 mode 3. MISO launches on a rising edge for the NEXT rising sample,
// following the 60 MHz board probe. The MCU ignores the first byte.
// A status-only exchange never changes ownership. One checked request and
// one completed result can share the same clocks in opposite directions.
module doom_link(input wire sclk, csn, si, osc, output wire so);
    wire clk;
`ifdef PLL100
    wire locked;
    // The packer patches the stock output divider. Never infer the
    // board frequency from the generic simulation parameters (cap3 M42).
    rPLL #(.FCLKIN("25.0"),.IDIV_SEL(0),.FBDIV_SEL(1),.ODIV_SEL(8)) u_pll(
        .CLKIN(osc),.CLKFB(1'b0),.RESET(1'b0),.RESET_P(1'b0),
        .FBDSEL(),.IDSEL(),.ODSEL(),.DUTYDA(),.PSDA(),.FDLY(),
        .CLKOUTD(clk),.LOCK(locked));
`else
    assign clk=osc;
    wire locked=1'b1;
`endif
    wire clear;
`ifdef SIM_BEHAV
    assign clear=csn;
`else
    LUT1 #(.INIT(2'b10)) cs_buf(.I0(csn),.F(clear));
`endif
    wire [7:0] spi_q, core_q;
    reg [2:0] phase=0;
    reg [8:0] field=0;
    reg [6:0] sr;
    wire [7:0] octet={sr,si};
    reg [31:0] rx_crc, tx_crc;
    reg [7:0] op, tag;
    reg [15:0] slot;
    reg [31:0] pos, step;
    reg [8:0] count, stored, limit;
    reg request=0, done=0;
    reg ack1=0, ack2=0, req1=0, req2=0;
    reg [8:0] result=0;
    reg compressed=0, bad=0;
    reg [7:0] answer_tag=0;
    reg [17:0] heartbeat=0;
    reg [7:0] gray=0,h1,h2;
    reg l1=0,l2=0;
    // The source holds its multi-bit mailbox unchanged from request until
    // done. Only the single-bit toggles traverse the two synchronizers.
    always @(posedge sclk) begin
        ack1<=done; ack2<=ack1; h1<=gray; h2<=h1; l1<=locked; l2<=l1;
    end
    always @(posedge clk) begin
        heartbeat<=heartbeat+1'b1;
        gray<=heartbeat[17:10]^(heartbeat[17:10]>>1);
        req1<=request; req2<=req1;
    end
    wire ready=(ack2==request) && l2;
    reg active;
    reg [7:0] shift;
    reg serial;
    assign so=csn?1'bz:serial;
    function [31:0] crc_bit(input [31:0] c,input b);
        crc_bit={c[30:0],1'b0}^((c[31]^b)?32'h04c11db7:32'd0);
    endfunction
    wire [31:0] rx_next=crc_bit(rx_crc,si);
    wire [31:0] tx_next=crc_bit(tx_crc,serial);
    wire body=field>=18 && field<limit;
    wire trailer=field>=18 && field>=limit;
    wire [8:0] data_index=field-9'd18;
    // Port A prefetches result bytes between input writes. The two halves
    // never alias. The renderer owns port B while request differs from done.
    wire write_in=active && body && phase==7;
    wire [10:0] addr_a=write_in?{2'b00,data_index}:{1'b1,!compressed,field-9'd17};
    reg [7:0] reply;
    always @* begin
        case(field)
          0: reply=ready?8'h5a:8'h00;
          1: reply=answer_tag;
          2: reply={bad,compressed,5'd0,result[8]};
          3: reply=result[7:0];
          4: reply=h2;
          default: reply=(field>=17 && field-9'd17<result)?spi_q:8'd0;
        endcase
    end
    always @(posedge sclk or posedge clear) begin
        if(clear) begin
            phase<=0; field<=0; active<=0;
            rx_crc<=32'hffffffff; tx_crc<=32'hffffffff;
        end else begin
            phase<=phase+1'b1;
            rx_crc<=rx_next;
            if(field!=0) tx_crc<=trailer?{tx_crc[30:0],1'b0}:tx_next;
            if(phase==7) begin
                if(field!=511) field<=field+1'b1;
                if(field==0) active<=ready && octet!=0;
                if(trailer && field==limit+9'd3) active<=0;
            end
        end
    end
    always @(posedge sclk) begin
        sr<=octet[6:0];
        if(trailer) serial<=tx_crc[30];
        else if(phase==7 && field>=17 && field+1'b1==limit)
            serial<=tx_next[31];
        else serial<=phase==7?reply[7]:shift[6];
        shift<=phase==7?reply:{shift[6:0],1'b0};
        if(phase==7) begin
            if(field==0 && ready && octet!=0) op<=octet;
            if(active) case(field)
              1: tag<=octet;
              2,3: slot<={slot[7:0],octet};
              4,5,6,7: pos<={pos[23:0],octet};
              8,9,10,11: step<={step[23:0],octet};
              12,13: count<={count[0],octet};
              14,15: stored<={stored[0],octet};
              16,17: limit<={limit[0],octet};
              default: if(trailer && field==limit+9'd3 && rx_next==0 &&
                          limit>=18 && limit<=508 && op!=8'he0)
                            request<=~request;
            endcase
        end
    end
    localparam IDLE=0,GET=1,DECODE=2,REPEAT=3,WRITE=4,
        SAMPLE=5,SHADE=6,PIXEL=7,MASK=8,FINISH=9,FAIL=10,PRIME=11,LATCH=12,SELECT_MODE=13,FETCH=14,STREAM=15;
    reg [3:0] state=IDLE;
    reg [7:0] tex[0:4095], light[0:2047];
    reg [31:0] p, delta;
    reg [10:0] low;
    reg [10:0] mid;
    reg carry;
    reg [8:0] index, cursor, base;
    reg [7:0] previous, mask, pixel, texel, lit, color;
    reg want_mask;
    wire [11:0] offset=op==8'hd4 ? {p[15:10],p[31:26]}:{slot[11:7],p[31:25]};
    reg [11:0] upload;
    reg full, final_group, same, exhausted;
    reg [7:0] fetched;
    wire equal=same;
    // Store a raw copy in the unused last 512 bytes on the shading
    // cycle. A mask that grows no longer requires a second raster pass.
    wire shadow=state==LATCH;
    wire write_out=shadow || (state==PIXEL && !equal) || state==MASK;
    wire [10:0] addr_b={write_out,shadow,shadow?index:(state==MASK?base:cursor)};
    wire [7:0] out_data=shadow?lit:(state==MASK?mask:color);
`ifdef SIM_BEHAV
    reg [7:0] io [0:2047];
    reg [7:0] a,b;
    always @(posedge sclk) if(write_in) io[addr_a]<=octet; else a<=io[addr_a];
    always @(posedge clk) if(write_out) io[addr_b]<=out_data; else b<=io[addr_b];
    assign spi_q=a;
    assign core_q=b;
`else
    wire [15:0] qa,qb;
    // Apicula emits the active-low bank select fuses only for explicit
    // BLK_SEL parameters. The Verilog library defaults disappear in JSON.
    DPB #(.BIT_WIDTH_0(8),.BIT_WIDTH_1(8),
          .BLK_SEL_0(3'b000),.BLK_SEL_1(3'b000),
          .READ_MODE0(1'b0),.READ_MODE1(1'b0),
          .WRITE_MODE0(2'b01),.WRITE_MODE1(2'b01),.RESET_MODE("ASYNC")) mailbox(
        .CLKA(sclk),.CLKB(clk),.CEA(1'b1),.CEB(1'b1),.OCEA(1'b1),.OCEB(1'b1),
        .RESETA(1'b0),.RESETB(1'b0),.BLKSELA(3'd0),.BLKSELB(3'd0),
        .ADA({addr_a,3'b000}),.ADB({addr_b,3'b000}),.WREA(write_in),.WREB(write_out),
        .DIA({8'd0,octet}),.DIB({8'd0,out_data}),.DOA(qa),.DOB(qb));
    assign spi_q=qa[7:0];
    assign core_q=qb[7:0];
`endif
    wire commit_byte=state==WRITE || state==STREAM;
    wire [7:0] value=state==STREAM?core_q:pixel;
    always @(posedge clk) begin
        if(commit_byte && op==8'hd1) tex[upload]<=value;
        else texel<=tex[offset];
        if(commit_byte && op==8'hd2) light[upload[10:0]]<=value;
        else lit<=light[{slot[14:12],texel}];
    end
    // A block starts with a literal. Each group reserves its mask byte,
    // then backfills it once the final literal has been emitted.
    always @(posedge clk) case(state)
      IDLE: if(req2!=done) begin
          index<=0; p<=pos; delta<=step; upload<=slot[11:0]; answer_tag<=tag;
          result<=0; compressed<=0; bad<=0;
          cursor<=0; want_mask<=stored<count;
          if(!count || count>320 || stored>count || stored+9'd18>limit)
              state<=FAIL;
          else if(op==8'hd1 || op==8'hd2) begin
              if(!stored || {1'b0,slot}+count>(op==8'hd1 ? 4096:2048)) state<=FAIL;
              else state<=stored==count ? PRIME : GET;
          end else if((op==8'hd3 || op==8'hd4) && stored==0 && !slot[15] &&
                     (op==8'hd4 ? slot[11:0]==0:slot[6:0]==0)) begin
              cursor<=1; base<=0; mask<=0; state<=SAMPLE;
          end else state<=FAIL;
      end
      // Synchronous port B has one cycle of latency. Stream unencoded
      // uploads at one byte/clock after the initial address is issued.
      PRIME: begin cursor<=1; state<=STREAM; end
      STREAM: begin
          cursor<=cursor+1'b1;
          upload<=upload+1'b1;
          index<=index+1'b1;
          if(index+1'b1==count) state<=FINISH;
      end
      GET: begin exhausted<=cursor>=stored; state<=FETCH; end
      FETCH: begin fetched<=core_q; state<=DECODE; end
      DECODE: begin
          if(exhausted) state<=FAIL;
          else begin
              cursor<=cursor+1'b1;
              if(want_mask) begin
                  mask<=fetched; want_mask<=0;
                  if(index==0 && fetched[0]) state<=FAIL;
                  else state<=REPEAT;
              end else begin
                  pixel<=fetched; state<=WRITE;
              end
          end
      end
      REPEAT: if(mask[0]) state<=WRITE; else state<=GET;
      WRITE: begin
          upload<=upload+1'b1;
          index<=index+1'b1;
          mask<=mask>>1;
          if(index+1'b1==count)
              state<=(cursor!=stored || (stored<count && |mask[7:1]))?FAIL:FINISH;
          else if(index[2:0]==7) begin want_mask<=1; state<=GET; end
          else state<=REPEAT;
      end
      SAMPLE: begin
          {carry,low} <= {1'b0,p[10:0]} + delta[10:0];
          state<=SHADE;
      end
      SHADE: begin
          {carry,mid} <= {1'b0,p[21:11]} + delta[21:11] + carry;
          state<=LATCH;
      end
      LATCH: begin same<=index!=0 && lit==previous; color<=lit; state<=PIXEL; end
      PIXEL: begin
          p<={p[31:22]+delta[31:22]+{{9{1'b0}},carry},mid,low};
          index<=index+1'b1;
          previous<=color;
          if(!equal) cursor<=cursor+1'b1;
          mask[index[2:0]]<=equal;
          if(index[2:0]==7 || index+1'b1==count) state<=MASK;
          else state<=SAMPLE;
      end
      MASK: begin
          base<=cursor; cursor<=cursor+1'b1; mask<=0;
          full<=cursor>=count; final_group<=index==count;
          state<=SELECT_MODE;
      end
      SELECT_MODE: begin
          if(final_group) begin
              result<=full?count:base; compressed<=!full; state<=FINISH;
          end else state<=SAMPLE;
      end
      FAIL: begin bad<=1; state<=FINISH; end
      FINISH: begin done<=req2; state<=IDLE; end
      default: state<=FAIL;
    endcase
endmodule
