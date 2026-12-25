"""Bench regression for the classic D1 Mini ESP32. Requires pyserial and USB only."""
import argparse
import re
import time

import serial

PINS = (18, 19, 23, 26)
IDLE = "HI-Z in=1 oe=0 peripheral=0 invert=0 up=0 down=0 level="


def command(port, cmd, lines=4):
    print(">", cmd)
    port.write((cmd + "\n").encode())
    result = [port.readline().decode().strip() for _ in range(lines)]
    print(*result, sep="\n")
    return result


def pins(port, active=()):
    for i, line in enumerate(command(port, "pins")):
        prefix = f"CH{i+1} GPIO{PINS[i]} "
        if i in active:
            assert line.startswith(prefix + "NOT-HI-Z "), line
        else:
            assert line in [prefix + IDLE + bit for bit in "01"], line


def released(port):
    assert command(port, "status") == [
        f"CH{i+1} GPIO{pin} OFF" for i, pin in enumerate(PINS)]
    pins(port)


def reset(port):
    port.reset_input_buffer()
    # Reassert DTR after each RTS transition for USB bridges that latch
    # both modem-control lines together. Keep GPIO0 out of download mode.
    port.rts = True
    port.dtr = False
    time.sleep(.25)
    port.rts = False
    port.dtr = False
    time.sleep(.8)
    boot = port.read_until(b"CH4 GPIO26 HI-Z")
    boot += port.readline()
    print(boot.decode(errors="replace"))
    assert b"D1 Mini ESP32 signal generator - outputs off" in boot
    assert boot.count(IDLE.encode()) == 4
    released(port)


def run(port):
    port.reset_input_buffer()
    released(port)
    for cmd in ("set 5 1000", "set 1 0", "set 2 100 100", "set 3 10000 extra", "set 4 1000 " + "0"*70):
        port.write((cmd + "\n").encode())
        time.sleep(.08)
        assert port.read_all().startswith(b"ERR"), cmd
    released(port)
    for i, pin in enumerate(PINS):
        freq = 1000 << i
        prefix = f"CH{i+1} GPIO{pin} "
        assert command(port, f"set {i+1} {freq}", 1) == [prefix + f"{freq} Hz 50.000%"]
        pins(port, [i])
        sample = command(port, "check")[i]
        assert re.fullmatch(prefix + r"\d+ edges in \d+ us, [\d.]+ Hz", sample), sample
        assert abs(float(sample.split()[-2]) - freq) < .02*freq
        assert command(port, f"off {i+1}", 1) == [prefix + "OFF"]
        released(port)
    command(port, "defaults")
    pins(port, range(4))
    command(port, "off")
    released(port)
    command(port, "defaults")
    pins(port, range(4))
    reset(port)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port")
    parser.add_argument("--usb-only", required=True, action="store_true",
                        help="I disconnected all four signals. The test drives every pin.")
    args = parser.parse_args()
    if not __debug__:
        parser.error("Tests require Python assertions")
    uart = serial.Serial(None, 115200, timeout=1.5, write_timeout=.5)
    uart.dtr = uart.rts = False
    uart.port = args.port
    with uart:
        time.sleep(.6)
        try:
            run(uart)
        finally:
            uart.reset_input_buffer()
            command(uart, "off")
            released(uart)
    print("PASS: reset, malformed commands, individual enables, edge counts and release")
