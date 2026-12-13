#!/bin/sh
# Usage: tests/hosts/run_bizhawk.sh <path/to/EmuHawk.exe> <path/to/rom>
# Stages the BizHawk variant + test, starts EmuHawk with --lua; the script calls client.exit() itself.
# If EmuHawk is still running after the result appears (or on timeout), stops ONLY that process.
set -e
EMU="$1"; ROM="$2"
[ -x "$EMU" ] && [ -f "$ROM" ] || { echo "usage: $0 <EmuHawk.exe> <rom>"; exit 2; }
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
STAGE="$ROOT/build/hosttest/bizhawk"
rm -rf "$STAGE"; mkdir -p "$STAGE/fixtures"
cp "$ROOT/build/dist/bizhawk/luacousma.dll" "$ROOT/tests/hosts/host_test.lua" "$STAGE/"
cp "$ROOT"/tests/fixtures/*.wav "$ROOT"/tests/fixtures/*.ogg "$STAGE/fixtures/"
# Absolute stage dir for the script: BizHawk cannot LoadLibrary a relative "./luacousma.dll".
LCM_HOST_DIR="$(cygpath -w "$STAGE")" "$EMU" "--lua=$(cygpath -w "$STAGE/host_test.lua")" "$(cygpath -w "$ROM")" >/dev/null 2>&1 &
PID=$!
for i in $(seq 1 90); do
  if [ -f "$STAGE/host_result.txt" ] && grep -q "^RESULT" "$STAGE/host_result.txt"; then break; fi
  sleep 1
done
sleep 2
kill "$PID" 2>/dev/null || true
cat "$STAGE/host_result.txt" 2>/dev/null || echo "RESULT: no result file (timeout)"
grep -q "^RESULT: ALL PASSED" "$STAGE/host_result.txt"
