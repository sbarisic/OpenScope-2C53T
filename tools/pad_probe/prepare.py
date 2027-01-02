"""Apply the bench-only changes in a private copy."""
from pathlib import Path
import sys, os

def replace(s, needle, replacement):
    if s.count(needle) != 1:
        raise ValueError(f"source changed: {needle}")
    return s.replace(needle, replacement)

rtl = Path("rtl/cap3_top.v")
s = replace(rtl.read_text(), "    input  wire       sclk,", """    input wire [3:0] pad_in,
    input  wire       sclk,""")
s = replace(s, "    reg  [7:0]  diag_q;", """    reg [3:0] pad_meta, pad_sync;
    always @(posedge sclk) begin
        pad_meta <= pad_in;
        pad_sync <= pad_meta;
    end
    reg  [7:0]  diag_q;""")
s = replace(s, "                 default: diag_q <= 8'h80;", """                 13'd32:  diag_q <= 8'hB7;
                 13'd33:  diag_q <= {~pad_sync, pad_sync};
                 default: diag_q <= 8'h80;""")
rate = os.getenv("PAD_RATE") == "1"
master = os.getenv("PAD_RATE") == "2"
triple = os.getenv("PAD_RATE") == "3"
if triple:
    s = replace(s, "input wire [3:0] pad_in,", """input wire link_clk,
    output wire link_d2, link_d1, link_d0,""")
    s = replace(s, "    reg [3:0] pad_meta, pad_sync;",
                Path(__file__).with_name("triple").joinpath("tx.vh").read_text() + """
    wire [3:0] pad_in = {3'b010,~link_active};
    reg [3:0] pad_meta, pad_sync;""")
    s = replace(s, "8'hB7", "8'hBA")
if master:
    s = replace(s, "input wire [3:0] pad_in,", "output wire [3:0] iq_pins,")
    s = replace(s, "    reg [3:0] pad_meta, pad_sync;",
                Path(__file__).with_name("i2s").joinpath("master.vh").read_text() + """
    wire [3:0] pad_in = iq_setting;
    reg [3:0] pad_meta, pad_sync;""")
    s = replace(s, "8'hB7", "8'hB9")
if rate:
    s = replace(s, "input wire [3:0] pad_in,", """input wire link_cs, link_clk,
    output wire link_d1, link_d0,""")
    s = replace(s, "    reg [3:0] pad_meta, pad_sync;",
                Path(__file__).with_name("rate").joinpath("tx.vh").read_text() + """
    wire [3:0] pad_in = {2'b10,link_clk,link_cs};
    reg [3:0] pad_meta, pad_sync;""")
    s = replace(s, "8'hB7", "8'hB8")
if rate or master or triple:
    # Make room for the bench transmitter by omitting the scope frequency counter.
    first=s.index("                 13'd30:  diag_q <= 8'hC1;")
    last=s.index("`endif", first)
    s=s[:first] + s[last:]
if rate or triple:
    with open("clocks.sdc", "a") as out:
        print("\ncreate_clock -period 11.0 [get_ports link_clk]",file=out)
if os.getenv("WIRELESS") == "1":
    rtl = Path("rtl/sdr_top.v")
    s = rtl.read_text().split("    reg [6:0] div=0;")[0]
    s = replace(s,"input wire sclk,", "input wire link_clk, output wire link_d2,link_d1,link_d0, input wire sclk,")
    s = replace(s,"    assign ior1a=!adc_q;", "    reg clkoutd=0; always #4 clkoutd=~clkoutd;\n    assign ior1a=!adc_q;")
    s = replace(s,"8'hd1","8'he7")
    s += Path(__file__).with_name("wireless").joinpath("radio.vh").read_text()
rtl.write_text(s)
with open("cap3.cst", "a") as out:
    for bit, loc in enumerate((44, 45, 47, 48)):
        if master:
            print(f'\nIO_LOC "iq_pins[{bit}]" {loc};', file=out)
            print(f'IO_PORT "iq_pins[{bit}]" IO_TYPE=LVCMOS33 PULL_MODE=NONE DRIVE=4 SLEW_RATE=SLOW;', file=out)
            continue
        if triple:
            name = ("link_d2", "link_clk", "link_d1", "link_d0")[bit]
            attrs = "UP" if bit==1 else "NONE DRIVE=4 SLEW_RATE=SLOW"
            print(f'\nIO_LOC "{name}" {loc};', file=out)
            print(f'IO_PORT "{name}" IO_TYPE=LVCMOS33 PULL_MODE={attrs};', file=out)
            continue
        if rate:
            name = ("link_cs", "link_clk", "link_d1", "link_d0")[bit]
            attrs = ("UP", "DOWN", "NONE DRIVE=4 SLEW_RATE=SLOW", "NONE DRIVE=4 SLEW_RATE=SLOW")[bit]
            print(f'\nIO_LOC "{name}" {loc};', file=out)
            print(f'IO_PORT "{name}" IO_TYPE=LVCMOS33 PULL_MODE={attrs};', file=out)
            continue
        print(f'\nIO_LOC "pad_in[{bit}]" {loc};', file=out)
        print(f'IO_PORT "pad_in[{bit}]" IO_TYPE=LVCMOS33 PULL_MODE=NONE;', file=out)

# The stock CFG copy reinstates JTAG_EN after --jtag_as_gpio. Omit only that field.
src = Path(sys.argv[1]).read_text()
idx = src.index("                    for key, bits in db.shortval[tt]['CFG'].items():",
                src.index("if os.environ.get('GOWIN_PACK_STOCK_CFG')"))
pos = src.index("\n", idx)
Path("pack_test.py").write_text(src[:pos]+"\n                        if li[key[0]] == (21,1): continue"+src[pos:])
