"""Build our freestanding Android-target ELF probes; no external engine."""
from pathlib import Path
import hashlib
import json
import subprocess

root = Path(__file__).resolve().parents[1]
output = root / "artifacts/engine-fixtures"
output.mkdir(parents=True, exist_ok=True)
manifest = []
for arch, target in [("x64", "x86_64-linux-android23"), ("arm64", "aarch64-linux-android23")]:
    path = output / f"probe-{arch}.so"
    command = ["clang-18", f"--target={target}", "-O2", "-ffreestanding", "-fno-builtin",
               "-fno-stack-protector", "-fPIC", "-nostdlib", "-shared", "-fuse-ld=lld",
               "-Wl,--no-undefined", "-Wl,--hash-style=sysv", "-Wl,--pack-dyn-relocs=none", "-Wl,-z,max-page-size=4096",
               "-I", str(root / "engine/include"), str(root / "engine/fixtures/guest.c"), "-o", str(path)]
    if arch == "arm64":
        command += ["-ffixed-x18", "-mno-outline-atomics"]
    else:
        command += ["-mno-red-zone"]
    subprocess.run(command, check=True)
    headers = subprocess.check_output(["readelf", "-W", "-h", "-l", "-d", "-r", str(path)], text=True)
    (output / f"probe-{arch}.readelf.txt").write_text(headers)
    assert "RELATIVE" in headers, "Fixture must exercise real ELF relocation"
    manifest.append({"architecture": arch, "file": path.name, "sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
                     "compiler_command": command, "purpose": "freestanding probe ABI; not an APK or ART"})
    for define, suffix in [("ANDRODOS_FAULT_PROBE", "fault"), ("ANDRODOS_HANG_PROBE", "hang")]:
        negative = output / f"probe-{arch}-{suffix}.so"
        altered = [str(negative) if x == str(path) else x for x in command] + ["-D" + define]
        subprocess.run(altered, check=True)
        manifest.append({"architecture": arch, "file": negative.name,
                         "sha256": hashlib.sha256(negative.read_bytes()).hexdigest(), "purpose": suffix + " negative control"})
    linked = output / arch
    linked.mkdir(exist_ok=True)
    # Build a real root -> math -> seed dependency graph for the Android ABI.
    common = command[:command.index(str(root / "engine/fixtures/guest.c"))]
    common += ["-fsemantic-interposition", "-fno-inline", "-Wl,-z,now", "-Wl,-z,relro"]
    common += ["-ffixed-x18", "-mno-outline-atomics"] if arch == "arm64" else ["-mno-red-zone"]
    def build(source, name, extra):
        destination = linked / name
        invocation = common + [str(root / "engine/fixtures" / source), "-o", str(destination)] + extra
        subprocess.run(invocation, check=True)
        report = subprocess.check_output(["readelf", "-W", "-h", "-l", "-d", "-r", "-s", str(destination)], text=True)
        destination.with_suffix(".readelf.txt").write_text(report)
        manifest.append({"architecture": arch, "file": str(destination.relative_to(output)),
                         "sha256": hashlib.sha256(destination.read_bytes()).hexdigest(),
                         "compiler_command": invocation, "purpose": "independent ELF dependency linker test"})
        return report
    seed_report = build("seed.c", "libandrodos_seed.so", ["-Wl,-soname,libandrodos_seed.so", "-Wl,-init,androdos_seed_init"])
    assert "INIT_ARRAY" in seed_report and "RELATIVE" in seed_report, "Seed constructor must survive optimization"
    build("math.c", "libandrodos_math.so", ["-Wl,-soname,libandrodos_math.so", "-L" + str(linked), "-landrodos_seed"])
    for name, define in [("probe-linked.so", None), ("probe-relro-write.so", "ANDRODOS_RELRO_WRITE_PROBE"),
                         ("probe-ctor-fault.so", "ANDRODOS_CTOR_FAULT_PROBE")]:
        extra = ["-DANDRODOS_LINKED_PROBE", "-L" + str(linked), "-landrodos_math"]
        if define: extra += ["-D" + define]
        report = build("guest.c", name, extra)
        assert "NEEDED" in report and "INIT_ARRAY" in report and "JUMP_SLOT" in report and "GLOB_DAT" in report
(output / "manifest.json").write_text(json.dumps(manifest, indent=2))
