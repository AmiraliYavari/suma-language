#!/bin/sh
# Runs every tests/*.suma and compares stdout+stderr with the matching .out file.
BIN=${1:-./suma}
fail=0; total=0
for t in tests/*.suma; do
    total=$((total + 1))
    want="${t%.suma}.out"
    got=$("$BIN" "$t" 2>&1 | tr -d '\r')
    if [ "$got" != "$(tr -d '\r' < "$want")" ]; then
        echo "FAIL $t"; echo "$got" | head -10; fail=$((fail + 1))
    fi
done
echo "$((total - fail))/$total tests passed"
[ "$fail" -eq 0 ]
