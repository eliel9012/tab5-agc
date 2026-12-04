#!/usr/bin/env bash
# Phase 2 host check: builds the socket-free yaAGC core (core/) with the DSKY
# decoder and runs tests/host_dsky.c on both ropes. Run scripts/phase1.sh first.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
B="$ROOT/build"
cc -O2 -w -I"$ROOT/core" -o "$B/host_dsky" "$ROOT/tests/host_dsky.c" \
  "$ROOT/core/agc_port.c" "$ROOT/core/dsky.c" "$ROOT/core/yaAGC/agc_engine.c"
status=0
for P in Comanche055 Luminary099; do
  echo "== $P"
  "$B/host_dsky" "$B/$P.bin" || status=1
done
exit $status
