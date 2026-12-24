#!/bin/sh
# make asan: every scenario in a build with AddressSanitizer, JOBS at once; fails when one finds something.
#   asan.sh BUILD_DIR     (SCENARIOS, MORE, SKIP, RUN, JOBS: as for test.sh)
cd "$(dirname "$0")"
B=$1; H=$B/figos-host; OUT=$B/out; SCN=${SCENARIOS:-scenarios}
if [ -n "$ONE" ]; then
  name=$(basename "$ONE" .scn)
  if $H run "$ONE" $RUN --out "$OUT/$name" > "$OUT/$name.log" 2>&1; then echo "ok   $name"; exit 0; fi
  echo "FAIL $name ($OUT/$name.log)"; grep -m1 -A12 'ERROR: AddressSanitizer' "$OUT/$name.log" || tail -3 "$OUT/$name.log"
  exit 1
fi
CPUS=$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)
rm -rf "$OUT" && mkdir -p "$OUT"
for scn in "$SCN"/*.scn $MORE; do
  case " $SKIP " in *" $(basename "$scn" .scn) "*) ;; *) printf '%s\n' "$scn";; esac
done | xargs -P "${JOBS:-$(( (CPUS + 1) / 2 ))}" -I{} env ONE={} sh ./asan.sh "$B" && echo "== PASS (no bad memory access)" || { echo "== FAIL"; exit 1; }
