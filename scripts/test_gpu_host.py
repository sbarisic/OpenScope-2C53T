"""Exercise the actual Python transports without opening a device."""
import io
import unittest
from unittest.mock import patch
from pathlib import Path
import tempfile
import zlib

import check_gpu
import gpu_bench as bench
import gpu_games as games
import gpu_capture as capture
import gpu_update as updater


class Console:
    def __init__(self):
        self.commands = []
        self.pending = b''
        self.running = b'old'
        self.staged = bytearray()
        self.image = b'\x41'*512
        self.fail_at = None
        self.snapshot = io.BytesIO()
        self.mv = 3780
        self.busy = False
        self.damaged_row = -1
        self.path = 'racecheck'

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        pass

    def reset_input_buffer(self):
        self.pending = b''

    def write(self, wire):
        assert wire.endswith(b'\n')
        line = wire[:-1].decode('ascii')
        self.commands.append(line)
        args = line.split()
        if line == '?':
            reply = 'GPU1 240MHz cpu profile'
        elif line == 'status':
            reply = (f'GPU1 busy={int(self.busy)} fault=0 abort=0 frames=1 err=0 '
                     f'path={self.path} pat=2 mv={self.mv} cycles=0:100')
        elif line == 'fw info':
            reply = f'GPUFW1 {len(self.running)} {zlib.crc32(self.running):08x} 122880'
        elif line.startswith('fw begin '):
            self.staged.clear()
            reply = 'READY'
        elif line.startswith('fw +'):
            assert int(args[1][1:], 16) == len(self.staged)
            self.staged.extend(bytes.fromhex(args[2]))
            reply = f'NEXT {len(self.staged)}'
        elif line.startswith('fw apply '):
            assert self.staged == self.image and int(args[-1], 16) == zlib.crc32(self.image)
            self.running = bytes(self.staged)
            reply = 'INSTALL'
        elif line == 'fw cancel':
            self.staged.clear()
            reply = 'OK'
        elif line.startswith('snap '):
            self.snapshot = io.BytesIO(b''.join(
                (y+(y==self.damaged_row)).to_bytes(2,'little')+bytes([y])*640
                for y in range(240)))
            reply = 'RGB565 320 240'
        else:
            reply = 'ERR'
        self.pending = (reply+'\n').encode()
        if self.fail_at and line.startswith(self.fail_at):
            self.pending = b''
        return len(wire)

    def read_until(self, sep, n):
        value,self.pending = self.pending,b''
        return value

    def read(self, n):
        return self.snapshot.read(n)


class HostTest(unittest.TestCase):
    def setUp(self):
        self.port = Console()

    def update(self, install):
        with tempfile.TemporaryDirectory() as d:
            file = Path(d)/"guest-gpu.bin"
            file.write_bytes(self.port.image)
            file.with_suffix('.elf.ram').write_text('')
            file.with_suffix('.elf.symbols').write_text('')
            with patch.object(updater,'connect',return_value=self.port), \
                 patch.object(check_gpu,'check'),patch('time.sleep'),patch('sys.stdout',new=io.StringIO()):
                updater.update('unit',file,install)

    def test_stage_only(self):
        self.update(False)
        self.assertEqual(self.port.running,b'old')
        self.assertEqual(self.port.commands[-1],'fw cancel')

    def test_apply_and_verify_once(self):
        self.update(True)
        self.update(True)
        self.assertEqual(self.port.running,self.port.image)
        self.assertEqual(sum(s.startswith('fw apply') for s in self.port.commands),1)

    def test_no_retry_after_lost_ack(self):
        for prefix in ('fw begin','fw +00018','fw apply'):
            self.port=Console()
            self.port.fail_at=prefix
            with self.assertRaises(RuntimeError):
                self.update(True)
            self.assertTrue(self.port.commands[-1].startswith(prefix))
            self.assertEqual(sum(s.startswith(prefix) for s in self.port.commands),1)

    def test_low_or_busy(self):
        for mv,busy in [(3499,False),(3700,True)]:
            self.port.mv,self.port.busy=mv,busy
            with self.assertRaises(ValueError):
                self.update(True)
            self.assertFalse(any(s.startswith('fw ') for s in self.port.commands))

    def test_rows(self):
        data = capture.capture(self.port,'racecheck',2)
        self.assertEqual(len(data),153600)
        self.assertEqual(data[-1],239)
        self.port.damaged_row=38
        with self.assertRaisesRegex(RuntimeError,'row 38'):
            capture.capture(self.port,'racecheck',2)
        self.port.damaged_row=-1
        self.port.path='compare'
        with self.assertRaises(RuntimeError):
            capture.capture(self.port,'racecheck',2)

    def test_png(self):
        import struct
        raw=bytearray(320*240*2)
        for i in range(65536):
            struct.pack_into('<H',raw,2*i,i)
        with self.assertRaises(ValueError):
            capture.png(raw[:-1])
        data=capture.png(raw)
        self.assertEqual(data[:8],b'\x89PNG\r\n\x1a\n')
        self.assertEqual(struct.unpack_from('>2I5B',data,16),(320,240,8,2,0,0,0))
        off=8
        for tag in (b'IHDR',b'IDAT',b'IEND'):
            length,kind=struct.unpack_from('>I4s',data,off)
            self.assertEqual(tag,kind)
            block=data[off+8:off+8+length]
            self.assertEqual(zlib.crc32(kind+block),struct.unpack_from('>I',data,off+8+length)[0])
            if kind==b'IDAT':
                rgb=zlib.decompress(block)
            off+=12+length
        self.assertEqual(off,len(data))
        self.assertEqual(len(rgb),240*961)
        for y in range(240):
            self.assertEqual(rgb[y*961],0)
            for x in range(320):
                r,g,b=struct.unpack_from('BBB',rgb,y*961+1+x*3)
                expected=struct.unpack_from('<H',raw,2*(320*y+x))[0]
                self.assertEqual(((r>>3)<<11)|((g>>2)<<5)|(b>>3),expected)

    def test_command_bounds(self):
        for s in ('a'*64, 'fw cancel\nstop', '\x00', 'x\r'):
            with self.assertRaises(ValueError):
                bench.query(self.port,s)
        self.assertFalse(self.port.commands)

    def test_bench_session(self):
        for speed, failure in ((48,None),(30,None),(48,'below'),(48,'stalls'),(30,'missing')):
            clock=240
            runs=[]
            pll=[]
            def query(port, line):
                nonlocal clock
                if line=='?':
                    return f'GPU1 {clock}MHz mesa profile islandfast race192 race120'
                if line=='usb':
                    stalled=int(failure=='stalls' and len(runs)>=3)
                    return f'CDC recovered=0 stalls={stalled} heals=0'
                if line in ('pll 192','pll 240'):
                    clock=int(line[4:])
                    pll.append(clock)
                    return 'OK'
                raise AssertionError(line)

            def measure(port, log, path, br, pat, duration, busy):
                self.assertEqual(clock//4 >> br,speed)
                self.assertEqual(busy, duration>0)
                runs.append((path,pat))
                if failure=='missing' and len(runs)==3:
                    raise TimeoutError('lost reply')
                p=dict(packets={'islandfast':169,'race192':204,'race120':147}.get(path,241),wire_per_frame=0,peak=200,quality=2,changes=0)
                return dict(sclk_khz=speed*1000,stack=1024,profile=p,frames=1,stalls=0,
                            fps=18 if failure=='below' else 32,p50_ms=30,p99_ms=33,max_ms=34)

            with tempfile.TemporaryDirectory() as d, patch.object(games,'query',query), \
                 patch.object(games,'record',measure):
                folder=Path(d)/'games'
                if failure:
                    with self.assertRaises((RuntimeError,TimeoutError)):
                        games.run(self.port,folder,speed,5,True)
                    self.assertEqual(len(runs),6 if failure=='below' else 3)
                else:
                    rows=games.run(self.port,folder,speed,5,True)
                    self.assertEqual(len(rows),len(games.SCENES))
                    self.assertEqual(pll,[] if speed==30 else [192,240])
                    self.assertEqual(runs[-1],('ram',7))
                    self.assertTrue((folder/'scenes.json').exists())
            self.assertFalse(any(c.startswith('fw apply') for c in self.port.commands))

    def test_installer(self):
        sym={'gpu_install':0x20000000,'gpu_wait':0x20000010,
             'gpu_program':0x20000020,'_edata':0x20000100}
        labels='20000000 <gpu_install>:\n20000010 <gpu_wait>:\n20000020 <gpu_program>:\n'
        check_gpu.check_installer(labels+'20000022:\tbl\t20000010 <gpu_wait>\n',sym)
        for bad in ['bl\t8007100','ldr.w\tr1, [pc, #8] @ 8007200 <text>', 'blx\tr3']:
            with self.assertRaises(ValueError):
                check_gpu.check_installer(labels+'20000022:\t'+bad,sym)


if __name__ == '__main__':
    unittest.main()
