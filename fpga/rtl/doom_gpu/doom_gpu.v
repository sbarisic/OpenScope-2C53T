// Indexed raster pipeline. SPI3 mode 3, sampled on rising edges, as in
// cap3_top. Eight clocks per pixel let one adder handle a 32-bit DDA.
// No free-running clocks or ADC/DAC pins. CS cancels parser state, while
// texture and lighting RAM retain their contents between transactions.
module doom_gpu(input wire sclk, csn, si, output wire so);
    wire clear;
`ifdef SIM_BEHAV
    assign clear = csn;
`else
    // See cap3_top M63. Avoid direct long-wire routing for the async reset.
    LUT1 #(.INIT(2'b10)) cs_buf(.I0(csn),.F(clear));
`endif
    reg [2:0] phase = 0;
    reg [3:0] field = 0;
    reg [8:0] left;
    reg [7:0] op;
    reg [6:0] sr;
    wire [7:0] octet = {sr,si};
    reg [31:0] pos, step;
    reg [14:0] slot;
    reg [31:0] crc = '1;
    reg [7:0] answer;
    reg [7:0] tx;
    reg serial = 0;
    wire payload = field == 14;
    wire trailer = field == 15;
    wire draw = op == 8'hd3 || op == 8'hd4;
    wire upload = op == 8'hd1 || op == 8'hd2;
    // The CRC covers the actual MOSI header, then upload or result bytes
    // in wire order. A line fault invalidates the entire MCU cache.
    wire feedback = crc[31] ^ ((payload && !upload) ? serial : si);
    // Hold MISO for almost a full SCLK period. Launch the next bit
    // just after the preceding sample edge. A falling-edge launch gave
    // clean replies at 30 MHz but failed the board probe at 60 MHz.
    // Header bytes are ignored by the MCU, including the very first bit.
    wire [31:0] next_crc = {crc[30:0],1'b0} ^
                    ((!trailer && feedback) ? 32'h04c11db7 : 0);
    wire last_payload = payload && left == 1;
    always @(posedge sclk) begin
        if (trailer || (last_payload && phase==7) ||
              (field==13 && phase==7 && {left[8],octet}==0))
            serial <= next_crc[31];
        else if (phase==7 && (payload || field==13)) serial <= answer[7];
        else serial <= payload ? tx[6] : 0;
    end
    assign so = csn ? 1'bz : serial;
    always @(posedge sclk or posedge clear)
        if (clear) begin
            phase <= 0;
            field <= 0;
            crc <= 32'hffffffff;
        end else begin
            phase <= phase + 1'b1;
            crc <= next_crc;
            if (phase == 7) begin
                if (field < 13) field <= field + 1'b1;
                else if (field == 13)
                    field <= ({left[8],octet} == 0) ? 15 : 14;
                else if (payload && left == 1) field <= 15;
            end
        end

    reg [7:0] tex [0:4095];
    reg [7:0] light [0:2047];
    reg [7:0] sample_byte, shade;
    reg carry;
    wire [8:0] next_sum = {1'b0,pos[7:0]} + {1'b0,step[7:0]} +
                           ((phase != 0) && carry);
    wire [11:0] address = op == 8'hd4 ? {pos[15:10],pos[31:26]} :
                                       {slot[11:7],pos[31:25]};
    // Read address sampled at phase 0, color at phase 1, latched
    // before phase 7. First sample overlaps the low count byte.
    always @(posedge sclk) begin
        sr <= octet[6:0];
        sample_byte <= tex[address];
        shade <= light[{slot[14:12],sample_byte}];
        if (phase == 2) answer <= (op == 8'hd0) ? 8'ha7 :
                                   (draw ? shade : 8'h00);
        if (phase == 7) tx <= answer;
        else tx <= {tx[6:0],1'b0};
        if ((field == 13 || payload) && draw && phase < 4) begin
            pos <= {next_sum[7:0],pos[31:8]};
            step <= {step[7:0],step[31:8]};
            carry <= next_sum[8];
        end
        if (phase == 7) begin
            case (field)
              0: op <= octet;
              2: slot[14:8] <= octet[6:0];
              3: slot[7:0] <= octet;
              4,5,6,7: pos <= {pos[23:0],octet};
              8,9,10,11: step <= {step[23:0],octet};
              12: left[8] <= octet[0];
              13: left[7:0] <= octet;
              14: begin
                  if (op == 8'hd1) tex[slot[11:0]] <= octet;
                  if (op == 8'hd2) light[slot[10:0]] <= octet;
                  if (upload) slot[11:0] <= slot[11:0] + 1'b1;
                  left <= left - 1'b1;
              end
              default: ;
            endcase
        end
    end
endmodule
