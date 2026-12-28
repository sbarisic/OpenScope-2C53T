"""Qualify full-frame GPU1 transfers. Panel confirmation is a separate manual check."""
from pathlib import Path
import argparse
import time
from gpu_bench import connect, query, record


def qualify(port, log, br, path):
    def measure(mode, seconds=0, busy=False):
        return record(port, log, mode, br, 7, seconds, busy=busy)

    measure('ram')
    base = measure('baseline', 3)
    measure(path, 1)
    for i in range(3):
        result = measure(path, 30, i == 1)
        ratio = result['groups_s']/base['groups_s']
        print('retained', ratio, 'p99', result['p99_ms'], flush=True)
        if result['fps'] < 20 or ratio < .8:
            raise RuntimeError('below performance floor')
    measure('ram')


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('serial')
    p.add_argument('log', type=Path)
    p.add_argument('--br', type=int, choices=[0, 1], default=1)
    p.add_argument('--path', choices=['direct', 'lines'], default='direct')
    a = p.parse_args()
    with connect(a.serial, 4) as port:
        time.sleep(.2)
        port.reset_input_buffer()
        if not query(port, '?').startswith('GPU1 '):
            raise RuntimeError('wrong device')
        qualify(port, a.log, a.br, a.path)
