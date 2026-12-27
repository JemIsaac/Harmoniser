#!/bin/bash
# usage: Tests/run.sh <HarmoniserTests binary>
D=$(mktemp -d)
for s in detector16 detector44 detector48 notes rates chords noise freeze update; do ("$1" $s > "$D/$s"; echo $? > "$D/$s.code") & done
wait
"$1" speed > "$D/speed"; echo $? > "$D/speed.code"
for f in "$D"/*.code; do cat "${f%.code}"; done
F=$(grep -L '^0$' "$D"/*.code); rm -r "$D"; [ -z "$F" ]
