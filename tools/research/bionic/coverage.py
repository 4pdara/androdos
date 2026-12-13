#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 AndroDos contributors
"""Research only: how much of bionic's exported API the hand-written subset in
art/windows/java/app_native.cpp (kImports) covers.

Usage: coverage.py <app_native.cpp> <analysis_dir> [ndk_sysroot_lib_dir]
<analysis_dir> holds analyze.py's JSON for libc.so, libm.so, libdl.so.
With an NDK sysroot directory (.../sysroot/usr/lib/x86_64-linux-android/<api>),
the NDK stub libraries' exports (the public NDK API) are counted as well.
"""
import json, os, re, subprocess, sys

def kimports(path):
    text = open(path).read()
    table = re.search(r"const ImportEntry kImports\[\]=\{(.*?)\n\};", text, re.S).group(1)
    return set(re.findall(r'ENTRY\("([^"]+)"', table))

def exports(analysis_dir, name):
    data = json.load(open(os.path.join(analysis_dir, name + ".json")))
    return {e["name"].split("@")[0] for e in data["exported_names"]}

def ndk_exports(sysroot, name):
    path = os.path.join(sysroot, name)
    if not os.path.exists(path):
        return None
    readelf = os.environ.get("READELF", "llvm-readelf")
    out = subprocess.run([readelf, "--dyn-syms", "-W", path], check=True, capture_output=True, text=True).stdout
    names = set()
    for line in out.splitlines():
        parts = line.split()
        if len(parts) >= 8 and parts[0].endswith(":") and parts[6] != "UND" and parts[4] in ("GLOBAL", "WEAK"):
            names.add(parts[7].split("@")[0])
    return names

def main():
    implemented = kimports(sys.argv[1])
    analysis = sys.argv[2]
    sysroot = sys.argv[3] if len(sys.argv) > 3 else None
    print("hand-written kImports entries: %d" % len(implemented))
    union = set()
    for lib in ("libc.so", "libm.so", "libdl.so"):
        real = exports(analysis, lib)
        union |= real
        print("%s: original exports %d, implemented by the subset %d" % (lib, len(real), len(real & implemented)))
        if sysroot:
            ndk = ndk_exports(sysroot, lib)
            if ndk is not None:
                print("  NDK stub (public API) exports %d, implemented by the subset %d, missing %d" %
                      (len(ndk), len(ndk & implemented), len(ndk - implemented)))
    print("kImports names not exported by libc/libm/libdl (other system libraries): %s" % ", ".join(sorted(implemented - union)))

if __name__ == "__main__":
    main()
