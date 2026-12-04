#!/usr/bin/env bash
# Phase 1: fetch the Apollo 11 AGC sources and the Virtual AGC tools, build the
# yaYUL assembler and the yaAGC emulator, assemble Comanche055 (CM) and
# Luminary099 (LM), check both against the physical rope dumps, and run the
# headless DSKY test on each.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TP="$ROOT/third_party"
B="$ROOT/build"
VAGC_SHA=8e054a1793e142cf1404d0b8f001d9e6108ea980
APOLLO_SHA=e7576d50f7c279a707cfaa71be2020592dbf43a8
JOBS="$(sysctl -n hw.ncpu 2>/dev/null || nproc)"

fetch() {  # fetch <url> <dir> <sha> [sparse dirs...]
  local url=$1 dir=$2 sha=$3; shift 3
  if [ ! -d "$dir/.git" ]; then
    git init -q "$dir"
    git -C "$dir" remote add origin "$url"
    if [ $# -gt 0 ]; then
      git -C "$dir" config extensions.partialClone origin
      git -C "$dir" sparse-checkout set "$@"
    fi
  fi
  if [ "$(git -C "$dir" rev-parse HEAD 2>/dev/null)" != "$sha" ]; then
    git -C "$dir" fetch -q --depth 1 --filter=blob:none origin "$sha"
    git -C "$dir" checkout -q --detach FETCH_HEAD
  fi
}

echo "== fetch"
mkdir -p "$TP" "$B"
fetch https://github.com/virtualagc/virtualagc.git "$TP/virtualagc" "$VAGC_SHA" \
  yaYUL yaAGC Tools Luminary099 Comanche055
fetch https://github.com/chrislgarry/Apollo-11.git "$TP/Apollo-11" "$APOLLO_SHA"

V="$TP/virtualagc"
echo "== build tools"
make -s -C "$V/yaYUL" NATIVE=1 cc=cc -j"$JOBS" yaYUL >/dev/null 2>&1
make -s -C "$V/yaAGC" NATIVE=1 cc=cc libyaAGC.a >/dev/null 2>&1
make -s -C "$V/yaAGC" NATIVE=1 cc=cc -j"$JOBS" yaAGC >/dev/null 2>&1
cc -O2 -DNVER='"tab5"' -o "$V/Tools/oct2bin" "$V/Tools/oct2bin.c" "$V/Tools/utils.c"
for t in yaYUL/yaYUL yaAGC/yaAGC Tools/oct2bin; do
  [ -x "$V/$t" ] || { echo "missing $t"; exit 1; }
done

status=0
for P in Comanche055 Luminary099; do
  echo "== $P"
  (cd "$V/$P" && "$V/Tools/oct2bin" <"$P.binsource" >/dev/null && mv oct2bin.bin "$B/$P.ref.bin")

  W="$B/src-$P"
  rm -rf "$W"; mkdir -p "$W"; cp "$V/$P"/*.agc "$W"/
  (cd "$W" && "$V/yaYUL/yaYUL" --unpound-page MAIN.agc >MAIN.agc.lst 2>&1) || true
  grep -E "^Fatal errors" "$W/MAIN.agc.lst"
  if cmp -s "$W/MAIN.agc.bin" "$B/$P.ref.bin"; then
    cp "$W/MAIN.agc.bin" "$B/$P.bin"
    echo "rope matches physical dump: $(shasum -a 256 "$B/$P.bin" | cut -d' ' -f1)"
  else
    echo "ROPE MISMATCH"; status=1; continue
  fi

  python3 "$ROOT/tools/codediff.py" "$V/$P" "$TP/Apollo-11/$P" >"$B/diff-$P.txt"
  echo "chrislgarry/Apollo-11 vs proofed source: $(tail -1 "$B/diff-$P.txt")"

  port=19697; [ "$P" = Luminary099 ] && port=19797
  python3 "$ROOT/tools/dsky_test.py" "$V/yaAGC/yaAGC" "$B/$P.bin" --port "$port" \
    | grep -E "^(PASS|FAIL|OK|[0-9]+ check)" || status=1
done
exit $status
