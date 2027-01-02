"""Host-only checks for the packed PRBS and local loopback framing."""

import socket
import threading
import struct
import queue
import unittest
import bench

data = bench.reference()


class Fake:
    def __init__(self):
        self.q = queue.Queue()

    def write(self, cmd):
        if cmd == b"status\n":
            self.q.put(b"WB1 idle pins=1 net=1 ip=127.0.0.1")
            return
        _, tcp, fpga, rate, ms, token, host = cmd.split()

        def send():
            with socket.socket(
                socket.AF_INET, socket.SOCK_DGRAM if tcp == b"0" else socket.SOCK_STREAM
            ) as s:
                s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
                s.bind(("127.0.0.1", bench.PORT))
                s.settimeout(3)
                if int(tcp):
                    s.listen(1)
                self.q.put(b"READY")
                if int(tcp):
                    c, addr = s.accept()
                    c.recv(4, socket.MSG_WAITALL)
                else:
                    _, addr = s.recvfrom(4)
                for i in range(32):
                    packet = struct.pack("<II", int(token), i) + data[i % 8]
                    if int(tcp):
                        c.sendall(packet[:11])
                        c.sendall(packet[11:])
                    else:
                        if i == 3:
                            continue
                        if i == 5:
                            packet = packet[:-1] + bytes([packet[-1] ^ 1])
                        s.sendto(packet, addr)
                if int(tcp):
                    c.close()
            self.q.put(b"END sent=32 us=100000 blocks=4 err=0 pins=1")

        threading.Thread(target=send).start()

    @property
    def in_waiting(self):
        return self.q.qsize()

    def readline(self):
        return self.q.get(timeout=3)


class HostTest(unittest.TestCase):
    def test_reference(self):
        self.assertEqual(list(map(len, data)), [1440] * 8)
        self.assertEqual(data[0][:9], bytes.fromhex("0735a532e60e797aba"))

    def test_tcp_fragmentation(self):
        rec = bench.run(Fake(), data, "tcp", "fpga", 0, 100)
        self.assertTrue(rec["clean"])
        self.assertEqual(rec["received"], 32)
        self.assertFalse(rec["paced_ok"])

    def test_udp_missing_and_corrupt(self):
        rec = bench.run(Fake(), data, "udp", "fpga", 2000, 100)
        self.assertFalse(rec["clean"])
        self.assertFalse(rec["paced_ok"])
        self.assertEqual(rec["missing"], 2)
        self.assertEqual(rec["corrupt"], 1)


if __name__ == "__main__":
    unittest.main()
