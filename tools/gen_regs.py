"""regs/*.csv -> include/cyw/regs.h, chip/rom.h, docs/registers.md. Run after editing the tables; `--check` only compares."""

import csv, pathlib, sys

root = pathlib.Path(__file__).resolve().parent.parent
rows = list(csv.DictReader(open(root / "regs/registers.csv", encoding="utf-8")))
rom = list(csv.DictReader(open(root / "regs/rom.csv", encoding="utf-8")))
hangs = [int(l, 0) for l in open(root / "regs/phy_hangs.txt") if l.startswith("0x")]
S = {  # space: (added to the address, name prefix in C, title, how to reach it)
    "GSPI": (
        0,
        None,
        "Bus, function 0",
        "The registers of the bus interface itself. The library sets them, there is no call for them.",
    ),
    "F1": (
        0,
        None,
        "Bus, function 1, above the window",
        "Window into the chip and clock requests. The library sets them.",
    ),
    "CORE": (0x18000000, "", "Cores", "Base addresses. Every core also has a wrapper 1 MB higher."),
    "WRAP": (
        0,
        "",
        "Wrapper of a core",
        "Add to `..._WRAP`, for example `CM3_WRAP + AI_RESETCTRL`.",
    ),
    "CC": (
        0x18000000,
        "CC_",
        "Chipcommon",
        "Direct: `cyw_r32()` on the host, `REG32()` in the chip.",
    ),
    "PMU": (0x18000000, "PMU_", "Power and clocks", "Direct."),
    "SOCSRAM": (0x18004000, "SOCSRAM_", "Memory", "Direct."),
    "MAC": (
        0x18001000,
        "MAC_",
        "MAC (d11)",
        "Direct, after `cyw_radio_start()`. Before it the core is in reset and an access from the chip stops the bus until the next `cyw_up()`.",
    ),
    "PHY": (
        0,
        "PHY_",
        "PHY",
        "`phy_r()`, `phy_w()`, `phy_m()` in the chip only; from the host through a chip program, such as the monitor.",
    ),
    "RADIO": (
        0,
        "RADIO_",
        "Radio 20692",
        "`radio_r()`, `radio_w()`, `radio_m()` in the chip only.",
    ),
    "BT": (
        0,
        "BT_",
        "Bluetooth CPU",
        "Addresses as this CPU sees them, `REG32()` in a program built with `BT`. From the Wi-Fi CPU and the host add `CYW_BT_WINDOW`, 0x19000000.",
    ),
    "PHYTAB": (0, "PHY_", "PHY tables", "Through the ROM functions TABLE_READ and TABLE_WRITE."),
}
LEVEL = {
    "measured": "seen to work this way on a board",
    "public": "from public source code or the datasheet, used here",
    "code": "read from code that runs in the chip, not tested alone",
    "guess": "a guess",
}


def span(b):
    p = [int(x) for x in b.split(":")]
    return p[-1], p[0]


def check():
    seen = {}
    for r in rows:
        assert (
            r["space"] in S
            and r["sure"] in LEVEL
            and r["source"]
            and None not in r
            and None not in r.values()
        ), r
        assert bool(r["bits"]) == bool(r["field"]), r
        k = (r["space"], r["reg"])
        assert seen.setdefault(k, r["addr"]) == r["addr"], r
        if r["bits"]:
            lo, hi = span(r["bits"])
            assert 0 <= lo <= hi < 32, r


def header():
    o = [
        "// Made by tools/gen_regs.py from regs/registers.csv. What each one does and how sure that is: docs/registers.md",
        "#pragma once",
    ]
    last = None
    for r in rows:
        base, pre, *_ = S[r["space"]]
        if pre is None:
            continue
        n = pre + r["reg"]
        if n != last:
            o.append("#define %-24s 0x%xu" % (n, base + int(r["addr"], 0)))
            last = n
        if r["bits"]:
            lo, hi = span(r["bits"])
            o.append(
                "#define   %-28s 0x%xu"
                % (n + "_" + r["field"] + "_M", ((1 << (hi - lo + 1)) - 1) << lo)
            )
            o += ["#define   %-28s %d" % (n + "_" + r["field"] + "_S", lo)] if hi > lo else []
    return "\n".join(o) + "\n"


def romh():
    o = [
        "// Made by tools/gen_regs.py from regs/rom.csv. Functions in the ROM of the CYW43439; call with CYW_ROM(name, ...).",
        "// Valid while cyw_rom_ok() is true.",
        "#pragma once",
    ]
    return (
        "\n".join(
            o
            + [
                "#define %-20s %su  // %s"
                % ("ROM_" + r["name"], r["addr"], (r["args"] + " " + r["meaning"]).strip())
                for r in rom
            ]
        ).replace("  // \n", "\n")
        + "\n"
    )


def doc():
    o = [
        "# Registers of the CYW43439",
        "",
        "Made by `tools/gen_regs.py` from `regs/registers.csv`; correct mistakes there. Broadcom and Infineon do not document any of this, so each line says how it is known:",
        "",
    ]
    o += ["- **%s**: %s" % x for x in LEVEL.items()]
    o += [
        "",
        '"PicoPad" is one board with a Pico W module; the names are ours unless the source is public. `f` is the carrier in MHz.',
        "",
    ]
    esc = lambda s: s.replace("|", "\\|")
    for k, (base, pre, title, how) in S.items():
        o += [
            "## " + title,
            "",
            how,
            "",
            "| address | name | bits | field | meaning | known | source |",
            "|---|---|---|---|---|---|---|",
        ]
        o += [
            "| %s | %s | %s | %s | %s | %s | %s |"
            % (
                "0x%x" % (base + int(r["addr"], 0)),
                "`%s`" % ((pre or "") + r["reg"]),
                r["bits"],
                r["field"],
                esc(r["meaning"]),
                r["sure"],
                esc(r["source"]),
            )
            for r in rows
            if r["space"] == k
        ] + [""]
    o += [
        "## PHY registers that can stop the bus",
        "",
        "Started with `cyw_radio_start()`, 1042 PHY registers took a write with each bit changed in turn, and none stopped the bus (PicoPad). "
        "When the Wi-Fi firmware had started the radio, a write to one of these %d stopped the bus of the chip until the next power cycle. Why is not known:"
        % len(hangs),
        "",
        ", ".join("0x%x" % x for x in hangs),
        "",
    ]
    o += [
        "## Events for the capture",
        "",
        "For `cyw_radio_capture(event, after)`. Times are from the start of a frame, measured on a PicoPad.",
        "",
        "| event | happens |",
        "|---|---|",
        "| 2 | channel busy (a level, not an edge) |",
        "| 3 | first sign of an OFDM frame, about 1.3 us (0.8 us before event 10) |",
        "| 7 | OFDM, about 4.3 us (1.2 us after event 10) |",
        "| 9 | OFDM, about 9.6 us (0.4 us before event 19) |",
        "| 6, 11 | channel free |",
        "| 10 | any energy, 3.1 us |",
        "| 19 | OFDM, about 10 us |",
        "| 20 | OFDM training, 16.6 us |",
        "| 24, 25 | DSSS, 18 and 27 us |",
        "| 26 | end of the DSSS sync, 146.5 us |",
        "| 18, 21 | at once, always |",
        "| 27, 28 | compare a value from `PHY_CAP_COMPARE`; not explored |",
        "",
        "Events 3, 7 and 9 were measured on a Pico W against events 10, 19 and 20 of the same run and put on the scale of this",
        "table; the steps between events are good to 0.1 us, the times from the frame start to about 0.8 us. The OFDM events",
        "come at the same time for 6 and 54 Mb/s frames. They need a fixed gain that fits the signal: at gain 20 and 24 they",
        "stopped 18 to 20 of 20 captures at the frame start of a sender on the same desk and none with that sender off; at",
        "gain 30 events 3, 7, 9 and 19 also fire on noise.",
        "",
    ]
    o += [
        "## ROM functions",
        "",
        "`phy` is the structure that `cyw_radio_start()` fills in, `cyw_phy`.",
        "",
        "| address | name | arguments | meaning | known |",
        "|---|---|---|---|---|",
    ]
    o += [
        "| %s | `ROM_%s` | %s | %s | %s |"
        % (r["addr"], r["name"], r["args"], r["meaning"], r["sure"])
        for r in rom
    ]
    return "\n".join(o) + "\n"


check()
bad = 0
for f, t in (
    ("include/cyw/regs.h", header()),
    ("chip/rom.h", romh()),
    ("docs/registers.md", doc()),
):
    p = root / f
    if "--check" in sys.argv:
        if not p.exists() or p.read_text(encoding="utf-8") != t:
            print("out of date:", f)
            bad = 1
    else:
        p.write_text(t, encoding="utf-8", newline="\n")
sys.exit(bad)
