#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Assembler for the PSM, the 16-bit processor inside the MAC (core revision 15 and up).

Normally cyw_add_program(... PSM program.psm) calls it. docs/psm.md describes the processor.

    python psm.py program.psm -o program.psm.h  C array: low word, high word of each instruction
    python psm.py program.psm -o program.bin    the same words, little endian
    python psm.py -d program.bin                back to text

A file that ends with .py is run, and what it prints is the source.

Source:
    ; comment              // starts one too
    count = r1             a name for a register, a memory address or a number
    LIMIT = 16 * 4
    start:
        mov   0x1234, count          any 16-bit number
        add   count, 1, count        the result goes to the last operand
        jne   count, LIMIT, start    the target of a jump is the last one
        jmp   start

Operands:
    r0 to r63
    spr000 to spr3FF       MAC registers, hexadecimal; the host sees spr000 to spr1FF
                           at 0x400 + 2 * number
    [0x123]                shared memory, the address counts 16-bit words
    [5,off2]               the same, 5 words after base register 2 (off0 to off6)
    -1024 to 1023          numbers; 0xFC00 to 0xFFFF are the negative ones

Instructions, a and b are inputs, d the result, L a label:
    add sub mul and or xor nand sl sr sra rl rr   a, b, d
        nand is a & ~b; mul gives the upper half to d, the lower one to spr06D
        add sub: with "c" at the end they use the carry, with "." they set it: addc.
    orx  m, s, a, b, d     a rotated left by s; its m+1 bits from bit s, the other bits from b
    srx  m, s, a, b, d     m+1 bits from bit s of b:a
    jzx jnzx  m, s, a, b, L    jump if those bits are zero, not zero
    je jne jl jle jg jge   a, b, L     without a sign; jls jles jgs jges with a sign
    jdn jdpz jdp jdnz      a, b, L     by the sign of a - b: < 0, >= 0, > 0, <= 0
    jand jnand js jns      a, b, L     a & b not zero, zero; all bits of a set in b, not all
    jext jnext  c, L       condition c of the hardware is true, false
    jmp L   call L   ret   nap   mov a, d
    .rest L                rests here until cyw_psm_resume(), then goes on at L
    .op code, a, b, d      anything else

Names that are there already, a program can give them another meaning:
    ASK REPORT             words for the other side: not 0 = rest, please; cyw_psm_report()
    SAMPLE SAMPLE_LOW SAMPLE_HIGH          one sample: byte address | 2, then its two halves
    NEWEST PLAY_START PLAY_END             the capture and the player, see docs/registers.md
    PHY PHY_DATA           registers of the PHY
    COPY_ON COPY_FROM COPY_TO COPY_BYTES   copies samples into shared memory

Written from https://bcm-v4.sipsolutions.net/802.11/Microcode/
"""

import argparse
import ast
import operator
import re
import struct
import subprocess
import sys

NONE = 0x1780  # unused operand
NUMBER = 0x1800
END = 0x2000  # targets have 13 bits

THREE = {
    "mul": 0x101,
    "sl": 0x110,
    "sr": 0x120,
    "sra": 0x130,
    "and": 0x140,
    "nand": 0x150,
    "or": 0x160,
    "xor": 0x170,
    "rl": 0x1A0,
    "rr": 0x1B0,
    "add": 0x1C0,
    "addc": 0x1C1,
    "add.": 0x1C2,
    "addc.": 0x1C3,
    "sub": 0x1D0,
    "subc": 0x1D1,
    "sub.": 0x1D2,
    "subc.": 0x1D3,
}
JUMP = {
    "jand": 0x040,
    "jnand": 0x041,
    "js": 0x050,
    "jns": 0x051,
    "je": 0x0D0,
    "jne": 0x0D1,
    "jls": 0x0D2,
    "jges": 0x0D3,
    "jgs": 0x0D4,
    "jles": 0x0D5,
    "jdn": 0x0D6,
    "jdpz": 0x0D7,
    "jdp": 0x0D8,
    "jdnz": 0x0D9,
    "jl": 0x0DA,
    "jge": 0x0DB,
    "jg": 0x0DC,
    "jle": 0x0DD,
}
FIELD = {"srx": 0x200, "orx": 0x300, "jzx": 0x400, "jnzx": 0x500}
COND = {"jnext": 0x600, "jext": 0x700}
PLAIN = {"nap": (0x001, 0, 0, 0), "ret": (0x005, NONE, NONE, 0)}
KNOWN = {
    "REPORT": "spr062",
    "ASK": "spr063",
    "SAMPLE": "spr0A8",
    "SAMPLE_LOW": "spr0B0",
    "SAMPLE_HIGH": "spr0B1",
    "NEWEST": "spr0AB",
    "PLAY_START": "spr0AD",
    "PLAY_END": "spr0AE",
    "PHY": "spr018",
    "PHY_DATA": "spr019",
    "COPY_ON": "spr0B4",
    "COPY_FROM": "spr0A6",
    "COPY_TO": "spr0B6",
    "COPY_BYTES": "spr0B5",
}
ALIAS = {"calls": "call", "rets": "ret"}
WORDS = (
    {"mov", "jmp", "call"}
    | set(THREE)
    | set(JUMP)
    | set(FIELD)
    | set(COND)
    | set(PLAIN)
    | set(ALIAS)
)

MATH = {
    ast.Add: operator.add,
    ast.Sub: operator.sub,
    ast.Mult: operator.mul,
    ast.FloorDiv: operator.floordiv,
    ast.LShift: operator.lshift,
    ast.RShift: operator.rshift,
    ast.BitOr: operator.or_,
    ast.BitAnd: operator.and_,
    ast.BitXor: operator.xor,
    ast.USub: operator.neg,
    ast.Invert: operator.invert,
}
NAME = r"[A-Za-z_]\w*"


class Error(Exception):
    pass


def reserved(name):
    return bool(re.fullmatch(r"r\d+|spr[0-9A-Fa-f]+|off\d+", name)) or name in WORDS


def split(text):
    """Operands: commas inside [ ] do not count."""
    parts = re.split(r",(?![^\[]*\])", text) if text.strip() else []
    return [p.strip() for p in parts]


class Assembler:
    def __init__(self):
        self.names = dict(KNOWN)  # name -> number or text of an operand
        self.own = {}  # the names of the program itself
        self.labels = {}

    def number(self, text):
        def walk(n):
            if isinstance(n, ast.Constant) and type(n.value) is int:
                return n.value
            if isinstance(n, ast.Name):
                v = self.names.get(n.id)
                if isinstance(v, int):
                    return v
                raise Error(
                    f"{n.id} is not a number"
                    if n.id in self.names or reserved(n.id)
                    else f"unknown name {n.id}"
                )
            if isinstance(n, ast.BinOp) and type(n.op) in MATH:
                return MATH[type(n.op)](walk(n.left), walk(n.right))
            if isinstance(n, ast.UnaryOp) and type(n.op) in MATH:
                return MATH[type(n.op)](walk(n.operand))
            raise Error(f"cannot read {text!r}")

        try:
            return walk(ast.parse(text.strip(), mode="eval").body)
        except (SyntaxError, ZeroDivisionError, ValueError):
            raise Error(f"cannot read {text!r}") from None

    def ranged(self, text, low, high, what):
        v = self.number(text)
        if not low <= v <= high:
            raise Error(f"{what} {text} is not in {low:#x} to {high:#x}")
        return v

    def operand(self, text):
        text = self.names[text] if isinstance(self.names.get(text), str) else text
        if m := re.fullmatch(r"r(\d+)", text):
            return 0x1780 | self.ranged(m[1].lstrip("0") or "0", 0, 63, "register")
        if m := re.fullmatch(r"spr([0-9A-Fa-f]+)", text):
            return 0x1000 | self.ranged("0x" + m[1], 0, 0x3FF, "MAC register")
        if m := re.fullmatch(r"\[(.*),\s*off(\d+)\s*\]", text):
            return (
                0x1400
                | self.ranged(m[2], 0, 6, "base register") << 7
                | self.ranged(m[1], 0, 0x7F, "distance from the base")
            )
        if m := re.fullmatch(r"\[(.*)\]", text):
            return self.ranged(m[1], 0, 0xFFF, "address")
        v = self.number(text)
        if 0xFC00 <= v <= 0xFFFF:
            v -= 0x10000
        if not -1024 <= v <= 1023:
            raise Error(f"number {text} is not in -1024 to 1023, use mov")
        return NUMBER | v & 0x7FF

    def inputs(self, a, b):
        x, y = self.operand(a), self.operand(b)
        for what, kinds in (("shared memory", (0, 1, 2, 3, 5)), ("a MAC register", (4,))):
            if x < NONE and y < NONE and x >> 10 in kinds and y >> 10 in kinds:
                raise Error(f"only one input can be {what}, copy the other to r0-r63 first")
        return x, y

    def result(self, text):
        z = self.operand(text)
        if z > NUMBER:
            raise Error("the result cannot go to a number, only 0 throws it away")
        return z

    def target(self, text):
        if text in self.labels:
            return self.labels[text]
        if re.fullmatch(NAME, text) and text not in self.names:
            raise Error(f"unknown label {text}")
        return self.ranged(text, 0, END - 1, "target")

    def encode(self, op, args):
        def need(n):
            if len(args) != n:
                raise Error(f"{op} takes {n} operands, not {len(args)}")

        if op in THREE:
            need(3)
            return (THREE[op], *self.inputs(*args[:2]), self.result(args[2]))
        if op in JUMP:
            need(3)
            return (JUMP[op], *self.inputs(*args[:2]), self.target(args[2]))
        if op in FIELD:
            need(5)
            code = (
                FIELD[op]
                | self.ranged(args[0], 0, 15, "number of bits - 1") << 4
                | self.ranged(args[1], 0, 15, "shift")
            )
            last = self.target if op[0] == "j" else self.result
            return (code, *self.inputs(*args[2:4]), last(args[4]))
        if op in COND:
            need(2)
            return (
                COND[op] | self.ranged(args[0], 0, 255, "condition"),
                NONE,
                NONE,
                self.target(args[1]),
            )
        if op in PLAIN:
            need(0)
            return PLAIN[op]
        if op == "jmp":
            need(1)
            return 0x77F, NONE, NONE, self.target(args[0])
        if op == "call":
            need(1)
            return 0x004, NONE, NONE, self.target(args[0])
        if op == "mov":
            need(2)
            try:
                return THREE["or"], self.operand(args[0]), NUMBER, self.result(args[1])
            except Error:
                v = self.ranged(args[0], -0x8000, 0xFFFF, "number") & 0xFFFF
                return 0x378, NUMBER | v >> 8, NUMBER | v & 0xFF, self.result(args[1])
        if op == ".op":
            need(4)
            return (
                self.ranged(args[0], 0, 0xFFF, "code"),
                *map(self.operand, args[1:3]),
                self.target(args[3]) if args[3] in self.labels else self.operand(args[3]),
            )
        raise Error(f"unknown instruction {op}")

    def assemble(self, text, file="program"):
        """Gives a list of instructions, 64-bit numbers."""
        errors, code = [], []
        for n, line in enumerate(text.splitlines(), 1):
            line = re.split(r";|//", line)[0].strip()
            try:
                while m := re.match(rf"({NAME})\s*:\s*", line):
                    self.define(m[1])
                    self.labels[m[1]] = len(code)
                    line = line[m.end() :]
                if m := re.match(rf"({NAME})\s*=\s*(.+)$", line):
                    self.define(m[1])
                    value = self.names.get(m[2], m[2])
                    if isinstance(value, str) and not re.match(
                        r"\[|(r\d+|spr[0-9A-Fa-f]+)$", value
                    ):
                        value = self.number(value)
                    elif isinstance(value, str):
                        self.operand(value)
                    self.names[m[1]] = self.own[m[1]] = value
                elif re.match(r"\.rest\s", line):
                    at, ask = len(code), KNOWN["ASK"]
                    code += [
                        (n, "je", [ask, "0", line.split(None, 1)[1]]),
                        (n, "jne", [ask, "1", str(at)]),
                        (n, "mov", ["2", ask]),
                        (n, "jmp", [str(at)]),
                    ]
                elif line:
                    op, *more = line.split(None, 1)
                    code.append((n, ALIAS.get(op, op), split(more[0]) if more else []))
            except Error as e:
                errors.append(f"{file}:{n}: {e}")
        if len(code) > END:
            errors.append(f"{file}: {len(code)} instructions, jumps reach only {END}")
        out = []
        for n, op, args in code:
            try:
                c, x, y, z = self.encode(op, args)
                out.append(c << 39 | x << 26 | y << 13 | z)
            except Error as e:
                errors.append(f"{file}:{n}: {e}")
        if errors:
            raise Error("\n".join(errors))
        return out

    def define(self, name):
        if reserved(name):
            raise Error(f"{name} already has a meaning")
        if name in self.own or name in self.labels:
            raise Error(f"{name} is there twice")
        self.names.pop(name, None)


def show(o):
    if o >= NUMBER:
        v = o & 0x7FF
        return hex(v) if v < 0x400 else str(v - 0x800)
    if o >= NONE:
        return f"r{o & 0x7F}"
    if o >= 0x1400:
        return f"[{o & 0x7F:#x},off{o >> 7 & 7}]"
    return f"spr{o & 0x3FF:03X}" if o >= 0x1000 else f"[{o:#x}]"


def disassemble(code):
    names = {v: k for t in (THREE, JUMP) for k, v in t.items()}
    names.update({v >> 8: k for t in (FIELD, COND) for k, v in t.items()})
    plain = {v: k for k, v in PLAIN.items()}
    lines, targets = [], set()

    def label(z):
        targets.add(z)
        return f"L{z:04X}" if z < len(code) else hex(z)

    for w in code:
        c, x, y, z = w >> 39, w >> 26 & 0x1FFF, w >> 13 & 0x1FFF, w & 0x1FFF
        name, high = names.get(c), names.get(c >> 8) if c >= 0x200 else None
        bits = [str(c >> 4 & 15), str(c & 15)]
        unused = x == y == NONE
        if (c, x, y, z) in plain:
            text = plain[c, x, y, z]
        elif c == 0x004 and unused:
            text = "call " + label(z)
        elif c == 0x77F and unused:
            text = "jmp " + label(z)
        elif high in COND and unused:
            text = f"{high} {c & 255:#x}, {label(z)}"
        elif high in ("jzx", "jnzx"):
            text = f"{high} " + ", ".join(bits + [show(x), show(y), label(z)])
        elif high in FIELD and z <= NUMBER:
            text = f"{high} " + ", ".join(bits + [show(x), show(y), show(z)])
        elif c < 0x200 and name in JUMP:
            text = f"{name} {show(x)}, {show(y)}, {label(z)}"
        elif c < 0x200 and name in THREE and z <= NUMBER:
            text = f"{name} {show(x)}, {show(y)}, {show(z)}"
        else:
            text = f".op {c:#x}, {show(x)}, {show(y)}, {show(z)}"
        lines.append(text)
    return "".join(
        (f"L{i:04X}:\n" if i in targets else "") + f"    {t}\n" for i, t in enumerate(lines)
    )


def words(code):
    return [w for c in code for w in (c & 0xFFFFFFFF, c >> 32)]


def source(path):
    """The text of a program; a .py file prints it."""
    if not str(path).endswith(".py"):
        return open(path, encoding="utf-8").read()
    r = subprocess.run([sys.executable, str(path)], capture_output=True, text=True)
    if r.returncode:
        raise Error(f"{path} failed:\n{r.stderr}")
    return r.stdout


def make_header(path, target):
    """program.psm -> program_psm[] and program_NAME for each NAME = [address]; the length"""
    name = re.sub(r"\W", "_", re.split(r"[/\\]", str(path))[-1].rsplit(".", 1)[0])
    a = Assembler()
    code = a.assemble(source(path), str(path))
    places = {
        k: a.number(m[1])
        for k, v in a.own.items()
        if isinstance(v, str) and (m := re.fullmatch(r"\[([^,]*)\]", v))
    }
    text = header(code, name + "_psm")
    if places:
        rows = "".join(f"    {name}_{k} = {v},\n" for k, v in places.items())
        text += f"\n// places in shared memory, for cyw_psm_put() and cyw_psm_get()\nenum {{\n{rows}}};\n"
    open(target, "w", encoding="utf-8", newline="\n").write(text)
    return len(code)


def header(code, name):
    w = words(code)
    rows = "".join(f"    0x{w[i]:08x}, 0x{w[i + 1]:08x},\n" for i in range(0, len(w), 2))
    return (
        f"// made by psm.py, {len(code)} instructions: low word, high word\n#pragma once\n"
        f"#include <stdint.h>\n\nstatic const uint32_t {name}[{len(w)}] = {{\n{rows}}};\n"
    )


def main():
    p = argparse.ArgumentParser(description="Assembler for the PSM of the MAC")
    p.add_argument("file")
    p.add_argument("-o", metavar="FILE", help="output, .h or .bin")
    p.add_argument("-d", action="store_true", help="from .bin back to text")
    p.add_argument("--name", help="name of the C array")
    a = p.parse_args()
    if a.d:
        data = open(a.file, "rb").read()
        if len(data) % 8:
            sys.exit(f"{a.file}: the length is not a multiple of 8")
        text = disassemble([v for (v,) in struct.iter_unpack("<Q", data)])
        if a.o:
            open(a.o, "w", encoding="utf-8", newline="\n").write(text)
        else:
            print(text, end="")
        return
    try:
        if a.o and a.o.endswith(".h") and not a.name:
            print(f"{a.file}: {make_header(a.file, a.o)} instructions")
            return
        code = Assembler().assemble(source(a.file), a.file)
    except Error as e:
        sys.exit(str(e))
    if a.o and a.o.endswith(".bin"):
        open(a.o, "wb").write(struct.pack(f"<{len(code)}Q", *code))
    elif a.o:
        name = a.name or re.sub(r"\W", "_", re.split(r"[/\\]", a.o)[-1].rsplit(".", 1)[0])
        open(a.o, "w", encoding="utf-8", newline="\n").write(header(code, name))
    print(f"{a.file}: {len(code)} instructions")


if __name__ == "__main__":
    main()
