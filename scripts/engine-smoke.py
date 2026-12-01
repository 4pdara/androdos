"""Exercise our native loader and the OS boundary, with negative controls."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import time

p = argparse.ArgumentParser()
p.add_argument("--engine", required=True)
p.add_argument("--fixtures", required=True)
p.add_argument("--arch", choices=["x64", "arm64"], required=True)
p.add_argument("--output", required=True)
a = p.parse_args()
exe = str(Path(a.engine).resolve())
fixtures = Path(a.fixtures).resolve()
out = Path(a.output).resolve()
out.mkdir(parents=True, exist_ok=True)
records = []


def run(label, arguments, success=True):
    start = time.monotonic()
    result = subprocess.run([exe, *map(str, arguments)], capture_output=True, text=True, encoding="utf-8", timeout=30)
    record = {"case": label, "exit": result.returncode, "seconds": time.monotonic() - start,
              "stdout": result.stdout, "stderr": result.stderr}
    records.append(record)
    (out / "cases.json").write_text(json.dumps(records, indent=2))
    assert (result.returncode == 0) == success, record
    return result


for item in json.loads((fixtures / "manifest.json").read_text()):
    assert hashlib.sha256((fixtures / item["file"]).read_bytes()).hexdigest() == item["sha256"]
guest = fixtures / f"probe-{a.arch}.so"
doctor = json.loads(run("doctor", ["doctor"]).stdout)
assert doctor["android_apk"] is False and doctor["art"] is False
assert doctor["uses_external_compatibility_engine"] is False
inspect = json.loads(run("inspect-android-target-elf", ["inspect-elf", guest]).stdout)
assert inspect["executed"] is False and inspect["machine"] == (62 if a.arch == "x64" else 183)
proof = json.loads(run("execute-elf-in-appcontainer", ["self-test", guest]).stdout)
assert proof["passed"] and proof["appcontainer"] == 1 and proof["sid_verified_by_parent"]
assert proof["positive_control_host_read"] > 0 and proof["positive_control_peer_read"] > 0
assert proof["positive_control_handle_visible"] == proof["positive_control_environment_visible"] == 1
assert proof["host_read"] == -5 and proof["peer_read"] == -5
assert proof["own_written"] == proof["own_read"] == len(b"androdos-private-data\n")
assert proof["relative_relocations"] > 0 and proof["profiles_removed"] and proof["workspace_removed"]
assert proof["secret_environment_exposed"] == proof["unlisted_handle_exposed"] == 0
guard = run("no-unrestricted-guest-fallback", ["--internal-guest", "--sid", "S-1-15-2-0"], False)
assert "requires the expected AppContainer token" in guard.stderr
original = guest.read_bytes()


def malformed(label, data, load=False):
    path = out / (label + ".so")
    path.write_bytes(data)
    return run(label, ["self-test" if load else "inspect-elf", path], False)


malformed("truncated", original[:63])
bad = bytearray(original)
struct.pack_into("<Q", bad, 32, 0xFFFFFFFFFFFFFFFF)
malformed("overflowing-program-table", bad)
bad = bytearray(original)
table, count = struct.unpack_from("<Q", bad, 32)[0], struct.unpack_from("<H", bad, 56)[0]
dynamic = None
for i in range(count):
    position = table + i * 56
    kind, flags = struct.unpack_from("<II", bad, position)
    if kind == 1 and flags & 1:
        struct.pack_into("<I", bad, position + 4, flags | 2)
    if kind == 2:
        dynamic = struct.unpack_from("<Q", bad, position + 8)[0]
malformed("writable-executable-segment", bad)
# Resolve the actual RELA file offset from the dynamic and load tables.
assert dynamic is not None
rela_address = None
for at in range(dynamic, len(original) - 15, 16):
    tag, value = struct.unpack_from("<QQ", original, at)
    if tag == 0:
        break
    if tag == 7:
        rela_address = value
assert rela_address is not None
rela_offset = None
for i in range(count):
    position = table + i * 56
    if struct.unpack_from("<I", original, position)[0] != 1:
        continue
    offset, address = struct.unpack_from("<QQ", original, position + 8)
    file_size = struct.unpack_from("<Q", original, position + 32)[0]
    if address <= rela_address < address + file_size:
        rela_offset = offset + rela_address - address
assert rela_offset is not None
bad = bytearray(original)
struct.pack_into("<Q", bad, rela_offset, 64 * 1024 * 1024)
relocation = malformed("out-of-bounds-relocation", bad, True)
assert "relocation is outside" in relocation.stderr
bad = bytearray(original)
struct.pack_into("<Q", bad, rela_offset + 8, 0xFFFFFFFF)
relocation = malformed("unsupported-relocation-type", bad, True)
assert "Only symbol-free RELATIVE" in relocation.stderr
bad = bytearray(original)
struct.pack_into("<Q", bad, dynamic, 1)  # DT_NEEDED; never silently ignored
dependency = malformed("unsupported-dependency", bad, True)
assert "dependencies require a future linker" in dependency.stderr
bad = original.replace(b"androdos_guest_entry", b"androdos_guest_wrong")
entry = malformed("missing-probe-entry", bad, True)
assert "does not export" in entry.stderr
other = fixtures / f"probe-{'arm64' if a.arch == 'x64' else 'x64'}.so"
wrong_arch = run("wrong-cpu", ["self-test", other], False)
assert "architecture" in wrong_arch.stderr
run("guest-fault-contained", ["self-test", fixtures / f"probe-{a.arch}-fault.so"], False)
timeout = run("guest-timeout-contained", ["self-test", fixtures / f"probe-{a.arch}-hang.so"], False)
assert "timed out" in timeout.stderr
run("controller-still-alive", ["doctor"])
summary = {"milestone": "native-elf-foundation", "architecture": a.arch, "passed": True,
           "cases": len(records), "proof": proof, "android_apk_supported": False, "art_connected": False,
           "limits": "Freestanding, same-architecture ELF64 test ABI. No bionic, Linux syscalls, JNI, ART or Android Activities yet."}
(out / "summary.json").write_text(json.dumps(summary, indent=2))
print(json.dumps(summary, indent=2))
