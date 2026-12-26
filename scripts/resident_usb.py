"""RS2 service client. Uses the raw maintenance console after 'rsmaint'.
Normal application switches have no dependency on this tool."""
import argparse
from pathlib import Path
import secrets
import struct
import time
import zlib
import serial
import cdc_flash
from resident import MAP, check, APP

NAMES = [name for name, _, _ in MAP]
TARGETS = ['scope', 'instrument', 'streaming', 'radio', 'sdr', 'provision']


def message(op, tx=0, role=0, arg=0, data=b''):
    raw = struct.pack('<4I', op, tx, role, arg) + data
    return (raw + struct.pack('<I', zlib.crc32(raw))).hex().encode() + b'\n'


def exchange(port, op, *args):
    port.write(message(op, *args))
    if op == 6:
        return
    line = port.read_until(b'\n', 200)
    expected = {0:b'RS2 2C53T ', 1:b'ITEM ', 5:b'APPLY\r\n', 8:b'APPLY\r\n', 9:b'APPLY\r\n'}.get(op, b'OK\r\n')
    if not line.startswith(expected) or not line.endswith(b'\r\n'):
        raise RuntimeError(f'operation {op} refused or interrupted ({line!r}). Recheck status.')
    return line.decode('ascii').strip()


def status(port):
    line = exchange(port, 0)
    print(line)
    values = tuple(map(int, line.split()[2:]))
    if len(values) != 7:
        raise ValueError('unsupported RS2 version')
    return values


def stage(port, folder, target, gen):
    files = [check(i, (folder/(name+'.rs2')).read_bytes()) for i, name in enumerate(NAMES)]
    headers = b''.join(v[512:640] if i in APP else v[:128] for i,v in enumerate(files))
    tx = secrets.randbelow(0xffffffff)+1
    exchange(port, 2, tx, target, gen, headers)
    for i, data in enumerate(files):
        if i != target and (not i or target != 5):
            continue
        for pos in range(0,len(data),512):
            if pos % 32768 == 0:
                print(NAMES[i], pos, '/',len(data),flush=True)
            exchange(port, 3, tx, i, pos, data[pos:pos+512])
    exchange(port, 4, tx)
    # The first RS2 bridge reports the previous generation until it rescans
    # the journals. Force a read-only rescan on that bridge only. Provision
    # has no committed set yet, so VERIFY returns ERR in that one case.
    seen = status(port)
    if seen[0] == gen and seen[2:4] == (1, target) and seen[5] == tx:
        port.write(message(7))
        reply = port.read_until(b'\n', 200)
        if reply != (b'ERR\r\n' if target == 5 else b'OK\r\n'):
            raise RuntimeError('journal refresh failed, inspect list')
        seen = status(port)
    if seen[0] != gen+1 or seen[2:4] != (1, target) or seen[5] != tx:
        raise RuntimeError('device did not report the expected staged transaction')
    print('Verified staged transaction', tx, 'generation', gen+1)
    return tx


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--serial',required=True)
    parser.add_argument('action',choices=['enter','list','verify','stage','apply','resume','exit'])
    parser.add_argument('--set',type=Path)
    parser.add_argument('--role',choices=TARGETS)
    parser.add_argument('--confirm',type=int,help='transaction ID returned by stage')
    parser.add_argument('--replace-dispatcher', action='store_true',
                        help='authorize OpenScope replacement, may need factory IAP if interrupted')
    args=parser.parse_args()
    if args.replace_dispatcher != (args.action=='apply' and args.role=='scope'):
        parser.error('only scope apply requires --replace-dispatcher')
    ports=cdc_flash.stream_ports(args.serial)
    if len(ports)!=1:
        parser.error('expected one matching 2C53T')
    with serial.Serial(ports[0],115200,timeout=.2,write_timeout=2) as port:
        if args.action=='enter':
            if not cdc_flash.prepare_stream_shell(port):
                parser.error('idle OpenScope required')
            port.write(b'rsmaint\r\n')
            # The reset follows the acknowledgment in about 100 ms. A
            # 4096-byte read with a 200 ms timeout outlives the USB port.
            port.timeout = .7
            if b'RS2 maintenance' not in port.read_until(b'RS2 maintenance', 512):
                raise RuntimeError('maintenance entry unconfirmed')
            return
        time.sleep(.25)
        port.reset_input_buffer()
        port.timeout=3
        gen,active,phase,role,reason,tx,attempt=status(port)
        port.timeout=120  # The first packet can erase and copy almost 1 MiB.
        if args.action=='list':
            for i,name in enumerate(NAMES):
                print(name,exchange(port,1,0,i))
        elif args.action=='stage':
            if not args.role or not args.set:
                parser.error('specify --set and --role')
            stage(port,args.set,5 if args.role=='provision' else NAMES.index(args.role),gen)
        elif args.action=='verify':
            print(exchange(port,7))
        elif args.action in ('apply','resume'):
            resume = args.action=='resume'
            if not 0 <= role <= 5 or (resume and role == 0):
                parser.error('invalid update role or dispatcher resume')
            if (phase not in ((2,4) if resume else (1,))) or not tx or args.confirm!=tx or args.role!=('provision' if role==5 else NAMES[role]):
                parser.error('explicit staged --role and --confirm TRANSACTION required')
            print(exchange(port,8 if resume else 9 if role==0 else 5,tx,role,gen))
        elif args.action=='exit':
            exchange(port,6)


if __name__=='__main__':
    main()
