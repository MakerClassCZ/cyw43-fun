"""Makes a board that runs examples/sdr look like an RTL-SDR in the network, for SDR++, GNU Radio, SDR#, gqrx ...
python rtl_tcp.py PORT [TCP port, 1234]     then choose the source RTL-TCP, address 127.0.0.1, 250000 samples a second
From Python:  r = Radio(PORT); r.send("F 2440000000"); r.read(100000) -> complex samples"""

import queue, socket, struct, sys, threading, time
import serial

RATE = 250000


class Radio:
    def __init__(self, port):
        self.serial = serial.Serial(port, 115200, timeout=0.5, write_timeout=2)
        self.serial.reset_input_buffer()
        self.data = bytearray()
        self.lost = self.gaps = 0
        self.number = None
        self.text = ""
        self.queue = queue.Queue()
        threading.Thread(target=self._read, daemon=True).start()

    def _read(self):  # always waiting for data, else the Pico has to keep them
        try:
            while True:
                d = self.serial.read(max(1, min(65536, self.serial.in_waiting)))
                if d:
                    self.queue.put(d)
        except Exception as e:
            self.queue.put(e)

    def block(self, wait=2.0):
        """the next bytes I, Q, I, Q ..., 127.5 = 0; None if nothing came in time"""
        end = time.time() + wait
        while time.time() < end:
            i = self.data.find(b"CYIQ")
            if i > 0:
                del self.data[:i]
            if i >= 0 and len(self.data) >= 16:
                n, text, number, lost = struct.unpack_from("<HHII", self.data, 4)
                if len(self.data) >= 16 + n:
                    d = bytes(self.data[16 : 16 + n])
                    del self.data[: 16 + n]
                    if text:
                        self.text = d.decode(errors="replace")
                        continue
                    if self.number is not None and number != (self.number + 1) & 0xFFFFFFFF:
                        self.gaps += 1
                    self.number, self.lost = number, lost
                    return d
            try:
                d = self.queue.get(timeout=max(0.01, end - time.time()))
            except queue.Empty:
                continue
            if isinstance(d, Exception):
                raise OSError(str(d))
            self.data += d
        return None

    def send(self, line):
        self.serial.write(line.encode() + b"\n")

    def ask(self, line, wait=2.0):  # throws samples away until the answer comes
        self.text = ""
        self.send(line)
        end = time.time() + wait
        while not self.text and time.time() < end:
            self.block(0.1)
        return self.text

    def read(self, n):
        import numpy as np

        d = bytearray()
        while len(d) < 2 * n:
            b = self.block()
            if b is None:
                raise OSError("no samples")
            d += b
        v = np.frombuffer(bytes(d[: 2 * n]), "u1").astype(np.float32) - 127.5
        return v[::2] + 1j * v[1::2]


def commands(client, lines, closed):  # what the program wants, as lines for the Pico
    d = b""
    wanted, ppm = 2440000000, 0
    try:
        while True:
            new = client.recv(1024)
            if not new:
                break
            d += new
            while len(d) >= 5:
                what, v = struct.unpack(">BI", d[:5])
                d = d[5:]
                if what in (1, 5):
                    if what == 1:
                        wanted = v
                    else:  # signed; positive = the crystal of the board is fast
                        ppm = struct.unpack(">i", struct.pack(">I", v))[0]
                    hz = round(wanted * (1 - ppm / 1e6))
                    if 2301000000 <= hz <= 2860000000:
                        lines.put("F %d" % hz)
                    else:
                        print("%.3f MHz is outside 2301 to 2860" % (hz / 1e6), flush=True)
                elif what == 2 and v != RATE:
                    print(
                        "the program wants %d samples a second, it gets %d" % (v, RATE), flush=True
                    )
                elif what == 4:  # tenths of dB
                    db = struct.unpack(">i", struct.pack(">I", v))[0] / 10
                    lines.put("G %d" % min(7, max(0, round(db / 3))))
                elif what == 13:
                    lines.put("G %d" % min(7, v))
    except OSError:
        pass
    closed.set()


def serve(port, tcp=1234):
    radio = Radio(port)
    server = socket.socket()
    server.bind(("127.0.0.1", tcp))  # this computer only
    server.listen(1)
    server.settimeout(0.5)  # so Ctrl+C works on Windows
    print("rtl_tcp on 127.0.0.1:%d" % tcp, flush=True)
    while True:
        try:
            client, _ = server.accept()
        except TimeoutError:
            continue
        client.settimeout(None)
        client.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        client.sendall(struct.pack(">4sII", b"RTL0", 5, 8))  # a tuner R820T, 8 gains
        lines, closed, sent = queue.Queue(), threading.Event(), 0
        lines.put("F 2440000000")
        threading.Thread(target=commands, args=(client, lines, closed), daemon=True).start()
        try:
            while not closed.is_set():
                while not lines.empty():
                    radio.send(lines.get())
                d = radio.block(0.5)
                if d:
                    client.sendall(d)
                    sent += len(d)
        except OSError as e:
            print(e, flush=True)
        client.close()
        radio.send("S")
        print("the program left after %.1f MB, %d gaps" % (sent / 1e6, radio.gaps), flush=True)


if __name__ == "__main__":
    serve(sys.argv[1], int(sys.argv[2]) if len(sys.argv) > 2 else 1234)
