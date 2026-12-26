"""Live OpenScope FM receiver. The serial reader and audio callback never wait for the UI."""
import argparse
from collections import deque
import queue
import re
import threading
import time

import numpy as np
from scipy import signal
import serial
import sounddevice as sd

import sdr


class Audio:
    """One 50 ms packet becomes 2400 frames. Carry FIR history across packets."""
    def __init__(self):
        # 24/25 conversion at 1.2 MHz intermediate rate. Reject the 19 kHz
        # pilot and stereo difference channel before the 48 kHz audio device.
        self.taps = signal.firwin(1801, 16100, fs=1200000, window=('kaiser', 8))
        self.frames = deque()
        self.lock = threading.Lock()
        self.gain = .35
        self.gaps = self.underruns = self.packets = self.played = 0
        self.reset()

    def reset(self):
        self.history = np.zeros(100)
        self.expected = None
        with self.lock:
            self.frames.clear()
            self.running = False

    def feed(self, meta, pcm):
        if len(pcm) != 5000 or int(meta['rate']) != 50000:
            raise ValueError('Unsupported FM sample format')
        key = (int(meta['epoch']), int(meta['first']))
        if self.expected and self.expected != key:
            if key[0] == self.expected[0]:
                self.gaps += 1
            self.reset()
        self.expected = key[0], (key[1] + 2500) & 0xffffffff
        samples = np.frombuffer(pcm, '<i2') / 32768.
        x = np.concatenate((self.history, samples))
        self.history = x[-100:].copy()
        y = signal.upfirdn(self.taps * 24, x, up=24, down=25)[96:2496]
        self.packets += 1
        with self.lock:
            # Discard stale audio after a suspended or blocked Windows device.
            if len(self.frames) >= 7:
                self.frames.popleft()
                self.gaps += 1
            self.frames.append(y.astype(np.float32))

    def output(self, out, count, timing, flags):
        out.fill(0)
        with self.lock:
            if not self.running and len(self.frames) < 3:
                return
            self.running = True
            if flags.output_underflow:
                self.underruns += 1
            pos = 0
            while pos < count and self.frames:
                data = self.frames.popleft()
                n = min(count-pos, len(data))
                out[pos:pos+n, 0] = data[:n] * self.gain
                pos += n
                if n < len(data):
                    self.frames.appendleft(data[n:])
            self.played += pos
            if pos < count:
                self.underruns += 1
                self.running = False


def receiver(port, audio, stop, controls, report):
    with serial.Serial(port, 115200, timeout=1.5, write_timeout=1) as link:
        time.sleep(.3)
        link.reset_input_buffer()
        state = sdr.request(link, 'status')[0]
        if 'view=8 ' not in state:
            sdr.request(link, 'view fm')
            time.sleep(.2)
        with sd.OutputStream(channels=1, samplerate=48000, dtype='float32',
                             callback=audio.output, latency='low'):
            while not stop.is_set():
                if not controls.empty():
                    command = controls.get_nowait()
                    audio.reset()
                    sdr.request(link, command)
                try:
                    header, pcm = sdr.request(link, 'audio')
                except ValueError as exc:
                    if str(exc) != 'ERR seeking':
                        raise
                    audio.reset()
                    report('Seeking a stereo pilot…')
                    stop.wait(.1)
                    continue
                meta = dict(re.findall(r'(\w+)=(\w+)', header))
                audio.feed(meta, pcm)
                report(meta)


def main():
    import tkinter as tk
    from tkinter import ttk
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--serial', required=True)
    parser.add_argument('--log', help='Optional text diagnostics, no audio')
    args = parser.parse_args()
    root = tk.Tk()
    root.title('OpenScope  ·  FM Radio')
    root.resizable(False, False)
    box = ttk.Frame(root, padding=18)
    box.grid()
    audio = Audio()
    stop = threading.Event()
    controls = queue.Queue()
    updates = queue.SimpleQueue()
    state = tk.StringVar(value='Connecting…')
    dial = tk.StringVar(value='—  MHz')
    info = tk.StringVar()
    volume = tk.DoubleVar(value=35)
    ttk.Label(box, text='FNIRSI  2C53T     /     CH1     /     USB RADIO').grid(row=0, columnspan=4, sticky='w')
    ttk.Label(box, textvariable=dial, font=('Segoe UI', 28, 'bold')).grid(row=1, columnspan=4, pady=6)
    ttk.Label(box, textvariable=state, wraplength=355).grid(row=2, columnspan=4, pady=(0, 15))
    current = 105400

    def step(direction):
        nonlocal current
        current = 87500 + (current-87500+direction*100) % 20600
        controls.put(f'dial {current}')

    for i, (name, action) in enumerate([('− 100 kHz', lambda: step(-1)), ('+ 100 kHz', lambda: step(1)),
                                       ('Seek / stop', lambda: controls.put('seek')),
                                       ('105.4 MHz', lambda: controls.put('dial 105400'))]):
        ttk.Button(box, text=name, command=action, width=12).grid(row=3, column=i, padx=2)
    ttk.Label(box, text='PC volume').grid(row=4, column=0, sticky='w', pady=15)
    ttk.Scale(box, from_=0, to=100, variable=volume,
              command=lambda v: setattr(audio, 'gain', float(v)/100)).grid(row=4, column=1, columnspan=3, sticky='ew')
    ttk.Label(box, textvariable=info).grid(row=5, columnspan=4, sticky='w')
    log = open(args.log, 'a', encoding='utf8') if args.log else None

    def worker():
        try:
            ports = sdr.stream_ports(args.serial)
            if len(ports) != 1:
                raise RuntimeError('Connect the receiver by USB and open Radio.')
            receiver(ports[0], audio, stop, controls, updates.put)
        except Exception as exc:
            updates.put(f'Stopped · {exc}')

    logged = None

    def refresh():
        nonlocal current, logged
        while not updates.empty():
            item = updates.get_nowait()
            if isinstance(item, str):
                state.set(item)
            else:
                current = int(item['dial'])
                dial.set(f'{current/1000:.2f} MHz')
                pilot = 'Stereo pilot' if int(item['pilot']) >= 5 else 'No pilot'
                pi = 'PI ' + item['pi'] if item['pi'] != '0000' else 'Waiting for RDS'
                state.set(f"{pilot}    ·    {pi}    ·    Receiver volume {item['volume']}/10")
        info.set(f'48 kHz mono    ·    {audio.played/48000:.0f} s played    ·    {audio.gaps} gaps    ·    {audio.underruns} underruns')
        marker = audio.packets // 60, state.get().startswith("Stopped")
        if log and logged != marker:
            logged = marker
            print(time.time(), dial.get(), state.get(), info.get(), file=log, flush=True)
        root.after(160, refresh)

    thread = threading.Thread(target=worker, daemon=True)
    thread.start()
    refresh()
    root.mainloop()
    stop.set()
    thread.join(2)
    if log:
        log.close()


if __name__ == '__main__':
    main()
