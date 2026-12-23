"""The Wi-Fi firmware from your copy of pico-sdk with our loader in it: python wifi_firmware.py FIRMWARE.h OUT.h --gcc GCC
The result contains the firmware and must not be published."""

import argparse, hashlib, pathlib, re, struct, subprocess, sys

SDK = pathlib.Path(__file__).resolve().parent.parent
KNOWN = "dda7d2527e1cc9b1ebdd107d46932643617f6e83040f24cba722cbb0ded8c4a8"
JUMP, IDLE = 0x1F94, 0x80B4F4  # where the start of the firmware goes over to its idle loop
PRINT = 0x1988  # a debug print, its room is ours
LOADER, MAILBOX, PRINT_END = 0x1A00, 0x1B40, 0x1B90


def branch(at, to):
    """b.w"""
    d = to - (at + 4)
    s, i1, i2 = d < 0, d >> 23 & 1, d >> 22 & 1
    return struct.pack(
        "<HH",
        0xF000 | s << 10 | d >> 12 & 0x3FF,
        0x9000 | (1 ^ i1 ^ s) << 13 | (1 ^ i2 ^ s) << 11 | d >> 1 & 0x7FF,
    )


p = argparse.ArgumentParser(description=__doc__)
p.add_argument("firmware", type=pathlib.Path)
p.add_argument("out", type=pathlib.Path)
p.add_argument("--gcc", default="arm-none-eabi-gcc")
a = p.parse_args()

text = a.firmware.read_text()
image = bytearray(int(x, 16) for x in re.findall(r"0x([0-9a-fA-F]{2})\b", text.split("};")[0]))
length = {k: int(v) for k, v in re.findall(r"#define (CYW43_\w+_LEN) \((\d+)\)", text)}
newer = re.search(r"static const unsigned char (\w+_clm)\[.*", text, re.S)  # a newer cyw43-driver has two arrays
if hashlib.sha256(image[: length.get("CYW43_WIFI_FW_LEN")]).hexdigest() != KNOWN:
    sys.exit(f"cyw43-fun: {a.firmware} is not the Wi-Fi firmware 7.95.49 that programs with WIFI are made for.")
assert image[JUMP : JUMP + 4] == branch(JUMP, IDLE)

out = a.out.resolve().parent
out.mkdir(parents=True, exist_ok=True)
flags = "-mcpu=cortex-m3 -mthumb -Os -Wall -ffreestanding -nostdlib --param=min-pagesize=0 -Wl,--no-warn-rwx-segments".split()
subprocess.run([a.gcc, *flags, f"-T{SDK / 'chip/loader.ld'}", SDK / "chip/loader.c", "-o", "loader.elf"], cwd=out, check=True)
objcopy = re.sub(r"gcc(\.exe)?$", lambda m: "objcopy" + (m[1] or ""), a.gcc)
subprocess.run([objcopy, "-O", "binary", "loader.elf", "loader.bin"], cwd=out, check=True)
loader = (out / "loader.bin").read_bytes()

image[PRINT : PRINT + 2] = b"\x70\x47"  # bx lr
image[LOADER:PRINT_END] = loader + bytes(PRINT_END - LOADER - len(loader))
image[JUMP : JUMP + 4] = branch(JUMP, LOADER)
rows = "\n".join(",".join(map(str, image[i : i + 32])) + "," for i in range(0, len(image), 32))
a.out.write_text(
    "// Made by cyw43-fun/tools/wifi_firmware.py. Contains the Wi-Fi firmware, do not publish.\n"
    "#if CYW43_ENABLE_BLUETOOTH\n#error cyw43-fun: programs with WIFI do not work together with Bluetooth\n#endif\n"
    "static const unsigned char cyw_firmware[] CYW43_RESOURCE_ATTRIBUTE = {\n" + rows + "\n};\n"
    + (
        re.sub(r"(#define cyw43_chipset_firmware_blob) \w+", r"\1 cyw_firmware", newer[0])
        if newer
        else "".join(f"#define {k} ({v})\n" for k, v in length.items())
        + "const uintptr_t fw_data = (uintptr_t)&cyw_firmware[0];\n"
    )
)
