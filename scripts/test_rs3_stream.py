"""Bench check on the waiting USB Streaming screen with CH1 disconnected.
Starts brief AC-coupled sessions and leaves the stream stopped.
"""

import argparse
import time, struct, secrets, zlib, functools, operator
import rs3_usb as usb

xor = lambda b: functools.reduce(operator.xor, b, 0)


def send(io, cmd, p):
    f = struct.pack(">BH", cmd, len(p)) + p
    io.write(b"\xaa" + f + bytes([xor(f)]))


def get(io):
    h = io.read(4)
    assert h[:1] == b"\xaa" and len(h) == 4, h
    n = int.from_bytes(h[2:], "big")
    assert n < 8192
    b = io.read(n + 1)
    assert len(b) == n + 1 and not xor(h[1:] + b)
    return h[1], b[:-1]


def main():
    if not __debug__:
        raise RuntimeError("run without -O")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--serial", required=True)
    parser.add_argument("--exit", action="store_true", help="return to instrument after successful stop")
    args = parser.parse_args()
    if not args.serial.strip():
        parser.error("USB serial required")
    with usb.connect(args.serial, 10) as io:
        time.sleep(0.25)
        io.reset_input_buffer()
        send(io, 0x30, b"\x01")
        cmd, b = get(io)
        assert cmd == 0xA0 and b[1] == 1, b
        for version, d in ((1, 50), (2, 50), (2, 25)):
            sid = secrets.token_bytes(4)
            send(io, 0x31, sid + bytes([0, 1, 0, d, 1])[: 3 if version == 1 else 5])
            start = time.monotonic()
            count = 0
            sent = 0
            replies = 0
            stop = False
            while time.monotonic() - start < 5:
                cmd, b = get(io)
                if cmd == 0xA1:
                    assert b[0] == version and b[4:8] == sid
                    if b[1] != 2:
                        print(
                            "V",
                            version,
                            12500000 // d,
                            "samples/s",
                            count * 512,
                            "samples",
                            replies,
                            "responses",
                            struct.unpack_from("<QQQI", b, 16),
                            "state",
                            b[:4],
                        )
                        assert stop and replies == 2 and b[1] == 1 and not any(b[24:44])
                        break
                elif cmd == 0xA2:
                    assert zlib.crc32(b[:-4]) == int.from_bytes(b[-4:], "little") and b[4:8] == sid
                    assert struct.unpack_from("<QI", b, 8) == (count * 512, count)
                    count += 1
                elif cmd == 0xA7:
                    assert b[:10] == req and zlib.crc32(b[:-4]) == int.from_bytes(b[-4:], "little")
                    assert b[10:12] == bytes([replies, 2]) and not any(b[12:20])
                    replies += 1
                else:
                    raise ValueError((cmd, b[:32]))
                elapsed = time.monotonic() - start
                if sent < 2 and sent == replies and elapsed > 0.4 + 0.55 * sent:
                    req = sid + bytes([3, 9 if sent else 0]) + secrets.token_bytes(4)
                    send(io, 0x36, req)
                    sent += 1
                if not stop and elapsed > 1.8:
                    send(io, 0x32, sid)
                    stop = True
            else:
                raise TimeoutError
            time.sleep(0.2)
        if args.exit:
            send(io, 0x34, b"FWC1")


if __name__ == "__main__":
    main()
