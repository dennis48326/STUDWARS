#!/bin/bash
# usage: [SEEDS="1 2 ..."] sweep_deep.sh <frames> <outdir> [jobs]
# Every level x one monkey run per seed (LSW_MONKEY, test hook); even seeds also have pad 2 join at read 600.
# Summary: python deep_report.py <outdir>.
TOOLS=/q/Claude/INDIANA/decomp/port/tools
N=$1; OUT=$2; J=${3:-8}
mkdir -p "$OUT"
one() {
  L=$1; S=$2; N=$3; OUT=$4
  cd /q/Claude/INDIANA/decomp/port
  if [ $((S % 2)) = 0 ]; then export LSW_MONKEY_P2=600; else unset LSW_MONKEY_P2; fi
  CARD="$OUT/card.$L.s$S"; mkdir -p "$CARD"  # (one memory card each: parallel runs sharing one made aurora's probe throw)
  LSW_MEMCARD_DIR="$(cygpath -w "$CARD")" LSW_MONKEY=$S timeout 600 ./build/RelWithDebInfo/StudWars.exe --headless --level $L --frames $N > "$OUT/$L.s$S.txt" 2>&1
  echo "exit $?" >> "$OUT/$L.s$S.txt"
}
export -f one
for L in $(cat "$TOOLS/sweep_levels.txt"); do for S in ${SEEDS:-1 2}; do echo "$L $S"; done; done | \
  xargs -P "$J" -n 2 bash -c 'one "$0" "$1" '"$N"' '"$OUT"
