"""Run the real Python handoff script against the C firmware dispatcher."""
from pathlib import Path
import subprocess
import sys
from contextlib import redirect_stdout
import io
import json
import tempfile
from unittest.mock import patch
import gpu_bench
import gpu_games
import gpu_controls
import gpu_pilot


class Firmware:
    def __init__(self, process):
        self.process = process

    def write(self, data):
        written = self.process.stdin.write(data)
        self.process.stdin.flush()
        return written

    def read_until(self, sep, size):
        assert sep == b'\n'
        return self.process.stdout.readline(size)

    def advance(self, seconds):
        self.write(f'@{round(seconds*1000)}\n'.encode())
        assert self.read_until(b'\n', 32) == b'TICK\n'


def acceptance(executable):
    """Model the elapsed host waits. The frame time is a fixture, never a measurement."""
    with subprocess.Popen([executable, '--render'], stdin=subprocess.PIPE, stdout=subprocess.PIPE) as process:
        port = Firmware(process)
        seconds = 0

        def wait(duration):
            nonlocal seconds
            port.advance(duration)
            seconds += duration

        try:
            # Launch the interactive paths with the actual renderer attached.
            gpu_controls.test(port, port.advance)
            with tempfile.TemporaryDirectory() as output, patch.object(gpu_bench, 'time') as clock:
                clock.sleep.side_effect = wait
                clock.monotonic.side_effect = lambda: seconds
                for speed, busy in ((30, False), (48, True), (60, True)):
                    folder = Path(output)/str(speed)
                    with redirect_stdout(io.StringIO()):
                        scenes = gpu_games.run(port, folder, speed, 4, busy)
                    assert len(scenes) == 18 and all(scene['fps'] == 40 for scene in scenes)
                    assert json.loads((folder/'scenes.json').read_text()) == scenes
                    records = [json.loads(row) for row in (folder/'trials.jsonl').read_text().splitlines()]
                    assert [row['path'] for row in records[:5]] == [
                        'ram', 'compare', 'racecheck', 'racecheck', 'islandcheck']
                    assert records[-1]['path'] == 'ram'
                    assert [(r['path'], r['pat']) for r in records[5:-1]] == [
                        (path, preset) for _, path, preset in gpu_games.SCENES21]
                    for row in records[5:-1]:
                        assert row['frames'] == 160 and row['sclk_khz'] == speed*1000
                        assert (row['queries'] > 0) == busy
                        assert row['profile']['peak'] > 0 and not row['stalls']
        finally:
            process.stdin.close()
        if process.wait(timeout=5):
            raise RuntimeError('render harness failed')
    print('PASS 18 scenes at all three SPI rates through command, render and DMA handlers')


if __name__ == '__main__':
    if sys.argv[2:] == ['--city']:
        with subprocess.Popen([str(Path(sys.argv[1]).resolve()), '--render'],
                              stdin=subprocess.PIPE, stdout=subprocess.PIPE) as process:
            port = Firmware(process)
            try:
                gpu_controls.test(port, port.advance)
            finally:
                process.stdin.close()
            if process.wait(timeout=5):
                raise RuntimeError('city harness failed')
        print('PASS Palm Quay and Ridge Run controls through the C renderer and DMA handlers')
        sys.exit(0)
    with subprocess.Popen([str(Path(sys.argv[1]).resolve()), '--bridge'],
                          stdin=subprocess.PIPE, stdout=subprocess.PIPE) as process:
        port = Firmware(process)
        try:
            for i in range(50):
                gpu_controls.test(port, port.advance)
            for course in (0, 1):
                result = gpu_pilot.race(port, course, port.advance)
                assert result['fps'] == 40 and result['finish']['pos'] == 1
            print('PASS two complete pilot runs through the C command handler')
        finally:
            process.stdin.close()
        if process.wait(timeout=5):
            raise RuntimeError('session harness failed')
        print('PASS 100 simulated game launches, controls and clock returns')
    acceptance(str(Path(sys.argv[1]).resolve()))
