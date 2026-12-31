#!/bin/bash
# Builds everything from nothing: tools/ci.sh pico_w|pico2_w. Needs PICO_SDK_PATH. The
# Thread example is built too if OPENTHREAD_PATH is set, the Zigbee one with AVR_ZIGBEE_PATH,
# the TLS one with BEARSSL_PATH and MICRO_ECC_PATH, the Matter one with MATTER_C_PATH (and OPENTHREAD_PATH).
# wifi_bare needs lib/mbedtls in pico-sdk, or PICO_MBEDTLS_PATH.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd) board=$1 out=$(mktemp -d)
python3 "$root/tools/gen_regs.py" --check
python3 "$root/tests/psm.py"
python3 "$root/tests/offline.py"
python3 "$root/tests/elrs.py"
cmake -S "$root/examples" -B "$out/examples" -G Ninja -DPICO_BOARD=$board -DCYW_GUARD=1 ${OPENTHREAD_PATH:+-DOPENTHREAD_PATH="$OPENTHREAD_PATH"} \
  ${AVR_ZIGBEE_PATH:+-DAVR_ZIGBEE_PATH="$AVR_ZIGBEE_PATH"} \
  ${BEARSSL_PATH:+-DBEARSSL_PATH="$BEARSSL_PATH"} ${MICRO_ECC_PATH:+-DMICRO_ECC_PATH="$MICRO_ECC_PATH"}
cmake --build "$out/examples" --target all bluetooth bt_echo ${OPENTHREAD_PATH:+thread}
if [ -n "${MATTER_C_PATH:-}" ]; then
  cmake -S "$root/examples/matter" -B "$out/matter" -G Ninja -DPICO_BOARD=$board -DOPENTHREAD_PATH="$OPENTHREAD_PATH" -DMATTER_C_PATH="$MATTER_C_PATH"
  cmake --build "$out/matter"
fi
cmake -S "$root/examples" -B "$out/no_psm" -G Ninja -DPICO_BOARD=$board -DCYW_154_PSM=OFF
cmake --build "$out/no_psm" --target ieee802154 sniffer
python3 "$root/tools/new_project.py" "$out/blink" --board $board
cmake -S "$out/blink" -B "$out/blink/build" -G Ninja
cmake --build "$out/blink/build"
find "$out" -name '*.uf2' | sort
