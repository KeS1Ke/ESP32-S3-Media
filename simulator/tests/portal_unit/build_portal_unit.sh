#!/usr/bin/env bash
# Host unit test for the firmware captive-portal handlers (R1/R3 evidence).
# Compiles components/wifi/src/wifi_portal.c + wifi_util.c against the test
# shims; separate from build_sim.sh because this test has its own main().
set -eu
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
if [ ! -f "$ROOT/components/wifi/src/wifi_portal.c" ]; then
    echo "ERROR: cannot find the firmware tree at $ROOT" >&2
    exit 1
fi
CC="${CC:-cc}"
"$CC" -std=c11 -O2 -Wall -Wextra \
    -I"$HERE/shim" -I"$HERE" \
    -I"$ROOT/components/wifi/include" -I"$ROOT/components/wifi/src" \
    "$HERE/portal_unit_test.c" "$HERE/portal_fakes.c" \
    "$ROOT/components/wifi/src/wifi_portal.c" "$ROOT/components/wifi/src/wifi_util.c" \
    "$ROOT/components/wifi/src/wifi_plan_portal.c" \
    -o "$HERE/portal_unit_test"
echo "BUILD OK -> $HERE/portal_unit_test"
