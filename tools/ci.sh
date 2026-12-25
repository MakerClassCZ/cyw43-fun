#!/bin/bash
# Builds everything from nothing: tools/ci.sh pico_w|pico2_w. Needs PICO_SDK_PATH. The
# Thread example is built too if OPENTHREAD_PATH is set.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd) board=$1 out=$(mktemp -d)
python3 "$root/tools/gen_regs.py" --check
cmake -S "$root/examples" -B "$out/examples" -G Ninja -DPICO_BOARD=$board -DCYW_GUARD=1 ${OPENTHREAD_PATH:+-DOPENTHREAD_PATH="$OPENTHREAD_PATH"}
cmake --build "$out/examples"
python3 "$root/tools/new_project.py" "$out/blink" --board $board
cmake -S "$out/blink" -B "$out/blink/build" -G Ninja
cmake --build "$out/blink/build"
find "$out" -name '*.uf2' | sort
[ "$(find "$out" -name '*.uf2' | wc -l)" = $((10 + ${OPENTHREAD_PATH:+1}+0)) ]
