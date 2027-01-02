    // D0 stops. D1 selects /16, D2..DF select /2 through /15.
    // The host waits for idle between settings. Hold the multi-bit request
    // stable until after the toggle crosses to osc and the link parks.
    reg [3:0] iq_req = 0;
    reg iq_fire = 0;
    always @(posedge sclk)
        if (!csn && cnt == 15 && op[7:4]==4'hd) begin
            iq_req <= op[3:0];
            iq_fire <= ~iq_fire;
        end
    reg [2:0] iq_sync = 0;
    reg [4:0] iq_deadline = 0;
    reg [3:0] iq_setting = 0;
    always @(posedge osc) begin
        iq_sync <= {iq_sync[1:0],iq_fire};
        if (iq_sync[2] != iq_sync[1]) begin
            iq_setting <= iq_req;
            iq_deadline <= win[4:0]-1'b1;
        end else if (win[4:0]==iq_deadline)
            iq_setting <= 0;
    end
    reg [2:0] iq_run = 0;
    reg [3:0] iq_period = 0;
    reg [3:0] iq_half = 0;
    reg [3:0] iq_phase = 0;
    reg iq_pclk = 0;
    reg [11:0] iq_pattern = 12'h5a7;
    // Maximal 12-bit recurrence with a zero inserted to align a full
    // 4096-symbol period to DMA blocks. All lanes change at a falling edge.
    wire iq_fb = iq_pattern[11]^iq_pattern[10]^iq_pattern[9]^iq_pattern[3]^(~|iq_pattern[10:0]);
    always @(posedge clkoutd) begin
        iq_run <= {iq_run[1:0],|iq_setting};
        if (!iq_run[2]) begin
            iq_period <= iq_setting==1 ? 4'd15 : iq_setting-1'b1;
            iq_half <= iq_setting==1 ? 4'd7 : {1'b0,iq_setting[3:1]}-1'b1;
            iq_phase <= 0;
            iq_pclk <= 0;
            iq_pattern <= 12'h5a7;
        end else begin
            iq_phase <= iq_phase + 1'b1;
            if (iq_phase==iq_half) iq_pclk <= 1;
            if (iq_phase==iq_period) begin
                iq_phase <= 0;
                iq_pclk <= 0;
                iq_pattern <= {iq_pattern[10:0],iq_fb};
            end
        end
    end
    // Clock on TCK, bits 2:0 on TMS,TDI,TDO. Only drive during the lease.
    assign iq_pins = iq_run[2] ? {iq_pattern[3],iq_pattern[7],iq_pclk,iq_pattern[11]} : 4'bzzzz;
