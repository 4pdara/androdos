#!/bin/sh
# Runs interp_jit_bench against an unpacked art-vm-linux-x64-trusted-fixture
# artifact. Usage: run-interp-jit-bench.sh <artifact dir> <bench binary> <work dir> <iterations> [mode...]
set -eu
A=$1; B=$2; W=$3; N=$4; shift 4
mkdir -p "$W/data/dalvik-cache" "$W/system" "$W/art" "$W/tzdata"
BCP=""
for j in core-oj core-libart okhttp bouncycastle apache-xml core-icu4j conscrypt; do
  BCP="$BCP${BCP:+:}$A/art-vm-java/bootclasspath/$j.jar"
done
for mode in "$@"; do
  env ANDROID_DATA="$W/data" ANDROID_ROOT="$W/system" ART_ROOT="$W/art" ANDROID_ART_ROOT="$W/art" \
      ANDROID_I18N_ROOT="$A/art-vm-result/runtime/i18n" ANDROID_TZDATA_ROOT="$W/tzdata" \
      LD_LIBRARY_PATH="$A/art-vm-result/build:$A/art-vm-foundation/build" \
      "$B" "$BCP" "$mode" "$N" 2>"$W/$mode.stderr.log"
done
