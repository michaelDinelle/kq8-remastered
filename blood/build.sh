#!/bin/sh
# Makes lib/blood from the sources here. They come ready-made, so only whoever changes them needs this, and Blood 0.0.23 or newer:
#   BLOOD=path/to/blood blood/build.sh
set -e
cd "$(dirname "$0")"
b=${BLOOD:-blood} to=../lib/blood
mkdir -p $to
$b check
$b test ear eye mouth
$b build small.main --opt 3 --lto full -o $to/small
strip $to/small && codesign -s - -f $to/small
for t in mac: ios:ios-arm64 simulator:ios-sim-arm64; do
    target=
    [ ${t%%:*} = mac ] || target="--target ${t#*:}"
    $b build live --emit staticlib --opt 3 $target -o $to/${t%%:*}.a
    strip -S -x $to/${t%%:*}.a
done
ls -l $to
