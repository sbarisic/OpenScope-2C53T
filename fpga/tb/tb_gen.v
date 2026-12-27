module tb_gen;
    reg clk=0,falling=0;
    reg [2:0] cmd=1;
    reg [7:0] sample=140;
    wire hit,missed;
    gen_edge dut(clk,cmd,sample,8'd120,8'd136,falling,hit,missed);
    task check(input [7:0] v,input h,input m);
        begin
            sample=v; #5 clk=1; #5 clk=0;
            if (hit!==h || missed!==m) $fatal(1,"edge %d %d %d",v,hit,missed);
        end
    endtask
    initial begin
        check(140,0,0); cmd=3;
        check(140,0,0); check(121,0,0); check(140,0,0); check(120,0,0);
        check(135,0,0); check(136,1,0); check(120,1,0); check(136,1,1);
        cmd=7; check(140,0,1); cmd=1; check(105,0,0);
        falling=1; cmd=3; check(100,0,0); check(136,0,0); check(120,1,0);
        cmd=0; check(0,0,0); $display("PASS gen"); $finish;
    end
endmodule
