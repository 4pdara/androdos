#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 AndroDos contributors
# Research only: obtains the original bionic x86-64 libraries (libc.so,
# libm.so, libdl.so, libdl_android.so, ld-android.so, linker64) from Google's
# official Android 16 (API 36) x86_64 emulator system image, as listed by the
# SDK repository (sys-img2-3.xml, package system-images;android-36;default;x86_64).
#
# Usage: fetch_bionic.sh <work_dir> <out_dir>
# Needs curl, unzip, python3, debugfs (e2fsprogs).
#
# Path inside the image: system.img (GPT) -> super (liblp) -> system (ext4)
# -> /system/apex/com.android.runtime.apex (zip) -> apex_payload.img (ext4)
# -> /lib64/bionic/{libc,libm,libdl,libdl_android}.so and /bin/linker64;
# ld-android.so is /system/lib64/ld-android.so in the system partition.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
work=$1 out=$2
mkdir -p "$work" "$out"
work=$(cd "$work" && pwd) out=$(cd "$out" && pwd)

repo=https://dl.google.com/android/repository/sys-img/android
zip=x86_64-36_r02.zip
sha1=829c076e8ff448a336097ae25a355b495ba36e2c   # from sys-img2-3.xml
curl -fsS -o "$work/sys-img2-3.xml" "$repo/sys-img2-3.xml"
grep -q "<checksum type=\"sha1\">$sha1</checksum>" "$work/sys-img2-3.xml" \
  || { echo "repository XML no longer lists $zip with sha1 $sha1" >&2; exit 1; }
[ -f "$work/$zip" ] || curl -fsS --retry 3 -o "$work/$zip" "$repo/$zip"
echo "$sha1  $work/$zip" | sha1sum -c -
sha256sum "$work/$zip" | tee "$out/source.sha256"

rm -rf "$work/img" && mkdir -p "$work/img"
unzip -q -o "$work/$zip" x86_64/system.img x86_64/build.prop x86_64/source.properties -d "$work/img"
cp "$work/img/x86_64/build.prop" "$work/img/x86_64/source.properties" "$out/"

python3 -I "$here/extract_sysimg.py" "$work/img/x86_64/system.img" system "$work/system_partition.img"
rm -f "$work/img/x86_64/system.img"
dump() { debugfs -R "dump $2 $3" "$1" >/dev/null 2>&1; [ -s "$3" ] || { echo "cannot extract $2" >&2; exit 1; }; }
dump "$work/system_partition.img" /system/apex/com.android.runtime.apex "$work/com.android.runtime.apex"
dump "$work/system_partition.img" /system/lib64/ld-android.so "$out/ld-android.so"
debugfs -R "stat /system/lib64/libc.so" "$work/system_partition.img" 2>/dev/null | grep -i "fast link" | tee "$out/system_lib64_libc_link.txt"
rm -f "$work/system_partition.img"

rm -rf "$work/apex" && mkdir -p "$work/apex"
unzip -q -o "$work/com.android.runtime.apex" apex_payload.img apex_manifest.pb apex_build_info.pb -d "$work/apex"
for lib in libc.so libm.so libdl.so libdl_android.so; do
  dump "$work/apex/apex_payload.img" "/lib64/bionic/$lib" "$out/$lib"
done
dump "$work/apex/apex_payload.img" /bin/linker64 "$out/linker64"
(cd "$out" && sha256sum libc.so libm.so libdl.so libdl_android.so ld-android.so linker64 | tee bionic.sha256)
