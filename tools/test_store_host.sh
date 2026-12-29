#!/bin/sh -e
# Builds and runs test_store_host.c with the firmware's own tag_fw/oepl2/store.c. Argument: another store.c to test.
cd "$(dirname "$0")"; D=$(mktemp -d); O=../tag_fw/oepl2; trap 'rm -rf "$D"' EXIT
cat $O/flashmap.h $O/store.h "${1:-$O/store.c}" | grep -v '#pragma once\|#include "' > "$D/store_host.inc"
gcc -Wall -O2 -I"$D" -o "$D/t" test_store_host.c && "$D/t"
