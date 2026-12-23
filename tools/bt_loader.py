"""bt_loader.py [PREFIX]: chip/bt_loader.S -> host/bt_loader.h. PREFIX of the tools, default arm-none-eabi-"""

import os, struct, subprocess, sys, tempfile

root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
pre = sys.argv[1] if len(sys.argv) > 1 else "arm-none-eabi-"
with tempfile.TemporaryDirectory() as t:
    subprocess.run(
        [pre + "as", os.path.join(root, "chip/bt_loader.S"), "-o", t + "/l.o"], check=True
    )
    subprocess.run([pre + "objcopy", "-O", "binary", t + "/l.o", t + "/l.bin"], check=True)
    b = open(t + "/l.bin", "rb").read()
b += bytes(-len(b) % 4)
assert len(b) <= 256
w = ["0x%08x" % x for x in struct.unpack("<%dI" % (len(b) // 4), b)]
open(os.path.join(root, "host/bt_loader.h"), "w", newline="\n").write(
    "// Made by tools/bt_loader.py from chip/bt_loader.S\nstatic const uint32_t bt_loader[] = {\n"
    + "".join("    " + ", ".join(w[i : i + 8]) + ",\n" for i in range(0, len(w), 8))
    + "};\n"
)
