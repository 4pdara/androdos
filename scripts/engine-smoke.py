"""Exercise our native loader and the OS boundary, with negative controls."""
if not __debug__:
    raise RuntimeError('Optimized Python disables required validation; run without -O')
import argparse
import hashlib
import json
from pathlib import Path
import struct
import shutil
import subprocess
import time

p = argparse.ArgumentParser()
p.add_argument("--engine", required=True)
p.add_argument("--fixtures", required=True)
p.add_argument("--arch", choices=["x64", "arm64"], required=True)
p.add_argument("--output", required=True)
p.add_argument("--art-memmap", action="store_true", help="Require the native x64 ART memory component package and probes")
p.add_argument("--art-dex", action="store_true", help="Require original Windows x64 DEX verification in AppContainer; no Java execution")
a = p.parse_args()
exe = str(Path(a.engine).resolve())
fixtures = Path(a.fixtures).resolve()
out = Path(a.output).resolve()
out.mkdir(parents=True, exist_ok=True)
records = []


def run(label, arguments, success=True, engine=exe, working_directory=None):
    start = time.monotonic()
    result = subprocess.run([engine, *map(str, arguments)], cwd=working_directory, capture_output=True, text=True, encoding="utf-8", timeout=30)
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
relr = json.loads(run("packed-relr-pointers-in-appcontainer", ["self-test", fixtures / f"probe-relr-{a.arch}.so"]).stdout)
assert relr["passed"] and relr["appcontainer"] == 1 and relr["sid_verified_by_parent"]
assert relr["relative_relocations"] >= 130 and relr["loaded_modules"] == 1
assert relr["own_written"] == relr["own_read"] == len(b"androdos-private-data\n")
assert relr["host_read"] == relr["peer_read"] == -5
assert relr["secret_environment_exposed"] == relr["unlisted_handle_exposed"] == 0
assert relr["profiles_removed"] and relr["workspace_removed"]
low4g = json.loads(run("low4g-memory-in-appcontainer", ["self-test", fixtures / f"probe-low4g-{a.arch}.so"]).stdout)
assert low4g["passed"] and low4g["appcontainer"] == 1 and low4g["sid_verified_by_parent"]
assert low4g["low4g_maps_created"] == 200 and 0x10000 < low4g["low4g_highest_end"] < 0x100000000
assert low4g["maps_created"] == 208 and low4g["explicit_unmaps"] == 192 and low4g["automatic_unmaps"] == 16
assert low4g["resource_value"] == 6 and low4g["resource_workers"] == low4g["threads_created"] == low4g["threads_joined"] == 3
assert low4g["resource_denied"] == 5 and low4g["resource_limits"] == 2 and low4g["resource_failure_line"] == 0
assert low4g["live_maps"] == low4g["live_bytes"] == low4g["live_threads"] == 0
assert low4g["host_read"] == low4g["peer_read"] == -5
assert low4g["secret_environment_exposed"] == low4g["unlisted_handle_exposed"] == 0
assert low4g["profiles_removed"] and low4g["workspace_removed"]
for kind in ("readonly", "freed"):
    failure = run(f"low4g-{kind}-write-contained", ["self-test", fixtures / f"probe-low4g-{a.arch}-{kind}.so"], False)
    assert "child exit 3221225477" in failure.stderr, failure.stderr
dex = None
if a.art_dex:
    assert a.arch == "x64", "Native original DEX package currently targets Windows x64"
    dex_guest = fixtures / "probe-art-dex-x64.so"
    dex = json.loads(run("original-ART-DEX-in-AppContainer", ["self-test", dex_guest]).stdout)
    assert dex["passed"] and dex["appcontainer"] == 1 and dex["sid_verified_by_parent"]
    assert dex["art_dex_passed"] == 1 and dex["art_dex_checks"] >= 140
    assert dex["art_dex_positive_cases"] == 3 and dex["art_dex_negative_cases"] == 9
    assert dex["art_dex_repeat_rounds"] == 64 and dex["art_dex_answer_bytecode_verified"] == 3
    assert dex["art_dex_dex_files"] == 4 and dex["art_dex_classes"] >= 5 and dex["art_dex_methods"] >= 5
    assert dex["art_dex_live_regions"] == dex["art_dex_live_pages"] == dex["art_dex_failure_line"] == 0
    assert dex["resource_value"] == 42 and dex["resource_denied"] == 2 and dex["resource_failure_line"] == 0
    assert dex["host_read"] == dex["peer_read"] == -5
    assert dex["secret_environment_exposed"] == dex["unlisted_handle_exposed"] == 0
    assert dex["profiles_removed"] and dex["workspace_removed"]
    directory = out / "dex-missing-provider"
    directory.mkdir()
    copied_engine = directory / "AndroDos.Engine.exe"
    shutil.copyfile(exe, copied_engine)
    missing = run("no-CWD-PATH-dex-provider-fallback", ["self-test", dex_guest], False,
                  str(copied_engine), str(Path(exe).parent))
    assert "Cannot stage dex component: AndroDos.ArtDex.dll" in missing.stderr
memmap = None
if a.art_memmap:
    assert a.arch == "x64", "Native ART MemMap package currently targets Windows x64"
    memmap_guest = fixtures / "probe-art-memmap-x64.so"
    memmap = json.loads(run("original-ART-MemMap-in-AppContainer", ["self-test", memmap_guest]).stdout)
    assert memmap["passed"] and memmap["appcontainer"] == 1 and memmap["sid_verified_by_parent"]
    assert memmap["art_memmap_passed"] == 1 and memmap["art_memmap_checks"] > 4000
    assert memmap["art_memmap_anonymous_maps"] >= 261 and memmap["art_memmap_worker_rounds"] == 256
    assert memmap["art_memmap_reservation_splits"] == 1
    assert 65536 < memmap["art_memmap_low_highest_end"] < 0x100000000
    assert memmap["art_memmap_live_regions"] == memmap["art_memmap_live_pages"] == 0
    assert memmap["resource_value"] == 42 and memmap["resource_denied"] == 2 and memmap["resource_failure_line"] == 0
    assert memmap["host_read"] == memmap["peer_read"] == -5
    assert memmap["secret_environment_exposed"] == memmap["unlisted_handle_exposed"] == 0
    assert memmap["profiles_removed"] and memmap["workspace_removed"]
    for kind in ("readonly", "freed"):
        failure = run(f"original-ART-MemMap-{kind}-write-contained",
                      ["self-test", fixtures / f"probe-art-memmap-x64-{kind}.so"], False)
        assert "AppContainer child exit 3221225477" in failure.stderr, failure.stderr
    directory = out / "memmap-missing-provider"
    directory.mkdir()
    copied_engine = directory / "AndroDos.Engine.exe"
    shutil.copyfile(exe, copied_engine)
    missing = run("no-CWD-PATH-memmap-provider-fallback", ["self-test", memmap_guest], False,
                  str(copied_engine), str(Path(exe).parent))
    assert "Cannot stage memmap component: AndroDos.ArtMemMap.dll" in missing.stderr
palette_guest = fixtures / f"probe-palette-{a.arch}.so"
palette = json.loads(run("original-art-palette-from-isolated-ELF", ["self-test", palette_guest]).stdout)
assert palette["passed"] and palette["appcontainer"] == 1 and palette["sid_verified_by_parent"]
assert palette["art_palette_connected"] and palette["palette_calls"] >= 60
assert palette["palette_priority_verified"] == 15 and palette["palette_thread_cleanups"] == 4
assert palette["palette_automatic_ends"] == 4 and palette["palette_begins"] == palette["palette_ends"] == 7
assert palette["palette_nanos"] > 0 and palette["palette_errors"] == 1 and palette["palette_cleanup_errors"] == 0
assert palette["resource_value"] == 1033 and palette["resource_workers"] == palette["threads_created"] == palette["threads_joined"] == 3
assert palette["resource_denied"] == 9 and palette["resource_failure_line"] == 0
assert palette["host_read"] == palette["peer_read"] == -5
assert palette["unlisted_handle_exposed"] == palette["secret_environment_exposed"] == 0
assert palette["profiles_removed"] and palette["workspace_removed"]
for absent in ("Client", "System"):
    directory = out / ("palette-missing-" + absent.lower())
    directory.mkdir()
    copied_engine = directory / "AndroDos.Engine.exe"
    shutil.copyfile(exe, copied_engine)
    present = "System" if absent == "Client" else "Client"
    name = f"AndroDos.ArtPalette.{present}.dll"
    shutil.copyfile(Path(exe).parent / name, directory / name)
    missing = run("missing-adjacent-palette-" + absent.lower(), ["self-test", palette_guest], False,
                  str(copied_engine), str(Path(exe).parent))
    assert f"Cannot stage palette component: AndroDos.ArtPalette.{absent}.dll" in missing.stderr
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
assert "Unsupported ELF relocation type" in relocation.stderr
bad = bytearray(original)
struct.pack_into("<Q", bad, dynamic, 1)  # DT_NEEDED; never silently ignored
dependency = malformed("unsafe-dependency-name", bad, True)
assert "dependency name" in dependency.stderr or "dynamic string" in dependency.stderr
bad = original.replace(b"androdos_guest_entry", b"androdos_guest_wrong")
entry = malformed("missing-probe-entry", bad, True)
assert "does not export" in entry.stderr
other = fixtures / f"probe-{'arm64' if a.arch == 'x64' else 'x64'}.so"
wrong_arch = run("wrong-cpu", ["self-test", other], False)
assert "architecture" in wrong_arch.stderr
run("guest-fault-contained", ["self-test", fixtures / f"probe-{a.arch}-fault.so"], False)
timeout = run("guest-timeout-contained", ["self-test", fixtures / f"probe-{a.arch}-hang.so"], False)
assert "timed out" in timeout.stderr
# Real three-module graph: constructors, PLT, GOT, ABS64+8, interposition,
# protected symbols and unresolved weak references must all agree on 297.
linked_dir = fixtures / a.arch
linked = json.loads(run("linked-libraries-and-constructors", ["self-test", linked_dir / "probe-linked.so"]).stdout)
assert linked["passed"] and linked["loaded_modules"] == 3
assert linked["link_value"] == 297 and linked["initializers"] == 4
assert linked["symbol_relocations"] >= 5 and linked["relro_pages"] >= 3
assert linked["host_read"] == linked["peer_read"] == -5
assert linked["unlisted_handle_exposed"] == linked["secret_environment_exposed"] == 0
assert linked["profiles_removed"] and linked["workspace_removed"]


def layout(data):
    ph = struct.unpack_from("<Q", data, 32)[0]
    segments = []
    tags = {}
    for i in range(struct.unpack_from("<H", data, 56)[0]):
        at = ph + i * 56
        kind = struct.unpack_from("<I", data, at)[0]
        off, addr = struct.unpack_from("<QQ", data, at + 8)
        size = struct.unpack_from("<Q", data, at + 32)[0]
        if kind == 1:
            segments.append((addr, off, size))
        if kind == 2:
            for o in range(off, off + size, 16):
                key, value = struct.unpack_from("<QQ", data, o)
                if key == 0:
                    break
                tags.setdefault(key, []).append((o, value))
    def file_offset(addr):
        for address, off, size in segments:
            if address <= addr < address + size:
                return off + addr - address
        raise AssertionError("Test mutation address is not file-backed")
    return tags, file_offset


def graph_case(label, mutate, message):
    directory = out / label
    directory.mkdir()
    for source in linked_dir.glob("*.so"):
        shutil.copyfile(source, directory / source.name)
    mutate(directory)
    result = run(label, ["self-test", directory / "probe-linked.so"], False)
    assert message in result.stderr, result.stderr
    return result


def change_file(directory, name, mutate):
    path = directory / name
    data = bytearray(path.read_bytes())
    mutate(data)
    path.write_bytes(data)


graph_case("missing-dependency", lambda d: (d / "libandrodos_seed.so").unlink(), "regular file")
graph_case("unresolved-strong-symbol", lambda d: change_file(d, "probe-linked.so",
    lambda b: b.__setitem__(slice(None), b.replace(b"androdos_chain", b"androdos_wrong"))), "Unresolved ELF symbol")


def require_weak(data):
    tags, offset = layout(data)
    strings = offset(tags[5][0][1])
    symbols = offset(tags[6][0][1])
    count = struct.unpack_from("<I", data, offset(tags[4][0][1]) + 4)[0]
    for index in range(count):
        at = symbols + index * 24
        name = struct.unpack_from("<I", data, at)[0] + strings
        if data[name:data.index(0, name)] == b"androdos_missing_weak":
            assert data[at + 4] >> 4 == 2
            data[at + 4] = 0x10 | (data[at + 4] & 15)
            return
    raise AssertionError("Weak test symbol missing")


graph_case("weak-symbol-made-strong", lambda d: change_file(d, "probe-linked.so", require_weak), "Unresolved ELF symbol")


def cycle(data):
    tags, _ = layout(data)
    struct.pack_into("<Q", data, tags[1][0][0] + 8, tags[14][0][1])


graph_case("cyclic-dependencies", lambda d: change_file(d, "libandrodos_math.so", cycle), "Cyclic ELF")


def unsafe_name(data):
    tags, offset = layout(data)
    string = offset(tags[5][0][1]) + tags[1][0][1]
    data[string] = ord('/')


graph_case("dependency-path-traversal", lambda d: change_file(d, "probe-linked.so", unsafe_name), "Unsafe ELF dependency name")


def wrong_machine(data):
    struct.pack_into("<H", data, 18, 183 if a.arch == "x64" else 62)
    # A no-relocation metadata mutation would be rejected at the graph's machine
    # check. This file has architecture-specific relocations, so the parser may
    # reject their type even earlier. Both paths must fail before execution.


graph_case("dependency-wrong-machine", lambda d: change_file(d, "libandrodos_seed.so", wrong_machine), "Unsupported ELF relocation type")


def bad_init(data):
    tags, _ = layout(data)
    struct.pack_into("<Q", data, tags[12][0][0] + 8, 1)


graph_case("initializer-in-data", lambda d: change_file(d, "libandrodos_seed.so", bad_init), "Initializer is outside executable")


def bad_array(data):
    tags, offset = layout(data)
    array_address = tags[25][0][1]
    rela = offset(tags[7][0][1])
    for at in range(rela, rela + tags[8][0][1], 24):
        target = struct.unpack_from("<Q", data, at)[0]
        if target == array_address:
            # RELATIVE pointer into readable, non-executable header bytes.
            struct.pack_into("<Q", data, at + 16, 1)
            return
    raise AssertionError("Initializer relocation missing")


graph_case("initializer-array-in-data", lambda d: change_file(d, "probe-linked.so", bad_array), "Initializer is outside executable")
def trap_initializer(directory):
    def mutate(data):
        tags, offset = layout(data)
        at = offset(tags[12][0][1])
        instruction = b"\x0f\x0b" if a.arch == "x64" else b"\x00\x00\x20\xd4"
        data[at:at + len(instruction)] = instruction
    change_file(directory, "libandrodos_seed.so", mutate)


def unresolved_before_initializer(directory):
    trap_initializer(directory)
    change_file(directory, "probe-linked.so",
        lambda b: b.__setitem__(slice(None), b.replace(b"androdos_chain", b"androdos_wrong")))


graph_case("resolve-all-before-any-initializer", unresolved_before_initializer, "Unresolved ELF symbol")


def validate_all_initializers(directory):
    trap_initializer(directory)
    change_file(directory, "probe-linked.so", bad_array)


graph_case("validate-all-before-any-initializer", validate_all_initializers, "Initializer is outside executable")
relro = run("relro-write-is-denied", ["self-test", linked_dir / "probe-relro-write.so"], False)
assert "child exit 3221225477" in relro.stderr, relro.stderr  # STATUS_ACCESS_VIOLATION
ctor = run("initializer-fault-contained", ["self-test", linked_dir / "probe-ctor-fault.so"], False)
assert "child exit" in ctor.stderr
tls = json.loads(run("native-tls-across-real-threads", ["self-test", linked_dir / "probe-tls.so"]).stdout)
assert tls["passed"] and tls["tls_modules"] == 2 and tls["tls_relocations"] > 0
assert tls["tls_workers"] == 3 and tls["tls_contexts"] == 4
assert tls["tls_isolation"] == tls["tls_cleaned"] == tls["tls_canary"] == 1
assert tls["tls_initial"] == 14042 and tls["tls_worker_initial"] == 11037
assert tls["tls_final"] == 1001410042 and tls["tls_worker_final"] == 1001110037
assert tls["tls_zero"] == 0 and tls["host_read"] == tls["peer_read"] == -5
assert tls["unlisted_handle_exposed"] == tls["secret_environment_exposed"] == 0
assert tls["profiles_removed"] and tls["workspace_removed"]
for suffix in ["bad-module", "bad-offset"]:
    failure = run("tls-" + suffix + "-fails-closed", ["self-test", linked_dir / f"probe-tls-{suffix}.so"], False)
    assert "child exit 3762377804" in failure.stderr, failure.stderr


def tls_case(label, mutate, message):
    directory = out / label; directory.mkdir()
    for name in ["probe-tls.so", "libandrodos_tls.so"]:
        shutil.copyfile(linked_dir / name, directory / name)
    change_file(directory, "probe-tls.so", mutate)
    result = run(label, ["self-test", directory / "probe-tls.so"], False)
    assert message in result.stderr, result.stderr


def tls_header(data):
    table = struct.unpack_from("<Q", data, 32)[0]
    for i in range(struct.unpack_from("<H", data, 56)[0]):
        at = table + i * 56
        if struct.unpack_from("<I", data, at)[0] == 7:
            return at
    raise AssertionError("TLS program header missing")


tls_case("tls-invalid-alignment", lambda b: struct.pack_into("<Q", b, tls_header(b) + 48, 3), "ELF TLS segment")
tls_case("tls-excessive-block", lambda b: struct.pack_into("<Q", b, tls_header(b) + 40, 262145), "ELF TLS segment")
tls_case("tls-unresolved-import", lambda b: b.__setitem__(slice(None), b.replace(b"androdos_tls_counter", b"androdos_tls_missing")), "Unresolved ELF symbol")


def tls_offset_outside(data):
    tags, offset = layout(data)
    at = offset(tags[7][0][1])
    for o in range(at, at + tags[8][0][1], 24):
        kind = struct.unpack_from("<Q", data, o + 8)[0] & 0xffffffff
        if kind in (17, 1031):
            struct.pack_into("<Q", data, o + 16, 262144)
            return
    raise AssertionError("TLS offset relocation missing")


tls_case("tls-relocation-outside-block", tls_offset_outside, "TLS relocation offset is outside")
resources = json.loads(run("guest-initiated-memory-threads-and-waits", ["self-test", linked_dir / "probe-resources.so"]).stdout)
assert resources["passed"] and resources["resource_failure_line"] == 0
assert resources["resource_value"] == 51114 and resources["resource_ctor"] == 17037
assert resources["resource_workers"] == resources["resource_tls"] == 3 and resources["resource_denied"] == 6
assert resources["resource_errors"] >= 20 and resources["resource_limits"] == 7
assert resources["threads_created"] == resources["threads_joined"] == 13 and resources["automatic_joins"] == 1
assert resources["peak_threads"] == 7 and resources["live_threads"] == 0
assert resources["automatic_unmaps"] == 2 and resources["live_maps"] == resources["live_bytes"] == 0
assert resources["maps_created"] == 20 and resources["explicit_unmaps"] == 18
assert resources["protect_calls"] == 5 and resources["waits"] > 0 and resources["wakes"] > 0
assert resources["host_read"] == resources["peer_read"] == -5
assert resources["sid_verified_by_parent"] and resources["profiles_removed"] and resources["workspace_removed"]
for label, filename in [("resource-readonly-write-is-denied", "probe-resource-readonly.so"),
                        ("resource-freed-write-is-denied", "probe-resource-freed.so")]:
    failure = run(label, ["self-test", linked_dir / filename], False)
    assert "child exit 3221225477" in failure.stderr, failure.stderr
hang = run("unjoined-guest-worker-timeout-contained", ["self-test", linked_dir / "probe-resource-hang.so"], False)
assert "timed out" in hang.stderr
aosp = json.loads(run("pinned-aosp-once-guard-and-abort", ["self-test", linked_dir / "probe-aosp.so"]).stdout)
assert aosp["passed"] and aosp["aosp_failure_line"] == 0
assert aosp["aosp_guard_runs"] == aosp["aosp_once_runs"] == aosp["aosp_abort_runs"] == 1
assert aosp["aosp_workers"] == aosp["aosp_tls"] == 8 and aosp["aosp_value"] == 616991
assert aosp["aosp_bridge_rejections"] == 31
assert aosp["threads_created"] == aosp["threads_joined"] == 8 and aosp["peak_threads"] == 3
assert aosp["maps_created"] == aosp["explicit_unmaps"] == 1
assert aosp["live_maps"] == aosp["live_bytes"] == aosp["live_threads"] == 0
assert aosp["waits"] > 0 and aosp["wakes"] > 0 and aosp["tls_cleaned"] == 1
assert aosp["host_read"] == aosp["peer_read"] == -5
assert aosp["sid_verified_by_parent"] and aosp["profiles_removed"] and aosp["workspace_removed"]
fault = run("aosp-initializer-fault-contained", ["self-test", linked_dir / "probe-aosp-fault.so"], False)
assert "child exit" in fault.stderr
hang = run("aosp-initializer-hang-contained", ["self-test", linked_dir / "probe-aosp-hang.so"], False)
assert "timed out" in hang.stderr
sync = json.loads(run("aosp-thread-keysition-and-deadlines", ["self-test", linked_dir / "probe-sync.so"]).stdout)
assert sync["passed"] and sync["sync_failure_line"] == 0
assert sync["sync_mutex_value"] == 3000 and sync["sync_cond_value"] == 308
assert sync["sync_timed_out"] == 6 and sync["sync_owner_checks"] == 5 and sync["sync_rejections"] == 16
assert sync["sync_workers"] == sync["sync_tls"] == 10
assert sync["threads_created"] == sync["threads_joined"] == 10 and sync["peak_threads"] == 3
assert 15000000 <= sync["sync_timeout_min_ns"] <= sync["sync_timeout_max_ns"] < 2500000000
assert sync["maps_created"] == sync["explicit_unmaps"] == 1
assert sync["live_maps"] == sync["live_bytes"] == sync["live_threads"] == 0
assert sync["tls_cleaned"] == 1 and sync["host_read"] == sync["peer_read"] == -5
assert sync["sid_verified_by_parent"] and sync["profiles_removed"] and sync["workspace_removed"]
failure = run("aosp-destroyed-mutex-is-fatal", ["self-test", linked_dir / "probe-sync-destroyed.so"], False)
assert "child exit" in failure.stderr
hang = run("aosp-held-mutex-timeout-contained", ["self-test", linked_dir / "probe-sync-hang.so"], False)
assert "timed out" in hang.stderr
thread = json.loads(run("aosp-pthread-keys-and-exit-destructors", ["self-test", linked_dir / "probe-thread.so"]).stdout)
assert thread["passed"] and thread["thread_failure_line"] == 0
assert thread["thread_workers"] == thread["thread_tls"] == 10 and thread["thread_value"] == 4376
assert thread["thread_rejections"] == 9 and thread["key_rejections"] == 7 and thread["key_capacity"] == 130
assert thread["key_destructors"] == thread["thread_cleanup_verified"] == 13 and thread["key_rounds"] == 4
assert thread["threads_created"] == thread["threads_joined"] == 10 and thread["peak_threads"] == 7
assert thread["maps_created"] == thread["explicit_unmaps"] == 13 and thread["automatic_unmaps"] == 0
assert thread["live_maps"] == thread["live_bytes"] == thread["live_threads"] == 0 and thread["tls_cleaned"] == 1
assert thread["host_read"] == thread["peer_read"] == -5
assert thread["sid_verified_by_parent"] and thread["profiles_removed"] and thread["workspace_removed"]
failure = run("aosp-key-destructor-fault-contained", ["self-test", linked_dir / "probe-thread-dtor-fault.so"], False)
assert "child exit 3221225501" in failure.stderr, failure.stderr
hang = run("aosp-key-destructor-timeout-contained", ["self-test", linked_dir / "probe-thread-dtor-hang.so"], False)
assert "timed out" in hang.stderr, hang.stderr
def thread_hook_case(label, mutate):
    directory = out / label
    directory.mkdir()
    for source in linked_dir.glob("*.so"):
        shutil.copyfile(source, directory / source.name)
    mutate(directory)
    failure = run(label, ["self-test", directory / "probe-thread.so"], False)
    assert "Invalid or duplicate thread finalizer" in failure.stderr, failure.stderr


def non_function_finalizer(data):
    tags, offset = layout(data)
    strings = offset(tags[5][0][1]); symbols = offset(tags[6][0][1])
    count = struct.unpack_from("<I", data, offset(tags[4][0][1]) + 4)[0]
    for index in range(count):
        at = symbols + index * 24
        name = strings + struct.unpack_from("<I", data, at)[0]
        if data[name:data.index(0, name)] == b"androdos_thread_fini":
            data[at + 4] = (data[at + 4] & 0xf0) | 1
            return
    raise AssertionError("Finalizer export missing")


thread_hook_case("non-function-thread-finalizer", lambda d: change_file(d, "libandrodos_aosp_sync.so", non_function_finalizer))
thread_hook_case("duplicate-thread-finalizer", lambda d: change_file(d, "probe-thread.so",
    lambda b: b.__setitem__(slice(None), b.replace(b"androdos_thread_probe", b"androdos_thread_fini\0"))))
run("controller-still-alive", ["doctor"])
summary = {"milestone": "aosp-thread-keys-and-art-palette", "architecture": a.arch, "passed": True,
           "cases": len(records), "proof": proof, "linked_proof": linked, "tls_proof": tls, "resource_proof": resources, "aosp_proof": aosp, "sync_proof": sync, "thread_proof": thread, "android_apk_supported": False, "art_connected": False,
           "palette_proof": palette, "low4g_proof": low4g, "original_art_memmap_proof": memmap, "original_art_dex_proof": dex,
           "limits": "Freestanding, same-architecture ELF64 test ABI plus original ART palette services. No full bionic runtime, Linux syscalls, JNI, ART VM or Android Activities yet."}
(out / "summary.json").write_text(json.dumps(summary, indent=2))
print(json.dumps(summary, indent=2))
