"""Shows what a board with examples/sniffer_dual hears on two channels in Wireshark, or writes it to
a file.
python wireshark.py PORT [LOWER CHANNEL, 20] [-w file.pcap]
The other channel is the lower one + 2. In Wireshark the filter wpan-tap.ch_num == 22 shows one of
them. Thread and Zigbee encrypt: to read more than the headers, give Wireshark the keys of your
networks (Preferences, Protocols, IEEE 802.15.4 or Zigbee)."""

import os, shutil, struct, subprocess, sys, time
import serial

args = sys.argv[1:]
file = args.pop(args.index("-w") + 1) if "-w" in args else None
args = [a for a in args if a != "-w"]
if not args:
    sys.exit(__doc__)
port, lower = args[0], int(args[1]) if len(args) > 1 else 20
if not 11 <= lower <= 24:
    sys.exit("the lower channel is 11 to 24")
channels = lower, lower + 2

if file:
    out = open(file, "wb")
else:
    exe = r"C:\Program Files\Wireshark\Wireshark.exe"
    if not os.path.exists(exe):
        exe = shutil.which("wireshark")
        # on Windows the search begins in the current folder: do not run a program found there
        if not exe or os.path.dirname(os.path.abspath(exe)) == os.getcwd():
            sys.exit("Wireshark not found")
    out = subprocess.Popen([exe, "-k", "-i", "-"], stdin=subprocess.PIPE).stdin
out.write(struct.pack("<IHHiIII", 0xA1B2C3D4, 2, 4, 0, 0, 256, 283))  # pcap, IEEE 802.15.4 TAP

waiting = []  # (start, frame)


def write(until):  # frames come in the order of their ends, Wireshark wants that of their starts
    waiting.sort()
    while waiting and waiting[0][0] <= until:
        t, frame = waiting.pop(0)
        out.write(struct.pack("<IIII", t // 1000000, t % 1000000, len(frame), len(frame)) + frame)
    out.flush()


board = serial.Serial(port, 115200, timeout=0.1)
board.write(b"\nc %d\n" % lower)
last, end = None, 0
count = {c: [0, 0, 0] for c in channels}  # frames, wrong checksum, too slow
try:
    while True:
        line = board.readline().decode("ascii", "replace").split()
        if len(line) == 5 and line[0] == "F" and int(line[1]) in channels:
            channel, us, data = int(line[1]), int(line[2]), bytes.fromhex(line[4])
            if last is None:  # the clock of the chip began when the board started
                end = int(time.time() * 1e6)
            else:  # it has 32 bits, and a frame can be a bit older than the one before
                end += (us - last + (1 << 31)) % (1 << 32) - (1 << 31)
            last = us
            # the checksum is there and 16 bits; the strength in dBm; the channel, page 0
            tap = struct.pack("<BBH HHI HHf HHHBx", 0, 0, 28, 0, 1, 1, 1, 4, int(line[3]), 3, 3, channel, 0)
            # it began 32 us a byte before, with 6 bytes in front of the data
            waiting.append((end - (len(data) + 6) * 32, tap + data))
            count[channel][0] += 1
            write(end - 5000)  # the longest frame has 4256 us
        elif len(line) == 6 and line[0] == "N" and int(line[1]) in channels:
            count[int(line[1])][1:] = line[3], line[4]
            text = "; ".join(f"channel {c}: {n[0]} frames, {n[1]} wrong checksum, {n[2]} too late" for c, n in count.items())
            print(f"\r{text}; {line[5]} lost", end="", file=sys.stderr)
        elif not line:  # nothing for 0.1 s
            write(end)
        elif line[0] not in "FN":
            print("\n" + " ".join(line), file=sys.stderr)
except (KeyboardInterrupt, BrokenPipeError, OSError):
    pass
try:
    write(end)
except OSError:  # Wireshark was closed
    pass
