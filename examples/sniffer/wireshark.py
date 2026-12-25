"""Shows what a board with examples/sniffer hears in Wireshark, or writes it to a file.
python wireshark.py PORT [CHANNEL, 15] [-w file.pcap]
Thread and Zigbee encrypt: to read more than the headers, give Wireshark the key of your network
(Preferences, Protocols, IEEE 802.15.4 or Zigbee)."""

import os, shutil, struct, subprocess, sys, time
import serial

args = sys.argv[1:]
file = args.pop(args.index("-w") + 1) if "-w" in args else None
args = [a for a in args if a != "-w"]
if not args:
    sys.exit(__doc__)
port, channel = args[0], int(args[1]) if len(args) > 1 else 15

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

board = serial.Serial(port, 115200, timeout=0.5)
board.write(b"\nc %d\n" % channel)
start, last, turns, frames = None, None, 0, 0
try:
    while True:
        line = board.readline().decode("ascii", "replace").split()
        if len(line) == 5 and line[0] == "F" and int(line[1]) == channel:
            us, data = int(line[2]), bytes.fromhex(line[4])
            us -= (len(data) + 6) * 32  # Wireshark wants the start: 32 us a byte, 6 before the data
            if last is not None and us < last - (1 << 31):  # the counter of the chip is 32 bits
                turns += 1
            last = us
            if start is None:  # the clock of the chip began when the board started
                start = int(time.time() * 1e6) - us
            t = start + us + (turns << 32)
            # the checksum is there and 16 bits; the strength in dBm; the channel, page 0
            tap = struct.pack("<BBH HHI HHf HHHBx", 0, 0, 28, 0, 1, 1, 1, 4, int(line[3]), 3, 3, channel, 0)
            n = len(tap) + len(data)
            out.write(struct.pack("<IIII", t // 1000000, t % 1000000, n, n) + tap + data)
            out.flush()
            frames += 1
        elif len(line) == 6 and line[0] == "N":
            print(f"\rchannel {line[1]}: {frames} frames, {line[5]} lost; left out: {line[3]} with a wrong"
                  f" checksum, {line[4]} given up (mostly noise that looked like a frame)", end="", file=sys.stderr)
        elif line and line[0] not in "FN":
            print("\n" + " ".join(line), file=sys.stderr)
except (KeyboardInterrupt, BrokenPipeError, OSError):
    pass
