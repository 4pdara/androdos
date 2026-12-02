# Original ART host VM bring-up

`scripts/art-vm-build.py` builds the original ART runtime, its real compiler
closure, and original JNI/ICU native libraries. Its acceptance probe creates ART
through `JNI_CreateJavaVM` and executes the trusted DEX fixture with `-Xint` and
JIT disabled. The target is Linux x64. Android Activities, arbitrary APKs,
Windows isolation and AppContainer execution are outside this probe's scope.

Prepare the source snapshots with `art-source-snapshot.py` and
`art-vm-sources.py`, a **production** foundation with `art-link-foundation.py`, the
seven Java libraries with `art-vm-java.py`, and the officially signed Java
fixture with `art-dex-fixtures.py`. Use the corresponding script's help
for its input arguments. Source snapshot manifests must match
`manifest-lock.json`; the driver verifies every listed file and works on its
own copies. All host patches must match both their original and final hashes.

Example (substitute local verified inputs and selected Clang 19/Rust tools):

```sh
python3 scripts/art-vm-build.py \
  --output /tmp/art-vm-fresh \
  --snapshot /path/to/art-vm-snapshot \
  --extra-snapshot /path/to/art-vm-extra-snapshot \
  --foundation /path/to/production-foundation \
  --java-build /path/to/java-build \
  --fixtures /path/to/art-java-fixtures \
  --cc /path/to/clang-19 --cxx /path/to/clang++-19 \
  --rustc /path/to/rustc --jobs 2
```

The Java report selects and records the Java compiler and pinned D8 used for
the additional `ManagedWorker` test class. It compiles against the source-built
Android system image. Compile dependencies are never packaged into that test
jar. The original signed APK remains unchanged; the auxiliary jar contains
only the managed worker and its DEX. The seven bootclasspath jars retain the
order recorded by the Java builder.

Acceptance requires the actual freshly built `libart.so` origin, answer 42,
four dynamic additions, an interpreted array hash, a real Java exception,
managed thread execution with its computed result, 64 MiB of garbage
allocations, a GC request, and successful `DestroyJavaVM`. Three abstract-class
allocation calls (AllocObject, NewObjectV and NewObjectA) must return null with
InstantiationException under CheckJNI. Every runtime and foundation DSO must
pass the frozen ELF verifier: non-executable RW stack, RELRO, immediate binding,
no text relocations and no writable-executable LOAD segment. After that, both a
missing app classpath and a corrupt DEX must reach the probe's exact exit 2
(`FindClass` fails after creating the real VM). Arbitrary nonzero exits,
crashes and timeouts fail acceptance.

`report.json` defaults to failure and records every command, exit, bounded
stdout/stderr log and hash, source profiles, input reports, compiler identities,
patches, library hashes, original ICU data, Java inputs, and probe results.
`vm_created` and `java_executed` become true only after all acceptance gates.
`--verify-inputs-only` checks the inputs without compiling or making execution
claims. The input reports are evidence from trusted local builders, not a
signature scheme for accepting untrusted third-party directories.

Selected official ART security backports are recorded in `security-backports.json`
with exact original/patched source hashes. The JNI regression runs in the actual
VM; the app-image permission backport is source/hash/compile verified only.
Runtime app-image generation is not exercised and this is not a comprehensive
Android security patch level claim. A separate downloaded-artifact audit can
verify the published archive, raw logs and binaries and replay the same trusted
fixture without rebuilding; see `scripts/art-artifact-audit.py` and its workflow.
