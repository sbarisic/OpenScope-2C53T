import json
from pathlib import Path
from apycula import bslib
import rs3

top = json.loads(Path("out/pnr.json").read_text())["modules"]["top"]
import os
if os.getenv("PAD_RATE") == "2":
    pins=top["ports"]["iq_pins"]
    assert pins["direction"]=="output" and len(pins["bits"])==4
    for i,net in enumerate(pins["bits"]):
        c,=[c for c in top["cells"].values() if c["connections"].get("O")==[net]]
        assert c["type"]=="TBUF" and c["attributes"]["NEXTPNR_BEL"]==("X8Y0/IOBB","X8Y0/IOBA","X6Y0/IOBB","X6Y0/IOBA")[i]
        assert all(k in c["attributes"] for k in ("&PULL_MODE=NONE","&DRIVE=4","&SLEW_RATE=SLOW"))
        if i==0: enable=c["connections"]["OEN"]
        assert c["connections"]["OEN"]==enable and isinstance(enable[0],int)
        print(i, "TBUF", c["attributes"]["NEXTPNR_BEL"],enable)
    pins={"direction":"input","bits":[]}
elif os.getenv("PAD_RATE") in ("1","3"):
    triple=os.getenv("PAD_RATE")=="3"
    fmax=json.loads(Path("out/report.json").read_text())["fmax"]
    print(fmax)
    for i,name in enumerate(("link_d2" if triple else "link_cs","link_clk","link_d1","link_d0")):
        port=top["ports"][name]
        pin = "I" if i==1 or (i==0 and not triple) else "O"
        cell, = [c for c in top["cells"].values() if c["connections"].get(pin)==port["bits"]]
        print(name, cell["type"], cell["attributes"]["NEXTPNR_BEL"])
        assert cell["attributes"]["NEXTPNR_BEL"]==("X8Y0/IOBB","X8Y0/IOBA","X6Y0/IOBB","X6Y0/IOBA")[i]
        assert cell["type"]==("IBUF" if pin=="I" else "TBUF")
        if triple and pin=="O":
            assert all(k in cell["attributes"] for k in ("&PULL_MODE=NONE","&DRIVE=4","&SLEW_RATE=SLOW"))
            if i==0: enable=cell["connections"]["OEN"]
            assert cell["connections"]["OEN"]==enable and isinstance(enable[0],int)
        if triple and i==1: assert "&PULL_MODE=UP" in cell["attributes"]
        if not triple and i==0:
            assert "&PULL_MODE=UP" in cell["attributes"]
            cs_net=cell["connections"]["O"]
        if not triple and i>=2:
            assert cell["connections"]["OEN"]==cs_net
            assert "&PULL_MODE=NONE" in cell["attributes"]
        if i==1:
            net=cell["connections"]["O"]
            assert any(n in fmax and fmax[n]["achieved"]>=90 for n,v in top["netnames"].items() if v["bits"]==net)
    pins={"direction":"input","bits":[]}
else:
    pins = top["ports"]["pad_in"]
assert pins["direction"] == "input" and len(pins["bits"]) == (0 if os.getenv("PAD_RATE") in ("1","2","3") else 4)
for i, net in enumerate(pins["bits"]):
    cell, = [c for c in top["cells"].values() if c["connections"].get("I") == [net]]
    attr = cell["attributes"]
    bel = ("X8Y0/IOBB","X8Y0/IOBA","X6Y0/IOBB","X6Y0/IOBA")[i]
    assert cell["type"] == "IBUF" and attr["NEXTPNR_BEL"] == bel
    assert [a for a in attr if a.startswith("&PULL_MODE=")] == ["&PULL_MODE=NONE"]
    print(i, bel, "IBUF no pull")
a, b = [bslib.read_bitstream("out/"+k+".fs")[0] for k in ("packed","pads")]
diff = [(i,j,int(u),int(w)) for i,(r,s) in enumerate(zip(a,b))
        for j,(u,w) in enumerate(zip(r,s)) if u!=w]
assert diff == [(3,30,1,0)] and b[3][21] == 1, diff[:10]
print("JTAG_EN cleared",diff)
rs3.ROOT = Path.cwd()
# Point only the packaging helper at the isolated output.
from fs2header import read_fs_bits
wire = read_fs_bits(Path("out/scope.fs"))[0]
Path('fpga').mkdir()
Path('fpga/out').symlink_to(Path.cwd() / 'out', target_is_directory=True)
data = rs3.seal(1)
assert rs3.check(1, data) == wire
Path("instrument.rs3").write_bytes(data)
print("Instrument bytes", len(data))
