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
    # Genuine Android-target RELR, including multiple bitmap windows.
    relr = output / f"probe-relr-{arch}.so"
    relr_command = [str(root / "engine/fixtures/relr_guest.c") if x == str(root / "engine/fixtures/guest.c")
                    else str(relr) if x == str(path)
                    else "-Wl,--pack-dyn-relocs=relr" if x == "-Wl,--pack-dyn-relocs=none"
                    else x for x in command]
    subprocess.run(relr_command, check=True)
    relr_headers = subprocess.check_output(["readelf", "-W", "-h", "-l", "-d", "-r", str(relr)], text=True)
    relr.with_suffix(".readelf.txt").write_text(relr_headers)
    assert "(RELR)" in relr_headers and "(RELRSZ)" in relr_headers and "(RELRENT)" in relr_headers
    manifest.append({"architecture": arch, "file": relr.name, "sha256": hashlib.sha256(relr.read_bytes()).hexdigest(),
                     "compiler_command": relr_command, "purpose": "130 real relative pointers packed as standard ELF64 RELR"})
    for define, suffix in [("ANDRODOS_FAULT_PROBE", "fault"), ("ANDRODOS_HANG_PROBE", "hang")]:
        negative = output / f"probe-{arch}-{suffix}.so"
        altered = [str(negative) if x == str(path) else x for x in command] + ["-D" + define]
        subprocess.run(altered, check=True)
        manifest.append({"architecture": arch, "file": negative.name,
                         "sha256": hashlib.sha256(negative.read_bytes()).hexdigest(), "purpose": suffix + " negative control"})
    palette = output / f"probe-palette-{arch}.so"
    palette_command = [x for x in command if x != "-Wl,--no-undefined"]
    palette_command[palette_command.index(str(path))] = str(palette)
    palette_command += ["-DANDRODOS_PALETTE_PROBE", str(root / "engine/fixtures/palette_guest.c")]
    subprocess.run(palette_command, check=True)
    palette_headers = subprocess.check_output(["readelf", "-W", "-h", "-l", "-d", "-r", "-s", str(palette)], text=True)
    palette.with_suffix(".readelf.txt").write_text(palette_headers)
    assert "androdos_art_palette" in palette_headers and "androdos_thread_create" in palette_headers
    manifest.append({"architecture": arch, "file": palette.name, "sha256": hashlib.sha256(palette.read_bytes()).hexdigest(),
                     "compiler_command": palette_command, "purpose": "real ART palette calls from Android ELF inside AppContainer"})
    low4g = output / f"probe-low4g-{arch}.so"
    low4g_command = [x for x in command if x != "-Wl,--no-undefined"]
    low4g_command[low4g_command.index(str(path))] = str(low4g)
    low4g_command += ["-DANDRODOS_LOW4G_PROBE", str(root / "engine/fixtures/low4g_guest.c")]
    subprocess.run(low4g_command, check=True)
    low4g_headers = subprocess.check_output(["readelf", "-W", "-h", "-l", "-d", "-r", "-s", str(low4g)], text=True)
    low4g.with_suffix(".readelf.txt").write_text(low4g_headers)
    assert "androdos_memory_map_low4g" in low4g_headers and "androdos_thread_create" in low4g_headers
    manifest.append({"architecture": arch, "file": low4g.name, "sha256": hashlib.sha256(low4g.read_bytes()).hexdigest(),
                     "compiler_command": low4g_command, "purpose": "bounded low-4GiB allocations from concurrent isolated Android ELF workers"})
    for define, suffix in [("ANDRODOS_LOW4G_READONLY", "readonly"), ("ANDRODOS_LOW4G_FREED", "freed")]:
        negative = output / f"probe-low4g-{arch}-{suffix}.so"
        invocation = [str(negative) if x == str(low4g) else x for x in low4g_command] + ["-D" + define]
        subprocess.run(invocation, check=True)
        manifest.append({"architecture": arch, "file": negative.name, "sha256": hashlib.sha256(negative.read_bytes()).hexdigest(),
                         "compiler_command": invocation, "purpose": f"low4g {suffix} write must produce a contained access violation"})
    if arch == "x64":
        dex = output / f"probe-art-dex-{arch}.so"
        invocation = [x for x in command if x != "-Wl,--no-undefined"]
        invocation[invocation.index(str(path))] = str(dex)
        invocation += ["-DANDRODOS_ART_DEX_PROBE", str(root / "engine/fixtures/art_dex_guest.c")]
        subprocess.run(invocation, check=True)
        manifest.append({"architecture": arch, "file": dex.name, "sha256": hashlib.sha256(dex.read_bytes()).hexdigest(),
                         "compiler_command": invocation, "purpose": "original native ART DEX verifier from Android ELF in AppContainer; no Java execution"})
        for suffix, define in [("", None), ("-readonly", "ANDRODOS_ART_MEMMAP_READONLY"), ("-freed", "ANDRODOS_ART_MEMMAP_FREED")]:
            memmap = output / f"probe-art-memmap-{arch}{suffix}.so"
            invocation = [x for x in command if x != "-Wl,--no-undefined"]
            invocation[invocation.index(str(path))] = str(memmap)
            invocation += ["-DANDRODOS_ART_MEMMAP_PROBE", str(root / "engine/fixtures/art_memmap_guest.c")]
            if define:
                invocation += ["-D" + define]
            subprocess.run(invocation, check=True)
            manifest.append({"architecture": arch, "file": memmap.name,
                             "sha256": hashlib.sha256(memmap.read_bytes()).hexdigest(),
                             "compiler_command": invocation, "purpose": "original native ART MemMap from Android ELF in AppContainer"})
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
    # Native ELF TLS (API 35): x64 General Dynamic and ARM64 TLSDESC.
    tls_common = [x for x in common if x != "-Wl,--no-undefined"]
    tls_common[tls_common.index(f"--target={target}")] = f"--target={'x86_64' if arch == 'x64' else 'aarch64'}-linux-android35"
    tls_common += ["-fno-emulated-tls", "-ftls-model=global-dynamic"]
    def build_tls(name, sources, extra):
        destination = linked / name
        invocation = tls_common + [str(root / "engine/fixtures" / s) for s in sources] + ["-o", str(destination)] + extra
        subprocess.run(invocation, check=True)
        report = subprocess.check_output(["readelf", "-W", "-h", "-l", "-d", "-r", "-s", str(destination)], text=True)
        destination.with_suffix(".readelf.txt").write_text(report)
        assert "TLS" in report and "__emutls" not in report
        manifest.append({"architecture": arch, "file": str(destination.relative_to(output)),
                         "sha256": hashlib.sha256(destination.read_bytes()).hexdigest(), "compiler_command": invocation,
                         "purpose": "native ELF TLS, real compiler-generated access; no bionic runtime yet"})
        return report
    build_tls("libandrodos_tls.so", ["tls_library.c"], ["-Wl,-soname,libandrodos_tls.so"])
    sources = ["guest.c", "tls_guest.c"] + (["tls_canary_arm64.S"] if arch == "arm64" else [])
    for name, define in [("probe-tls.so", None), ("probe-tls-bad-module.so", "ANDRODOS_TLS_BAD_MODULE"),
                         ("probe-tls-bad-offset.so", "ANDRODOS_TLS_BAD_OFFSET")]:
        extra = ["-DANDRODOS_TLS_PROBE", "-L" + str(linked), "-landrodos_tls"]
        if define: extra += ["-D" + define]
        report = build_tls(name, sources, extra)
        assert ("DTPMOD64" in report and "DTPOFF64" in report) if arch == "x64" else "TLSDESC" in report
    for name, define in [("probe-resources.so", None), ("probe-resource-readonly.so", "ANDRODOS_RESOURCE_READONLY_WRITE"),
                         ("probe-resource-freed.so", "ANDRODOS_RESOURCE_FREED_WRITE"), ("probe-resource-hang.so", "ANDRODOS_RESOURCE_HANG")]:
        extra = ["-DANDRODOS_RESOURCE_PROBE", "-L" + str(linked), "-landrodos_tls"]
        if define: extra += ["-D" + define]
        report = build_tls(name, ["guest.c", "resource_guest.c"], extra)
        assert "androdos_thread_create" in report and "androdos_memory_map" in report
(output / "manifest.json").write_text(json.dumps(manifest, indent=2))
