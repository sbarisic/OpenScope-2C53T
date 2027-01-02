    // Active low select resets both PRBS23 streams between DMA bursts.
    // TI (IO1) and TO (IO0) only drive while selected. Mode 0 launch.
    // CS disables the outputs immediately. Reject very short CS spikes
    // on the reset path, requiring three 25 MHz clocks between bursts.
    reg [2:0] link_released;
    always @(posedge osc or negedge link_cs)
        if (!link_cs) link_released <= 0;
        else link_released <= {link_released[1:0],1'b1};
    wire link_restart = link_released[2];
    reg [22:0] pr1, pr0;
    always @(negedge link_clk or posedge link_restart) begin
        if (link_restart) begin
            pr1 <= 23'h5a7369;
            pr0 <= 23'h362c5b;
        end else begin
            pr1 <= {pr1[21:0],pr1[22]^pr1[17]};
            pr0 <= {pr0[21:0],pr0[22]^pr0[17]};
        end
    end
    assign link_d1 = link_cs ? 1'bz : pr1[22];
    assign link_d0 = link_cs ? 1'bz : pr0[22];
