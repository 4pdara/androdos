# AndroDos architecture

> **Note (6 December 2026):** this document describes an earlier stage and is kept as a record. Since then, the original ART and Framework run on Windows inside an AppContainer, including the Activity lifecycle, window and input, persistence, network, an NDK library and the Markor app. Current state: [README](../README.en.md).

## Independent engine direction

The user has selected an independent engine based on AOSP ART/framework and
our own Windows compatibility implementation. The initial C++20 native
foundation is in [engine](../engine), with its selected design and milestone
boundaries in [ENGINE-DESIGN.md](ENGINE-DESIGN.md). It implements a bounded
ELF probe loader and AppContainer process boundary, now extended with a
32-module dependency graph, bounded symbol resolution, eager RELA/PLT
binding, validated dependency-first initializers, GNU_RELRO and dynamic ELF
TLS across explicitly attached Windows threads. The resource ABI now supports
guest-created workers, managed memory/protection and address wait/wake, with
teardown before ELF unload. It is not a Linux or pthread ABI. Five pinned bionic implementation files now compile
unchanged into a selected once/guard/mutex/condition/key library. Checked wrappers
expose private non-PI synchronization and absolute realtime/monotonic deadlines.
Owner/errno TLS and clock translation are explicit limited port interfaces.
A default-joinable pthread create/join port uses Windows workers; original AOSP
key destructors run before TLS detach and before join completes. Full bionic and ART are not built. See
[the linker evidence](ENGINE-LINKER-VALIDATION.md),
[TLS evidence](ENGINE-TLS-VALIDATION.md), [resource evidence](ENGINE-RESOURCES-VALIDATION.md), [synchronization evidence](ENGINE-THREADS-VALIDATION.md) and [pinned AOSP review](AOSP-BRINGUP.md). ART and APK execution
are not connected yet. The existing 0.1 manager described below remains a
separate external-engine path and does not gain isolation from these tests.

## ART build experiments

[Measured ART compilation](ART-BRINGUP-STATUS.md) now uses the pinned production
source tree, real dependencies and original layout/aconfig generators. Twelve
selected units compile for Linux host; eleven compile for Android ELF x64,
with runtime.cc blocked on generated APEX metadata. Unadapted Native Windows
profiles remain blocked on POSIX/platform interfaces. This is not a complete
libart link, Java bootstrap or an APK run, and it does not change the ELF engine
architecture. The earlier native engine sources remain unchanged.

## Components

`AndroDos.Desktop` is a native WPF .NET 10 Windows application. It presents, in Hebrew (right to left), English or French, the library, runtime setup, diagnostics and local operation status. No Electron or browser server is required for the manager itself. The compatibility engine can use its own web components.

`AndroDos.Core` owns the catalog, content-addressed APK snapshots, signature admission and update rules, command construction and per-app problem reports. APK admission uses AndroDos's own verifier (`ApkVerifier`: APK Signature Scheme v3/v2 signatures, signed algorithm list, certificate key match and chunked content digests; JAR-only v1 signing is refused) and reads the identity from the binary manifest by resource ID (`BinaryXml`). `AndroDos.Cli` exposes those same operations to the Windows test harness. No third-party NuGet packages are required by the current source.

The external Win.apk adapter was removed on 5 December 2026, and the last external-engine adapter on 7 December 2026 at the owner's request. The manager now runs apps with the independent engine's product mode `run-app`, from an engine bundle folder the user selects: `AndroDos.Engine.exe`, `runtime\`, `framework.jar` and `framework.jar.sha256` (`EngineBundle` in `Processes.cs`). Packaging that bundle with the installer is release work (M6).

## Import transaction

The manager takes a bounded snapshot of the selected single APK before asking the engine anything. It rejects malformed ZIP entry paths, duplicate names, oversized archives and missing manifests. It does not extract the APK. It runs AndroDos's own APK verifier and requires a valid v3 or v2 signature, a valid package ID and signer digest; the engine must be configured before any file work.

An update must retain the same signer set and cannot lower versionCode. Key rotation is intentionally rejected until a lineage-aware policy has its own adversarial tests. Current policy is per package and selected engine. The engine has no installation step (`run-app` stages the verified APK for each run), so the catalog commits after verification. Snapshot and catalog writes are atomic. Catalog mutations are serialized across GUI and CLI processes using an exclusive file handle.

Stored APKs are checked against their SHA-256 immediately before requesting launch. This detects accidental edits and straightforward stored-file tampering. It is not protection from a malicious same-user process that can change both files and catalog or race a check. The configured engine bundle is trusted by the user; on each run the engine itself refuses a `framework.jar` that does not match the bundle's SHA-256.

The launched command uses `ProcessStartInfo.ArgumentList`, shell execution disabled and UTF-8 output. Common token, password and secret environment variables are filtered. This reduces incidental credential inheritance; it is not a complete secret boundary. Engine logs are local, bounded and can contain app-provided content. No app logs are included in the user-triggered diagnostic JSON export.

The launch is `AndroDos.Engine.exe run-app RUNTIME APK FRAMEWORK SHA256 DATA_ROOT APP_ID [--internet]`: each app runs in its own persistent AppContainer profile over `DATA_ROOT\APP_ID\first`. The manager passes the `data` folder of its profile and the library ID, and `--internet` only when the verified manifest requests `android.permission.INTERNET`. A launch request and CLI exit are not functional-success verdicts; the engine's JSON proof (stdout) and run log (stderr) are kept per launch in the manager's logs and included in the app's problem report.

## Security milestone before sensitive data

The next substantial milestone is a real Windows process boundary: launch the full engine under a restricted identity/AppContainer, prove denial of the host-file and peer-file canaries from the lab, then introduce narrowly scoped brokers for user-selected files, network, clipboard and devices. Running only a tiny AppContainer helper does not meet this requirement. Services and detached children must stay inside the intended boundary too.

Do not show an "isolated" badge or promise bank/WhatsApp safety before the full engine passes those tests. A second important milestone is a versioned functional app matrix, including network, storage, real browsers, native child processes, updates and crash recovery. Prior research remains evidence about the exact engines and versions it tested, not a certification of this new manager.

## Delivery stages

1. Current: installable manager, verified APK intake, explicit external engines, real Windows smoke evidence.
2. Independent native foundation: our ELF loader, per-process AppContainer, file-access controls, identity verification, bounded jobs and negative guest tests.
3. Android core: extend the loader/ABI against pinned bionic and ART builds, then run Java and the APK framework lifecycle inside the same boundary.
4. Usability: app display labels/icons from bounded resource parsing, full managed uninstall with explicit data retention choices, recovery, signed distribution and accessibility tests.
5. Product evaluation: compatibility measurements on physical Windows 11 hardware and diverse GPU/CPU configurations, broader app workflows and reproducible regression thresholds.

The 0.1 release remains an external-engine manager. The new native foundation is an independently implemented development milestone; it is not yet an Android APK runtime. Its test ABI is not an Android syscall/JNI implementation.
