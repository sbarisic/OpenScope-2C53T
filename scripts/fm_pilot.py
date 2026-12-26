"""Measure the FM stereo pilot on a connected 2C53T. Save no programme audio."""
import argparse
import csv
from pathlib import Path
import re
import time

import numpy as np
from scipy import signal
from scipy.io import wavfile
import serial
import sdr


def fields(text):
    return dict(re.findall(r'(\w+)=(\w+)', text))


def measure(link, khz, packets):
    sdr.request(link, f'dial {khz}')
    time.sleep(.25)
    state = fields(sdr.request(link, 'status')[0])
    if int(state['dial']) != khz or state['wide'] != '1':
        raise ValueError('FM tuning failed')
    print(khz, state['center'], flush=True)
    # Each 50 ms packet has exactly 950 pilot cycles. Mix to complex DC
    # and keep only a narrow band around the pilot, carrying FIR history.
    lo = 2*np.exp(-2j*np.pi*19000*np.arange(2500)/50000)
    taps = signal.firwin(1001, 250, fs=50000, window=('kaiser', 10))
    history = np.zeros(1000, complex)
    expected = None
    samples, records = [], []
    for _ in range(packets):
        header, data = sdr.request(link, 'audio')
        meta = fields(header)
        key = (int(meta['epoch']), int(meta['first']))
        if int(meta['rate']) != 50000 or int(meta['dial']) != khz:
            raise ValueError('Receiver changed during capture')
        if expected is not None and key != expected:
            raise ValueError(f'Audio discontinuity {expected} -> {key}')
        expected = key[0], (key[1]+2500) & 0xffffffff
        x = np.concatenate((history, lo * np.frombuffer(data, '<i2')))
        history = x[-1000:]
        base = signal.upfirdn(taps, x, down=25)[40:140]
        samples.append(base)
        records.append([khz, state['center'], *key, meta['pilot'], meta['pi'],
                        round(abs(base.mean()), 2)])
    print('PI', sorted(set(r[5] for r in records)), flush=True)
    # Use the same one-second interval from every dwell. Preserve the
    # relative levels and phase, shifting 19 kHz to 1 kHz for audition.
    x = signal.resample_poly(np.concatenate(samples)[1000:3000], 4, 1)
    tone = (x*np.exp(2j*np.pi*np.arange(8000)/8)).real
    edge = np.sin(np.linspace(0, np.pi/2, 160))**2
    tone[:160] *= edge
    tone[-160:] *= edge[::-1]
    return records, tone


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--serial', required=True)
    parser.add_argument('--out', required=True, type=Path)
    args = parser.parse_args()
    ports = sdr.stream_ports(args.serial)
    if len(ports) != 1:
        parser.error('expected one connected receiver')
    rows, clips = [], []
    with serial.Serial(ports[0], 115200, timeout=1.5, write_timeout=1) as link:
        time.sleep(.3)
        link.reset_input_buffer()
        initial = fields(sdr.request(link, 'status')[0])
        if initial.get('wide') != '1' or initial.get('volume') == '0':
            parser.error('open FM Radio and set a nonzero receiver volume')
        try:
            for khz in [105000, 92900, 94600, 105400, 107100, 105000]:
                data, clip = measure(link, khz, 40 if khz == 105000 else 160)
                rows.extend(data)
                clips.append(clip)
            final = fields(sdr.request(link, 'status')[0])
            for k in ('drops', 'gaps'):
                print(k, int(final[k])-int(initial[k]))
        finally:
            sdr.request(link, 'dial '+initial['dial'])
    args.out.mkdir(exist_ok=True, parents=True)
    with (args.out/'packets.csv').open('w', newline='') as fp:
        writer = csv.writer(fp, lineterminator='\n')
        writer.writerow(['dial_kHz', 'alias_Hz', 'epoch', 'first_sample',
                         'pilot_score', 'PI_hex', 'pilot_peak_counts'])
        writer.writerows(rows)
    y = np.concatenate(clips)
    gain = 5000 / max(1, np.max(np.abs(y)))
    wavfile.write(args.out/'pilot.wav', 8000, np.rint(y*gain).astype('<i2'))


if __name__ == '__main__':
    main()
