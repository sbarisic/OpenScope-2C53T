"""Set a candidate output divider, then decode the packed PLL independently.

CLKOUTD measured 125 MHz with stock. Only the output divider hypothesis
changes. Boot must measure the result against the MCU before trusting it.
"""
import importlib.resources as ir
import json
import sys
from pathlib import Path
from stock_pll import fields, tile, load_chipdb

operation, stock, path = sys.argv[1:]
db = load_chipdb(str(ir.files('apycula') / 'GW1N-2.msgpack.xz'))
config = fields(db, tile(db, stock))
if config['DIVC'] != 4 or config['DIVD'] != 4:
    sys.exit('unexpected clock reference')
config['DIVC'] = 5
if operation == 'inject':
    design = json.loads(Path(path).read_text())
    pll, = [c for m in design['modules'].values() for c in m.get('cells',{}).values()
            if c.get('type')=='rPLL']
    pll['parameters'].update({'RAW_'+k:str(int(v)) for k,v in config.items()})
    Path(path).write_text(json.dumps(design))
elif operation!='verify' or fields(db,tile(db,path))!=config:
    sys.exit('packed PLL mismatch')
