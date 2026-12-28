"""Exercise the RS3 backup transport against synthetic data or private captures."""
import argparse
from pathlib import Path
import struct
import sys
import tempfile
from unittest.mock import patch

import gpu_recovery as recovery
import rs3_usb

sys.path.insert(0,str(recovery.rs3.ROOT/'tools/openscope_host'))
from openscope.device import Device


class Replay:
    port = 'SIMULATED'
    enabled = False
    mode = 1

    def __init__(self, blocks):
        self.internal, self.external = blocks[0], b''.join(blocks[1:])
        self.pending = b''
        self.chunks = self.rows = 0

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        pass

    def close(self):
        pass

    def reset_input_buffer(self):
        self.pending = b''

    def flush(self):
        pass

    @property
    def in_waiting(self):
        return len(self.pending)

    def shell(self, command):
        assert command == 'gen status'
        return f'probe=0 output={int(self.enabled)}\r\nGEN state=0'

    def info(self, port, command):
        assert self is port and command == 'info'
        return 1, f'RS3 app=scope gen=12 abi=1 library=xxxx mode={self.mode}\r\n'

    def write(self, request):
        assert not self.pending, 'unconsumed prompt'
        op, sub, address, count = request.split()
        a = int(address, 16)
        if (op, sub) == (b'flash', b'dump'):
            assert a==0xd00000+self.chunks*4096 and count==b'4096'
            i = self.chunks*4096
            self.pending = b'FLASHDUMP 4096\r\n'+self.external[i:i+4096]+b'\r\n> '
            self.chunks += 1
        else:
            assert (op, sub) == (b'mem', b'read')
            assert a==0x08000000+self.rows*256 and count==b'64'
            for i in range(0,256,16):
                words = struct.unpack_from('<4I',self.internal,self.rows*256+i)
                row = f'0x{a+i:08X}:' + ''.join(f' {x:08X}' for x in words)
                self.pending += row.encode()+b'\r\n'
            self.pending += b'> '
            self.rows += 1
        return len(request)

    def read(self, size):
        n = min(size,127)
        data, self.pending = self.pending[:n], self.pending[n:]
        return data


def run(folder):
    names = ('internal.bin', *recovery.SLOTS)
    simulated = bytes(range(256))*4096
    blocks = [(folder/file).read_bytes() for file in names] if folder else [
        simulated, simulated[::-1], bytes(1 << 20)]
    device = Replay(blocks)
    with tempfile.TemporaryDirectory() as tmp, \
            patch.object(rs3_usb, 'connect', return_value=device), \
            patch.object(rs3_usb, 'control', side_effect=device.info), \
            patch.object(Device, 'open', return_value=device), \
            patch.object(recovery.time, 'sleep'):
        out = Path(tmp)
        for device.mode,device.enabled in ((10,False),(1,True)):
            try:
                recovery.capture(out,'TEST')
            except ValueError:
                assert not device.chunks and not list(out.iterdir())
            else:
                raise AssertionError('unsafe preflight accepted')
        device.enabled = False
        recovery.capture(out,'TEST')
        assert device.chunks==512 and device.rows==4096
        for file,expected in zip(names,blocks):
            assert (out/file).read_bytes()==expected
        assert (out/'identity.txt').read_text()=='TEST 12\n'
    print('PASS 512 cache chunks, 4096 internal reads, trailing prompt and preflight checks')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--replay',type=Path)
    run(parser.parse_args().replay)
