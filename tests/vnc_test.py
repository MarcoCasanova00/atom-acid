#!/usr/bin/env python3
"""Strict RFB client used to verify atom-acid's built-in VNC server."""
import socket
import struct
import sys
import time

from PIL import Image

HOST = "127.0.0.1"


class Client:
    def __init__(self, port):
        self.s = socket.create_connection((HOST, port), timeout=5)
        self.s.settimeout(5)
        self.buf = b""

    def recvn(self, n):
        while len(self.buf) < n:
            chunk = self.s.recv(65536)
            if not chunk:
                raise EOFError("server closed")
            self.buf += chunk
        out, self.buf = self.buf[:n], self.buf[n:]
        return out

    def handshake(self):
        ver = self.recvn(12)
        assert ver == b"RFB 003.008\n", ver
        self.s.sendall(b"RFB 003.008\n")
        n, = self.recvn(1)
        types = list(self.recvn(n))
        assert 1 in types, types
        self.s.sendall(b"\x01")  # None
        result, = struct.unpack(">I", self.recvn(4))
        assert result == 0, result
        self.s.sendall(b"\x01")  # shared
        w, h = struct.unpack(">HH", self.recvn(4))
        self.recvn(16)  # server pixel format
        nlen, = struct.unpack(">I", self.recvn(4))
        name = self.recvn(nlen)
        self.w, self.h = w, h
        return w, h, name

    def set_pixel_format(self, bpp=32, depth=24, big=False, shifts=(16, 8, 0),
                         maxima=(255, 255, 255)):
        fmt = struct.pack(">BBBBHHHBBB3x", bpp, depth, int(big), 1,
                          *maxima, *shifts)
        assert len(fmt) == 16
        self.s.sendall(b"\x00\x00\x00\x00" + fmt)

    def set_encodings(self, encodings=(0, 1, 2, 5, 6, 7, 16, -223)):
        self.s.sendall(b"\x02\x00" + struct.pack(">H", len(encodings)) +
                       b"".join(struct.pack(">i", e) for e in encodings))

    def frame(self, path=None, incremental=0):
        self.s.sendall(struct.pack(">BBHHHH", 3, incremental, 0, 0, self.w, self.h))
        typ, _ = struct.unpack(">BB", self.recvn(2))
        assert typ == 0, typ
        nrect, = struct.unpack(">H", self.recvn(2))
        assert nrect == 1, nrect
        x, y, w, h, enc = struct.unpack(">HHHHI", self.recvn(12))
        assert enc == 0, enc
        raw = self.recvn(w * h * 4)  # server default: 32 bpp LE, shifts 16/8/0
        if path:
            rgb = bytearray(w * h * 3)
            rgb[0::3] = raw[2::4]
            rgb[1::3] = raw[1::4]
            rgb[2::3] = raw[0::4]
            Image.frombytes("RGB", (w, h), bytes(rgb)).save(path)
        return raw

    def frame16(self, path=None):
        self.s.sendall(struct.pack(">BBHHHH", 3, 0, 0, 0, self.w, self.h))
        typ, _ = struct.unpack(">BB", self.recvn(2))
        assert typ == 0
        nrect, = struct.unpack(">H", self.recvn(2))
        assert nrect == 1
        x, y, w, h, enc = struct.unpack(">HHHHI", self.recvn(12))
        assert enc == 0
        raw = self.recvn(w * h * 2)
        if path:
            rgb = bytearray(w * h * 3)
            for i in range(w * h):
                v, = struct.unpack_from("<H", raw, i * 2)
                rgb[i * 3] = ((v >> 11) & 31) * 255 // 31
                rgb[i * 3 + 1] = ((v >> 5) & 63) * 255 // 63
                rgb[i * 3 + 2] = (v & 31) * 255 // 31
            Image.frombytes("RGB", (w, h), bytes(rgb)).save(path)
        return raw

    def read_update(self, path=None):
        typ, _ = struct.unpack(">BB", self.recvn(2))
        assert typ == 0, typ
        nrect, = struct.unpack(">H", self.recvn(2))
        assert nrect == 1, nrect
        x, y, w, h, enc = struct.unpack(">HHHHI", self.recvn(12))
        assert enc == 0, enc
        raw = self.recvn(w * h * 4)
        if path:
            rgb = bytearray(w * h * 3)
            rgb[0::3] = raw[2::4]
            rgb[1::3] = raw[1::4]
            rgb[2::3] = raw[0::4]
            Image.frombytes("RGB", (w, h), bytes(rgb)).save(path)
        return raw

    def enable_continuous(self, on=True):
        self.s.sendall(struct.pack(">BBHHHH", 150, int(on), 0, 0, self.w, self.h))

    def key(self, sym, down):
        self.s.sendall(struct.pack(">BBHI", 4, int(down), 0, sym))

    def tap(self, sym):
        self.key(sym, True)
        self.key(sym, False)

    def pointer(self, mask, x, y):
        self.s.sendall(struct.pack(">BBHH", 5, mask, x, y))

    def close(self):
        self.s.close()


def region(raw, w, x0, y0, x1, y1):
    out = bytearray()
    for y in range(y0, y1):
        out += raw[(y * w + x0) * 4:(y * w + x1) * 4]
    return bytes(out)


def main(port, out):
    c = Client(port)
    w, h, name = c.handshake()
    print("handshake ok:", w, h, name)
    assert (w, h) == (800, 480)

    c.set_encodings()

    # Stop playback first so frames only change when we interact.
    c.tap(ord(" "))
    time.sleep(0.15)
    base = c.frame(f"{out}-1.png")
    assert base == c.frame(), "screen changes while stopped (unexpected motion)"
    print("idle screen is stable ok")

    # Select DEC (row 3), then turn its encoder up twice.
    c.tap(ord("3"))
    time.sleep(0.1)
    after_sel = c.frame(f"{out}-2.png")
    assert after_sel != base, "selection key did nothing"
    for _ in range(2):
        c.tap(0xFF52)
    time.sleep(0.1)
    after_inc = c.frame(f"{out}-3.png")
    assert after_inc != after_sel, "Up key did not change the parameter"
    # Only the parameter area should differ, not the step grid.
    assert region(after_inc, w, 0, 40, 800, 250) == region(after_sel, w, 0, 40, 800, 250)
    print("keyboard select + increment ok (grid untouched)")

    # Drag up over the CUT row: selects CUT and raises cutoff.
    c.pointer(1, 60, 268)
    for y in range(264, 224, -4):
        c.pointer(1, 60, y)
    c.pointer(0, 60, 224)
    time.sleep(0.1)
    after_drag = c.frame(f"{out}-4.png")
    assert after_drag != after_inc, "pointer drag did not change the parameter"
    print("pointer drag ok")

    # Client-requested 16 bpp format, two frames back to back.
    c.set_pixel_format(16, 16, False, (11, 5, 0), (31, 63, 31))
    c.frame16(f"{out}-16.png")
    c.frame16()
    print("16bpp frames ok (2 consecutively, no desync)")

    # Back to 32 bpp; framing must survive the format switch.
    c.set_pixel_format()
    resumed = c.frame(f"{out}-5.png")
    assert len(resumed) == w * h * 4
    print("format switch back ok")

    # Playback toggles again without desync.
    c.tap(ord(" "))
    time.sleep(0.2)
    assert c.frame() != resumed, "space did not resume playback"
    print("space resumes playback ok")

    c.close()

    # Reconnect: server must survive a client disappearing mid-stream.
    c2 = Client(port)
    c2.handshake()
    c2.set_encodings()
    c2.enable_continuous(True)
    c2.s.settimeout(3)
    c2.read_update(f"{out}-continuous.png")
    print("continuous updates ok (unsolicited frame received)")

    # Turning continuous off must not desync the connection.
    c2.enable_continuous(False)
    while True:  # drain anything already in flight
        try:
            c2.read_update()
        except socket.timeout:
            break
    c2.s.settimeout(5)
    c2.frame()
    print("continuous off + request still ok")
    c2.close()
    print("reconnect ok")


if __name__ == "__main__":
    main(int(sys.argv[1]), sys.argv[2] if len(sys.argv) > 2 else "/tmp/opencode/vnc")
