"""Keep direct input flops on their own edge of the QN48 device."""
import json
import sys
from pathlib import Path

path = Path(sys.argv[1])
design = json.loads(path.read_text())
cells = design["modules"]["can_top"]["cells"]
# Match the IBUF by its actual input net, independent of Yosys cell names.
ports = design["modules"]["can_top"]["ports"]
pads = {}
for pin, x, rows in (("adc_d", 1, [16,16,14,14,10,10,5,5]),
                     ("adc2_d", 18, [12,10,10,4,4,2,2]), ("ior1b", 18, [1])):
    for i, row in enumerate(rows):
        pads[ports[pin]["bits"][i]] = f"X{x}Y{row}/DFF{i % 2}"
sites = {c["connections"]["O"][0]: pads[c["connections"]["I"][0]]
         for c in cells.values() if c["type"] == "IBUF" and c["connections"]["I"][0] in pads}
if len(pads) != 16 or len(sites) != 16 or len(set(sites.values())) != 16:
    raise ValueError("Missing or duplicated CAN input pad")
placed = set()
for c in cells.values():
    if c["type"].startswith("DFF") and c["connections"]["D"][0] in sites:
        net = c["connections"]["D"][0]
        if net in placed:
            raise ValueError("Duplicate CAN input register")
        c["attributes"]["BEL"] = sites[net]
        placed.add(net)
if len(placed) != 16:
    raise ValueError("Missing CAN input register")
path.write_text(json.dumps(design))
