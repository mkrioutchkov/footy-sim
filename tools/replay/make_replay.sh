#!/usr/bin/env bash
# One-shot standalone replay: simulate -> match.json -> one HTML file that plays by itself.
#
#   bash tools/replay/make_replay.sh              # seed 13, 35 min
#   bash tools/replay/make_replay.sh 117 20       # seed 117, 20 min
#   ARENA=5 bash tools/replay/make_replay.sh 117 10   # arena drill 5
#   SPEC=match.json bash tools/replay/make_replay.sh  # a match spec: clubs, benches, instructions, its own seed and length
#
# The engine writes match.json itself (--replay-out). Only an arena drill still goes through a
# trace (~8 MB per simulated minute), deleted at the end unless KEEP_TRACE=1. Everything lands
# in build/replay/ (gitignored).
set -euo pipefail
cd "$(dirname "$0")/../.."

SEED="${1:-13}"
MINUTES="${2:-35}"
OUTDIR="${REPLAY_DIR:-build/replay}"
mkdir -p "$OUTDIR"

BIN=build/live.exe
[ -f "$BIN" ] || BIN=build/live
if [ ! -f "$BIN" ]; then
  echo "→ no engine binary, building ..."
  mkdir -p build
  g++ -std=c++20 -O2 -I third_party -o build/live engine/*.cpp
  cp build/live build/live.exe
  BIN=build/live.exe
fi

# Nothing reads the engine's JSON frame stream here, and printing it is most of a run's time.
QUIET_FRAMES="--frame-sample 1000000"
# "python3" on Windows is usually the Microsoft Store stub, which exists but cannot run.
PY=python3
"$PY" --version >/dev/null 2>&1 || PY=python

TRACE="$OUTDIR/s${SEED}.bin"
JSON="$OUTDIR/match.json"
HTML="${REPLAY_OUT:-$OUTDIR/replay.html}"

if [ -n "${ARENA:-}" ]; then
  echo "→ simulating seed $SEED, ${MINUTES}min, arena $ARENA ..."
  "./$BIN" "$SEED" "$MINUTES" --arena "$ARENA" --trace "$TRACE" --no-debug $QUIET_FRAMES >/dev/null
  EXPORT_BIN="$TRACE" EXPORT_SEED="$SEED" EXPORT_MINUTES="$MINUTES" EXPORT_ARENA="$ARENA" \
    EXPORT_OUT="$JSON" "$PY" tools/replay/export_arena.py
elif [ -n "${SPEC:-}" ]; then
  echo "→ simulating $SPEC ..."
  "./$BIN" --match "$SPEC" --no-debug $QUIET_FRAMES --replay-out "$JSON" >/dev/null
else
  echo "→ simulating seed $SEED, ${MINUTES}min ..."
  "./$BIN" "$SEED" "$MINUTES" --no-debug $QUIET_FRAMES --replay-out "$JSON" >/dev/null
fi

"$PY" tools/replay/build_viewer.py "$JSON" "$HTML"

if [ -f "$TRACE" ] && [ "${KEEP_TRACE:-0}" != "1" ]; then
  rm -f "$TRACE"
  echo "→ removed $TRACE (KEEP_TRACE=1 to keep it)"
fi
echo "→ open $HTML"
