"""Exercise the actual guest binaries and check the linked SDR keypad startup."""
import argparse
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
FW = ROOT / 'firmware'


def check_keys(elf):
    listing = subprocess.check_output(['arm-none-eabi-objdump', '-d', elf], text=True)
    # Both calls must occur in order within the screen task. A running USB
    # shell and a passing ramp test cannot detect an uninitialized keypad.
    task = re.search(r'<display(?:\.[^>]*)?>:\n(.*?)(?:\n\n|\Z)', listing, re.S)
    calls = re.findall(r'\bbl(?:\.w)?\s+\w+ <(button_scan_\w+)>', task[1]) if task else []
    if calls[:2] != ['button_scan_init', 'button_scan_start']:
        raise SystemExit(f'SDR keypad setup missing or out of order: {calls}')
    print('PASS linked SDR keypad startup')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('instrument', type=Path)
    parser.add_argument('sdr', type=Path)
    args = parser.parse_args()
    if args.instrument.read_bytes()[512:516]==b'OSR2':
        from resident import check,MAP,APP
        from audit_firmware_memory import audit
        folder=args.instrument.parent
        for i,(name,_,_) in enumerate(MAP):
            data=check(i,(folder/(name+'.rs2')).read_bytes())
            if i in APP:
                elf=FW/('build-radio' if i else 'build-resident')/'firmware.elf'
                if i:
                    check_keys(elf)
                    if 'fwl_ram_install' in subprocess.check_output(['arm-none-eabi-nm',elf],text=True):
                        raise SystemExit('upper application has an installer')
                audit(elf,'resident')
                from resident import seal
                if data!=seal(i,elf.with_suffix('.bin').read_bytes()):
                    raise SystemExit('package does not match linked guest')
        subprocess.run([sys.executable, ROOT/'scripts/test_ramfunc_isolated.py',
                        '--check-bin',args.instrument,args.sdr],check=True)
        with tempfile.TemporaryDirectory() as tmp:
            binary=Path(tmp)/'resident'
            subprocess.run(['cc','-std=c11','-O2','-Wall','-Wextra','-Werror',
                            '-I'+str(FW/'src/drivers'),FW/'tests/test_resident.c','-o',binary],check=True)
            subprocess.run([binary],cwd=folder,check=True)
        return
    check_keys(args.sdr.with_suffix('.elf'))
    subprocess.run([sys.executable, ROOT/'scripts/test_ramfunc_isolated.py',
                    '--check-bin', args.instrument, args.sdr], check=True)
    with tempfile.TemporaryDirectory() as tmp:
        binary = Path(tmp)/'pair'
        for flags in ([], ['-DSDR_GUEST']):
            subprocess.run(['cc', '-Os', '-Wall', '-Werror', '-DFW_LOADER_HOST_TEST',
                            '-DPAIRED_APPS', *flags, '-I'+str(FW/'src/drivers'),
                            FW/'tests/test_app_pair.c', '-o', binary], check=True)
            subprocess.run([binary, args.instrument, args.sdr], check=True)


if __name__ == '__main__':
    main()
