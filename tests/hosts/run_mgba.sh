#!/bin/sh
# Usage: tests/hosts/run_mgba.sh <path/to/mGBA.exe (0.11+, supports --script)> <path/to/rom.gba>
# Stages the mGBA variant + test, starts mGBA, waits for the result, then stops ONLY that mGBA process.
set -e
EMU="$1"; ROM="$2"
[ -x "$EMU" ] && [ -f "$ROM" ] || { echo "usage: $0 <mGBA.exe> <rom>"; exit 2; }
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
STAGE="$ROOT/build/hosttest/mgba"
rm -rf "$STAGE"; mkdir -p "$STAGE/fixtures"
cp "$ROOT/build/dist/mgba/luacousma.dll" "$ROOT/tests/hosts/host_test.lua" "$STAGE/"
cp "$ROOT"/tests/fixtures/*.wav "$ROOT"/tests/fixtures/*.ogg "$STAGE/fixtures/"
"$EMU" --script "$(cygpath -w "$STAGE/host_test.lua")" "$(cygpath -w "$ROM")" >/dev/null 2>&1 &
PID=$!
for i in $(seq 1 60); do
  if [ -f "$STAGE/host_result.txt" ] && grep -q "^RESULT" "$STAGE/host_result.txt"; then break; fi
  sleep 1
done
kill "$PID" 2>/dev/null || true
cat "$STAGE/host_result.txt" 2>/dev/null || echo "RESULT: no result file (timeout)"
grep -q "^RESULT: ALL PASSED" "$STAGE/host_result.txt"
