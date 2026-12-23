"""Makes a new project with a program for the chip and one for the Pico:

python tools/new_project.py ../blink
python tools/new_project.py ../blink --board pico2_w
"""

import argparse, pathlib, re, sys

SDK = pathlib.Path(__file__).resolve().parent.parent


def newest(folder):
    """The newest version that the Pico extension of VS Code has installed, or ''"""
    found = [p.name for p in (pathlib.Path.home() / ".pico-sdk" / folder).glob("*") if p.is_dir()]
    return max(found, key=lambda v: [int(n) for n in re.findall(r"\d+", v)], default="")


p = argparse.ArgumentParser(
    description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
)
p.add_argument("folder", type=pathlib.Path)
p.add_argument("--board", default="pico_w", choices=["pico_w", "pico2_w"])
a = p.parse_args()

name = re.sub(r"\W", "_", a.folder.resolve().name, flags=re.ASCII)
if name in ("chip", "main", "test"):
    sys.exit(f"Give the folder another name than '{name}', it is taken inside the project.")
if a.folder.exists() and any(a.folder.iterdir()):
    sys.exit(f"{a.folder} is not empty.")
a.folder.mkdir(parents=True, exist_ok=True)
values = {
    "NAME": name,
    "BOARD": a.board,
    "CYW43_FUN_PATH": SDK.as_posix(),
    "SDK_VERSION": newest("sdk") or "2.3.1",
    "TOOLCHAIN_VERSION": newest("toolchain") or "14_2_Rel1",
}
for f in (SDK / "template").iterdir():
    text = re.sub(r"@([A-Z0-9_]+)@", lambda m: values[m[1]], f.read_text(encoding="utf-8"))
    to = a.folder / (".gitignore" if f.name == "gitignore" else f.name)
    to.write_text(text, encoding="utf-8", newline="\n")
print(f"{a.folder}: chip.c runs in the chip, main.c in the Pico. Build it with:\n")
print(f"    cd {a.folder}\n    cmake -B build -G Ninja\n    cmake --build build\n")
print(f"and copy build/{name}.uf2 to the board.")
