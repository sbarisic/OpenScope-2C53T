    // Three data lanes, no select. 125 MHz sampler sees transitions even
    // at 80 MHz (alias 45 MHz). Supported clocks 5..80 MHz, gap >= 3 us.
    // Send a single asynchronous reset pulse entirely within each quiet
    // interval. Holding reset until clocks resume would vary the first bit.
    reg [2:0] link_sample=0;
    reg [7:0] link_quiet=255;
    reg link_reset=0;
    always @(posedge clkoutd) begin
        link_sample <= {link_sample[1:0],link_clk};
        if (link_sample[2] != link_sample[1]) link_quiet <= 0;
        else if (!(&link_quiet)) link_quiet <= link_quiet + 1'b1;
        link_reset <= link_quiet[7:4]==8;
    end
    reg link_active=0;
    reg [22:0] pr2=23'h6e8531, pr1=23'h5a7369, pr0=23'h362c5b;
    always @(negedge link_clk or posedge link_reset) begin
        if(link_reset) begin
            link_active<=0;
            pr2<=23'h6e8531;
            pr1<=23'h5a7369;
            pr0<=23'h362c5b;
        end else begin
            link_active<=1;
            pr2<={pr2[21:0],pr2[22]^pr2[17]};
            pr1<={pr1[21:0],pr1[22]^pr1[17]};
            pr0<={pr0[21:0],pr0[22]^pr0[17]};
        end
    end
    assign link_d2=link_active ? pr2[22] : 1'bz;
    assign link_d1=link_active ? pr1[22] : 1'bz;
    assign link_d0=link_active ? pr0[22] : 1'bz;
