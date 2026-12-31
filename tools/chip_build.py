"""Builds a program for the chip. CMake calls it from cyw_add_program(); for python/cyw.py use it directly:

    python tools/chip_build.py blink.c              -> blink.bin and blink.json, for Chip.load("blink.bin")
    python tools/chip_build.py --bt work.c          -> the same for the Bluetooth CPU, Chip.bt_load()

It needs arm-none-eabi-gcc in the PATH, or its path in --gcc.
"""

import argparse, copy, json, os, pathlib, re, subprocess, sys, struct
from concurrent.futures import ThreadPoolExecutor
import psm

SDK = pathlib.Path(__file__).resolve().parent.parent
CFLAGS = """-mcpu=cortex-m3 -mthumb -std=gnu11 -O2 -g -gno-statement-frontiers -Wall -ffreestanding --param=min-pagesize=0
    -fno-tree-loop-distribute-patterns -fno-common -ffunction-sections -fdata-sections""".split()
TYPES = {
    "void", "bool", "char", "int", "unsigned", "unsigned int", "long", "unsigned long", "short",
    "unsigned short", "float", "int8_t", "uint8_t", "int16_t", "uint16_t", "int32_t", "uint32_t",
    "size_t", "uintptr_t",
}  # fmt: skip


def run(cmd, **kw):
    r = subprocess.run([str(c) for c in cmd], capture_output=True, text=True, **kw)
    if r.stderr:
        sys.stderr.write(r.stderr)
    if r.returncode:
        sys.exit(r.returncode)
    return r.stdout


class Item:
    """An argument or a shared variable: type, name, elements (text between [ ] or None)"""

    def __init__(self, text, where):
        m = re.fullmatch(
            r"(?:volatile\s+)?(const\s+)?([\w\s]+?)(\s+|\s*(\*)\s*)(\w+)\s*(?:\[([^\[\]]*)\])?", text.strip()
        )
        if not m:
            sys.exit(f"{where}: '{text.strip()}' is not understood. Use: type name, type *name or type name[number]")
        self.type = " ".join(m[2].split())
        self.name, self.elements = m[5], m[6]
        self.pointer = bool(m[4]) or m[6] is not None
        self.kind = "value" if not self.pointer else "in" if m[1] else "out"
        self.where = where
        self.queue = False  # CYW_QUEUE
        if m[4] and m[6] is not None:
            sys.exit(f"{where}: '{self.name}' is an array of pointers; a pointer means nothing on the other side")
        if m[6] is not None and not m[6].strip():
            sys.exit(f"{where}: how many elements has '{self.name}'? Write {m[1] or ''}{self.type} {self.name}[number]")
        if m[4] and self.type in TYPES:
            sys.exit(f"{where}: how many elements has '{self.name}'? Write {m[1] or ''}{self.type} {self.name}[number]")

    def host(self):
        star = "" if not self.pointer else "" if self.elements else "*"
        size = f"[{self.elements}]" if self.elements else ""
        return f"{'const ' if self.kind == 'in' else ''}{self.type} {star}{self.name}{size}"


def scan(text, source):
    """Preprocessed text -> calls [(type, name, [Item])], shared variables [Item], names of buffers"""
    calls = []
    for line in re.findall(r'cyw_scan\((\d+, "[^"]*", "[^"]*", "[^"]*")\)', text):
        at, ret, name, args = json.loads("[" + line + "]")
        where = f"{source}:{at}: CYW_CALL {name}()"
        args = [] if args.strip() in ("", "void") else [Item(a, where) for a in args.split(",")]
        for kind in [ret] + [a.type for a in args if not a.pointer]:
            if kind not in TYPES:
                sys.exit(
                    f"{where}: '{kind}' is not a type that can be passed as a value. Use integers up to 32 bits, "
                    "bool or float; a structure goes as const type *name, or comes back as type *name."
                )
        if any(a.name == "result" for a in args):
            sys.exit(f"{where}: an argument cannot be named result")
        if len(args) > 4 or any(a.type == "void" for a in args):
            sys.exit(f"{where}: at most 4 arguments, each with a type and a name")
        calls.append((ret, name, args))
    shared = [
        Item(f"{t} {n}", f"{source}:{at}: CYW_SHARED")
        for at, t, n in re.findall(r'cyw_scan_shared\((\d+), "([^"]*)", "([^"]*)"\)', text)
    ]
    for v in shared:
        if v.kind == "in" or v.pointer and not v.elements:
            sys.exit(f"{v.where}: '{v.name}' cannot be const or a pointer")
    for at, t, n, length in re.findall(r'cyw_scan_queue\((\d+), "([^"]*)", "([^"]*)", "([^"]*)"\)', text):
        v = Item(f"{t} {n}[{length}]", f"{source}:{at}: CYW_QUEUE")
        if v.kind == "in":
            sys.exit(f"{v.where}: '{v.name}' cannot be const")
        v.queue = True
        shared.append(v)
    return calls, shared, re.findall(r'cyw_scan_address\("(\w+)"\)', text)


def measure(items, headers, a, flags, out, tool):
    """Asks the compiler for the size and number of elements of all items: sets .size and .count"""
    if not items:
        return
    text = ["#include <stdbool.h>", "#include <stddef.h>", "#include <stdint.h>"]
    text += [f'#include "{h.as_posix()}"' for h in headers]
    for i, v in enumerate(items):
        text.append(f"char cyw_size_{i}[sizeof({v.type})], cyw_count_{i}[{v.elements or 1}];")
    probe = out / f"{a.name}_types.c"
    probe.write_text("\n".join(text) + "\n")
    r = subprocess.run(
        [str(c) for c in [a.gcc, *flags, "-c", probe.name, "-o", probe.stem + ".o"]],
        capture_output=True, text=True, cwd=out,
    )  # fmt: skip
    if r.returncode:
        first = len(text) - len(items) + 1
        for l in re.findall(rf"{probe.name}:(\d+):\d+: error: (.*)", r.stderr):
            if int(l[0]) >= first:
                v = items[int(l[0]) - first]
                sys.exit(
                    f"{v.where}: '{v.name}': {l[1]}.\nThe host needs the type and the number too: put them "
                    "into a header, include it in the program, and name it after HEADERS in cyw_add_program()."
                )
        sys.exit(r.stderr)
    for l in run([tool("nm"), "-S", probe.stem + ".o"], cwd=out).splitlines():
        m = re.match(r"\w+ (\w+) \w cyw_(size|count)_(\d+)$", l)
        if m:
            setattr(items[int(m[3])], m[2], int(m[1], 16))
    probe.unlink()
    probe.with_suffix(".o").unlink()


def place(calls):
    """Offsets of the structures and arrays; one call at a time, so all calls use the same room"""
    most = 0
    for _, _, args in calls:
        at = 0
        for v in args:
            if v.pointer:
                v.at = at
                at += (v.size * v.count + 7) & ~7
        most = max(most, at)
    return most


def find_lines(addr2line, elf, begin, end, functions):
    """Source line of every instruction -> [(address, file, line, starts a function)] where it changes"""
    where = range(begin, end, 2)
    out = run([addr2line, "-e", elf.name], cwd=elf.parent, input="\n".join(map(hex, where)))
    rows, last = [], None
    for a, l in zip(where, out.splitlines()):
        m = re.match(r"(.*):(\d+)", l)
        now = (re.split(r"[/\\]", m[1])[-1], int(m[2])) if m and m[2] != "0" else ("", 0)
        if now != last or a in functions:
            rows.append((a, *now, int(a in functions)))
            last = now
    return rows


def signatures(name, ret, fn, args):
    result = [f"{ret} *result"] if ret != "void" else []
    return (
        f"int {name}_{fn}({', '.join([v.host() for v in args] + result) or 'void'})",
        f"int {name}_{fn}_start({', '.join(v.host() for v in args if v.kind != 'out') or 'void'})",
        f"int {name}_{fn}_wait({', '.join([v.host() for v in args if v.kind == 'out'] + result) or 'void'})",
    )


def accessors(name, v):
    if v.queue:
        return (
            f"int {name}_pop_{v.name}({v.type} *to, uint32_t most)",
            f"int {name}_lost_{v.name}(uint32_t *count)",
            f"int {name}_pop_start_{v.name}({v.type} *to, uint32_t most)",
            f"int {name}_pop_finish_{v.name}(void)",
        )
    if v.elements:
        range_ = "uint32_t first, uint32_t count, "
        return (
            f"int {name}_read_{v.name}({range_}{v.type} *to)",
            f"int {name}_write_{v.name}({range_}const {v.type} *from)",
        )
    by_value = v.type in TYPES
    return (
        f"int {name}_read_{v.name}({v.type} *to)",
        f"int {name}_write_{v.name}({v.type + ' value' if by_value else 'const ' + v.type + ' *from'})",
    )


def c_header(name, headers, wifi, calls, shared, buffers, address):
    o = [
        f"// Made by tools/chip_build.py from the sources of the chip program '{name}'.",
        "#pragma once",
        '#include "cyw/host.h"',
        *[f'#include "{h.name}"' for h in headers],
        "#ifdef __cplusplus",
        'extern "C" {',
        "#endif",
        "",
        f"extern const cyw_program_t {name};  // for cyw_run()",
    ]
    if calls:
        o += [
            "",
            "// Its functions. They wait for the end, at most the time of cyw_set_timeout(), and return CYW_OK",
            "// or an error. What comes back is only valid with CYW_OK, and may be NULL if you do not need it.",
            "// Or in two parts: _start does not wait, _wait does and collects the results. In between there is",
            f"// cyw_ready(&{name}).",
        ]
        o += [f"{s};" for ret, fn, args in calls for s in signatures(name, ret, fn, args)]
    if any(not v.queue for v in shared):
        o += ["", "// Its shared variables. They return CYW_OK or an error."]
        o += [f"{s};" for v in shared if not v.queue for s in accessors(name, v)]
    if any(v.queue for v in shared):
        o += [
            "",
            "// Its queues. _pop_ takes up to `most` items, the oldest first, and returns how many, or an error",
            "// below 0. _lost_ tells how many did not fit since the start. _pop_start_ and _pop_finish_: see",
            "// cyw_pop_ready() in cyw/host.h.",
        ]
        o += [f"{s};" for v in shared if v.queue for s in accessors(name, v)]
    names = [v.name for v in shared if not v.queue] + buffers
    if names:
        o += ["", "// Their addresses in the chip"]
        at = "(cyw_wifi_base + 0x%xu)" if wifi else "0x%xu"
        o += [f"#define {name}_{n} {at % address[n]}" for n in names]
    return "\n".join(o + ["", "#ifdef __cplusplus", "}", "#endif", ""])


def c_source(name, bt, wifi, image, calls, shared, address, rows):
    files = sorted({f for _, f, *_ in rows})
    o = [f'#include "{name}.h"', '#include "cyw/program.h"', ""]
    for v in {
        v.type: v for v in [*shared, *(v for c in calls for v in c[2])] if v.pointer or v in shared
    }.values():
        o.append(f'_Static_assert(sizeof({v.type}) == {v.size}, "{v.type} differs between Pico and chip");')
    o.append("static const uint8_t image[] __attribute__((aligned(4))) = {")
    o += ["    " + ",".join(map(str, image[i : i + 32])) + "," for i in range(0, len(image), 32)]
    o += [
        "};",
        "",
        "// Source lines, for the report of a crash: from this address on, file and line",
    ]
    o.append("static const char *const files[] = {%s};" % ", ".join(json.dumps(f) for f in files))
    o.append("static const cyw_line_t lines[] = {")
    base = rows[0][0]
    o += [f"    {{{(a - base) // 2}, {s}, {files.index(f)}, {l}}}," for a, f, l, s in rows]
    o += ["};", "static uint32_t timeout_ms = 1000;"]
    if wifi:
        moved = wifi.pop("moved")
        o.append("static const uint16_t moved[] = {%s};" % ",".join(map(str, moved)))
    o += ["", f"const cyw_program_t {name} = {{"]
    o.append(
        f'    .image = image, .len = sizeof image, .bt = {"true" if bt else "false"}, .name = "{name}",'
    )
    o.append(
        f"    .timeout_ms = &timeout_ms, .files = files, .lines = lines, .line_count = {len(rows)}, "
        f".line_base = 0x{base:x},"
    )
    if wifi:
        o.append(f"    .wifi = true, .move_count = {len(moved)}, .moved = moved,")
        o.append("    " + " ".join(f".{k} = {v}," for k, v in wifi.items()))
    o.append("};")
    room = address.get("cyw_arguments", 0)
    for ret, fn, args in calls:
        # Only the definitions need private parameter names. The header and JSON keep the originals.
        args = [copy.copy(v) for v in args]
        for i, v in enumerate(args):
            v.name = f"arg{i}" if name != f"arg{i}" else f"arg{i}_"
        call, start, wait = signatures(name, ret, fn, args)
        o += ["", start + " {", f"    int e = cyw_may_call(&{name});", "    if (e)", "        return e;"]
        bits = []
        for v in args:
            if v.kind == "in":
                o.append(f"    cyw_put(&{name}, 0x{room + v.at:x}, {v.name}, {v.size * v.count});")
            bits.append(
                f"cyw_address(&{name}, 0x{room + v.at:x})"
                if v.pointer
                else f"cyw_float_bits({v.name})"
                if v.type == "float"
                else f"(uint32_t){v.name}"
            )
        bits = ", ".join(bits + ["0"] * (4 - len(args)))
        command = f"cyw_address(&{name}, 0x{address[fn]:x})"
        o += [f"    cyw_begin(&{name}, {command}, {bits});", "    return CYW_OK;", "}", ""]
        o.append(wait + " {")
        if ret != "void":
            o.append("    uint32_t bits;")
        o.append(f"    int e = cyw_finish(&{name}, {command}, {'NULL' if ret == 'void' else '&bits'});")
        for v in args:
            if v.kind == "out":
                o.append(f"    if (!e && {v.name})")
                o.append(f"        cyw_get(&{name}, 0x{room + v.at:x}, {v.name}, {v.size * v.count});")
        if any(v.kind == "out" for v in args):
            o += ["    if (!e)", "        e = cyw_bus_result(CYW_OK);"]
        if ret != "void":
            o.append("    if (!e && result)")
            o.append(
                f"        *result = {'cyw_bits_float(bits)' if ret == 'float' else f'({ret})bits'};"
            )
        o += ["    return e;", "}", "", call + " {"]
        o.append(f"    int e = {name}_{fn}_start({', '.join(v.name for v in args if v.kind != 'out')});")
        back = [v.name for v in args if v.kind == "out"] + (["result"] if ret != "void" else [])
        o += [f"    return e ? e : {name}_{fn}_wait({', '.join(back)});", "}"]
    for v in shared:
        if v.queue:
            read, write, start, finish = accessors(name, v)
            at = address[v.name]
            o += ["", read + " {", f"    return cyw_pop_items(&{name}, 0x{at:x}, {v.size}, {v.count}, to, most);", "}"]
            o += ["", write + " {", f"    return cyw_get_items(&{name}, 0x{at + 8:x}, 4, 1, 0, 1, count);", "}"]
            o += ["", start + " {", f"    return cyw_pop_start(&{name}, 0x{at:x}, {v.size}, {v.count}, to, most);", "}"]
            o += ["", finish + " {", "    return cyw_pop_finish();", "}"]
            continue
        read, write = accessors(name, v)
        where = f"&{name}, 0x{address[v.name]:x}, {v.size}, {v.count}, "
        where += "first, count, " if v.elements else "0, 1, "
        source = "&value" if v.type in TYPES and not v.elements else "from"
        o += ["", read + " {", f"    return cyw_get_items({where}to);", "}"]
        o += ["", write + " {", f"    return cyw_put_items({where}{source});", "}"]
    return "\n".join(o) + "\n"


def read_depfile(dep):
    """The files that a .d file of gcc names"""
    text = dep.read_text()
    dep.unlink()
    return text.replace("\\\n", " ").split(":", 1)[1].split()


def write_depfile(to, target, objects):
    needs = [h for o in objects for h in read_depfile(o.with_suffix(".d"))]
    to.write_text(f"{target.as_posix()}: " + " \\\n  ".join(dict.fromkeys(needs)) + "\n")


def build_library(a, out, tool, flags):
    """Many files that somebody else wrote -> libNAME.a, without lines for the crash report"""
    folder = out / f"{a.name}_o"
    folder.mkdir(exist_ok=True)
    sources = [pathlib.Path(s).resolve() for s in a.sources]
    objects = [f"{i}_{s.stem}.o" for i, s in enumerate(sources)]
    flags = [f for f in flags if f not in ("-g", "-Wall")]
    with ThreadPoolExecutor(os.cpu_count()) as pool:
        jobs = [
            pool.submit(run, [a.gcc, *flags, "-MD", "-c", s, "-o", o], cwd=folder)
            for s, o in zip(sources, objects)
        ]
        for j in jobs:
            j.result()
    write_depfile(out / f"lib{a.name}.d", out / f"lib{a.name}.a", [folder / o for o in objects])
    archive = out / f"lib{a.name}.a"
    archive.unlink(missing_ok=True)
    for i in range(0, len(objects), 100):  # Windows limits the length of a command
        run([tool("ar"), "qcs", f"../{archive.name}", *objects[i : i + 100]], cwd=folder)


def main():
    p = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    p.add_argument("sources", nargs="+")
    p.add_argument("--name", help="default: name of the first source")
    p.add_argument("--out", help="folder, default: the folder of the first source")
    p.add_argument("--gcc", default="arm-none-eabi-gcc")
    p.add_argument("--bt", action="store_true", help="for the Bluetooth CPU")
    p.add_argument("--wifi", action="store_true", help="next to the Wi-Fi firmware")
    p.add_argument("--stack", type=int, default=4096, help="bytes, only with --wifi")
    p.add_argument(
        "--radio", metavar="PICO_SDK", help="with the radio; needs the path of pico-sdk"
    )
    p.add_argument(
        "--psm", action="append", default=[], metavar="FILE", help="program for the PSM, with --radio"
    )
    p.add_argument("--option", action="append", default=[], help="for the compiler, --option=-O3")
    p.add_argument("--include", action="append", default=[], help="folder with headers")
    p.add_argument("--header", action="append", default=[], help="types that both sides use")
    p.add_argument("--library", action="append", default=[], metavar="LIB.a", help="link it")
    p.add_argument(
        "--make-library", action="store_true", help="only compile the sources into libNAME.a"
    )
    p.add_argument("--c", action="store_true", help="also write NAME.c and NAME.h for the host")
    a = p.parse_args()
    if a.bt and a.radio:
        p.error("the radio belongs to the Wi-Fi CPU, not to a program for the Bluetooth CPU")

    if a.wifi and (a.bt or a.radio):
        p.error("WIFI does not go together with BT or RADIO: the firmware uses the radio itself")
    if a.psm and not a.radio:
        p.error("PSM needs RADIO")
    if a.wifi and not a.c and not a.make_library:
        p.error("--wifi needs --c")

    sources = [pathlib.Path(s).resolve() for s in a.sources]
    name = a.name or sources[0].stem
    if not re.fullmatch(r"[A-Za-z_]\w*", name):
        p.error(f"'{name}' is not a name for C; give another one with --name")
    out = pathlib.Path(a.out or sources[0].parent)
    headers = [pathlib.Path(h).resolve() for h in a.header]
    outputs = [f"{name}_types.c", f"{name}_arguments.c"]
    if a.c:
        outputs += [f"{name}.c", f"{name}.h"]
    if a.radio:
        outputs.append("chan_tab.c")
    for file in outputs:
        path = (out / file).resolve()
        if path in sources or path in headers:
            p.error(f"{path} is an input file. Use --out with a separate build folder.")
    out.mkdir(parents=True, exist_ok=True)
    tool = lambda t: re.sub(r"gcc(\.exe)?$", lambda m: t + (m[1] or ""), a.gcc)
    elf, binary = out / f"{name}.elf", out / f"{name}.bin"

    flags = CFLAGS + a.option + ["-I", SDK / "include", "-I", SDK / "chip"]
    for i in a.include:
        flags += ["-I", pathlib.Path(i).resolve()]
    if a.bt:
        flags.append("-DCYW_BT=1")
    if a.wifi:
        flags += ["-DCYW_WIFI=1", f"-DCYW_STACK={(a.stack + 7) & ~7}"]
    if a.make_library:
        a.name = name
        build_library(a, out, tool, flags)
        return
    libraries = [pathlib.Path(l).resolve() for l in a.library]
    files = [SDK / "chip/start.c", SDK / "chip/printf.c"] + sources
    if a.radio:
        table = out / "chan_tab.c"
        fw = pathlib.Path(a.radio) / "lib/cyw43-driver/firmware/w43439A0_7_95_49_00_combined.h"
        run([sys.executable, SDK / "tools/chan_tab.py", fw, table])
        files += [SDK / "chip/cyw_radio.c", SDK / "chip/cyw_rx.c", SDK / "chip/cyw_ccmp.c", table]
    if a.psm:
        files.append(SDK / "chip/cyw_psm.c")
        flags += ["-I", out.resolve()]
    for f in map(pathlib.Path, a.psm):
        try:
            size = psm.make_header(f, out / f"{f.stem}.psm.h")
        except psm.Error as e:
            sys.exit(str(e))
        print(f"{f.name}: {size} instructions")

    calls, shared, buffers, needs = [], [], [], []
    for s in sources:
        dep = out / f"{s.stem}.d"
        text = run([a.gcc, *flags, "-E", "-DCYW_SCAN", "-MD", "-MF", dep, s])
        needs += [n for n in read_depfile(dep) if not str(n).endswith(".psm.h")]  # made here
        found = scan(text, s)
        calls += found[0]
        shared += found[1]
        buffers += found[2]
    a.name = name
    if any(h.name == f"{name}.h" for h in headers):
        sys.exit(f"{name}.h is made from the program {name}: give the header or the program another name")
    items = [v for c in calls for v in c[2] if v.pointer] + shared
    if a.bt and items:
        sys.exit(
            f"{items[0].where}: '{items[0].name}': no structures, arrays or CYW_SHARED() in a program for "
            "the Bluetooth CPU. The host cannot safely reach its memory while it runs. Let a program on "
            "the Wi-Fi CPU own the data, pass the address and use CYW_WIFI_RAM(address)."
        )
    measure(items, headers, a, flags, out, tool)
    room, keep = place(calls), []
    if room:
        arguments = out / f"{name}_arguments.c"
        arguments.write_text(f"unsigned long long cyw_arguments[{room // 8}];\n")
        files.append(arguments)
        keep.append("-Wl,-u,cyw_arguments")
    if a.c:
        (out / f"{name}.d").write_text(
            f"{(out / name).as_posix()}.c: " + " \\\n  ".join(dict.fromkeys(needs)) + "\n"
        )

    script = SDK / ("chip/bt.ld" if a.bt else "chip/wifi.ld" if a.wifi else "chip/chip.ld")
    link = ["-nostdlib", "-Wl,--gc-sections,-e,0,--no-warn-rwx-segments", f"-T{script}"]
    # From inside the folder: the linker on Windows cannot open an output path with accents
    objects = [f"{name}_{i}.o" for i, _ in enumerate(sources)]
    for s, o in zip(sources, objects):
        run([a.gcc, *flags, "-c", s, "-o", o], cwd=out)
    # The host may use a global variable that the program itself does not, so keep them all
    names = run([tool("nm"), "-g", *objects], cwd=out)
    own = set(re.findall(r" [BDR] (\w+)$", names, re.M))
    keep += [f"-Wl,-u,{v}" for v in sorted(own)]
    files = objects + [f.resolve() for f in files if f not in sources]
    made = []  # with WIFI: the program at two addresses, to see which words depend on it
    for base in (0x100000, 0) if a.wifi else (None,):
        at = [] if base is None else [f"-Wl,--defsym=BASE={base}"]
        run(
            [a.gcc, *flags, *link, *at, *keep, *files, *libraries, "-lm", "-lc", "-lgcc", "-o", elf.name],
            cwd=out,
        )
        run([tool("objcopy"), "-O", "binary", elf.name, binary.name], cwd=out)
        made.append(binary.read_bytes())
    for o in objects:
        (out / o).unlink()

    address, starts, data, end = {}, set(), [], 0
    for l in run([tool("nm"), "-S", elf.name], cwd=out).splitlines():
        m = re.match(r"([0-9a-f]+) ([0-9a-f]+) (\w) (\S+)$", l)
        if not m:
            continue
        at, size = int(m[1], 16) & ~1 if m[3] in "Tt" else int(m[1], 16), int(m[2], 16)
        if m[3] in "TtWw":
            starts.add(at)
            if m[3] != "t":  # a static function elsewhere may have the same name
                address[m[4]] = at
            end = max(end, at + size)
        elif m[3] in "BDR" and m[4] in own and not m[4].startswith("cyw_"):
            data.append((m[4], at, size))
        if m[3].isupper() and (m[4] in own or m[4] == "cyw_arguments"):
            address[m[4]] = at
    data.sort(key=lambda d: d[1])
    rows = find_lines(tool("addr2line"), elf, 0x200000 if a.bt else 0 if a.wifi else 0x400, end, starts)
    wifi = {}
    if a.wifi:
        words = [struct.unpack(f"<{len(m) // 4}I", m[: len(m) & ~3]) for m in made]
        moved = [i for i, (x, y) in enumerate(zip(*words)) if x != y]
        if any(words[0][i] - words[1][i] != 0x100000 for i in moved) or len(made[0]) > 0x40000:
            sys.exit(f"{name}: cannot be moved in memory, or larger than 256 KB")
        symbol = {
            l.split()[-1]: int(l.split()[0], 16)
            for l in run([tool("nm"), elf.name], cwd=out).splitlines()
            if len(l.split()) == 3
        }
        wifi = {"moved": moved, "total": symbol["_end"]}
        wifi.update(box=symbol["cyw_own_box"], log=symbol["cyw_own_log"])
    image = binary.read_bytes()
    image += bytes(-len(image) % 4)
    binary.write_bytes(image)

    info = {
        "bt": a.bt,
        "calls": {
            f: {
                "address": address[f],
                "returns": r,
                "arguments": [[v.type, v.name, v.kind] for v in g],
                "places": [
                    [address["cyw_arguments"] + v.at, v.size * v.count] if v.pointer else None
                    for v in g
                ],
            }
            for r, f, g in calls
        },
        "data": {s: [at, n] for s, at, n in data},
        "queues": {v.name: [address[v.name], v.size, v.count] for v in shared if v.queue},
        "lines": rows,
    }
    (out / f"{name}.json").write_text(json.dumps(info))
    if a.c:
        (out / f"{name}.h").write_text(c_header(name, headers, a.wifi, calls, shared, buffers, address))
        (out / f"{name}.c").write_text(c_source(name, a.bt, wifi, image, calls, shared, address, rows))
    else:
        print(f"{binary}: {len(image)} bytes")


if __name__ == "__main__":
    main()
