"""The channel table of the radio is not in the ROM. It is part of the Wi-Fi firmware that comes with pico-sdk, so take it from there."""

import hashlib, re, sys

AT, LEN, SHA = 172162, 924, "ab6cef778186384e04294c50297babcbfd026f4de47739d2ff6fc9ae7460f1ae"
t = open(sys.argv[1]).read()
d = bytes(
    int(x, 16)
    for x in re.findall(r"0x([0-9a-fA-F]{2})\b", t[t.index("{", t.index("unsigned char")) :])[
        AT : AT + LEN
    ]
)
if hashlib.sha256(d).hexdigest() != SHA:
    sys.exit("chan_tab.py: this is not the firmware 7.95.49 it was written for: " + sys.argv[1])
w = [d[i] | d[i + 1] << 8 for i in range(0, LEN, 2)]
open(sys.argv[2], "w").write(
    "const unsigned short cyw_chan_tab[14][33] = {\n%s};\n"
    % "".join("{%s},\n" % ",".join(map(str, w[i : i + 33])) for i in range(0, 462, 33))
)
