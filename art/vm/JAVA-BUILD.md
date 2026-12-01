# Source-built boot classpath for the ART bootstrap

`scripts/art-vm-java.py` builds the original Android 16 r1 implementations of
`core-oj`, `core-libart`, `okhttp`, `bouncycastle`, `apache-xml`, `core-icu4j`, and
`conscrypt`, in that boot-classpath order. It does not create a VM, execute Java,
or provide the Android application framework.

```sh
python3 scripts/art-vm-java.py \
  --output /tmp/androdos-java-build \
  --jdk-bin /path/to/jdk-21/bin \
  --java /path/to/jdk-21/bin/java \
  --cxx /usr/bin/g++ \
  --archive-cache /tmp/androdos-java-archives \
  --tool-cache /tmp/androdos-java-tools
```

The output directory must not exist. A failed build retains a `blocked` report;
successful compilation changes the report to `passed`, with `vm_created` and
`java_executed` still false. Every native/Java tool invocation is bounded and its
command, exit code, and log hash are recorded. Compiler binaries, versions,
source files, generated inputs, DEX files, resources, and final jars are recorded
or derivable from the report and response files. Cache contents are verified
before use. Cached source archives are accepted by canonical member-tree hash,
using the same representation as `art-source-snapshot.py`; gzip metadata may
change without changing source contents. Individual tools/API jars require exact
byte size and SHA-256.

Source filegroups are resolved from the locked Blueprint files and checked
against the expected path-set hashes in `java-source-profile.json`. No Java
implementation sources are modified. The original Conscrypt constants generator
is compiled against the pinned BoringSSL headers and executed to generate
`NativeConstants.java`; constants are not reconstructed by hand.

Three locked API/implementation jars are used only to bootstrap compilation.
The initial `core-all` compilation uses `--system=none`. The original Soong
`jars-to-module-info-java.sh`, JDK `jmod`, and `jlink` then construct a compilation
image containing Android's `java.base`, rather than using desktop JDK core
classes. Each final library is separately compiled with `-implicit:none`, using
only its own declared implementation sources and original generated files.
Only those final class files enter D8. No bootstrap/API jar, class file, or
compilation image enters the seven runtime jars. Duplicate DEX class definitions
across jars and missing fundamental core classes reject the build.

The original aconfig tool runs in **production code-generation mode with
all-disabled, read-only default inputs**. This is an explicit bootstrap
configuration, not Android release flag values. Test mode emits throwing Java
accessors, while force-read-only mode removes disabled exported accessors;
neither is suitable for compiling this unchanged source set. The corresponding
ART C++ flag implementation is emitted under `generated/art/cpp` from the same
cache for native runtime builds.

This is an explicit host build reconstruction, not a complete Soong build.
It uses Java 21 for every implementation, omits compatibility annotation
processors, API lint, hiddenapi encoding, and release metadata, and uses D8
without Soong's R8 shrinking. The complete differences are recorded in the
source profile. The original core-oj source list contains upstream compiler-only
lambda factory definitions; language lambdas are desugared by D8 and javac
generates inline string concatenation. Java 21 record callsites may remain and
use the original `java.lang.runtime.ObjectMethods` implementation.

A real `JNI_CreateJavaVM` test additionally needs the complete original ART
runtime, its system contracts, `libicu_jni`, `libjavacore`, `libopenjdk`, their
native dependencies, and ICU/timezone data. A possible initial invocation uses
an explicit `-Xbootclasspath`, `-Xint`, `-Xusejit:false`,
`-Xnoimage-dex2oat`, and a separate application DEX classpath. Compilation of
these jars alone must never be reported as successful VM initialization or DEX
execution.
