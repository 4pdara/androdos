# Windows x64 application qualification

> **Note (6 December 2026):** Markor 2026.10.0 from the table below has since been run by AndroDos and passes M2 on Windows 2022/2025 (runs 47676078972 and 47697993980, [evidence](validation/windows-markor-m2-requalified-2026-12-06.json)). Its APK is pinned in `art/framework/app-probes.lock.json`. No NewPipe or Nextcloud run is recorded. The owner's app priorities (banks, WhatsApp, Waze, Chrome; games last) are in [CODEX-HANDOFF.md](CODEX-HANDOFF.md). The rest of this document describes 3 December. Current state: [README](../README.en.md).

The product target is broad Android compatibility. A finite test matrix can
establish specific behaviors on specific builds; it cannot establish that every
APK works. The original signed Java fixture passed Windows qualification in
[47115983654](https://github.com/4pdara/androdos/actions/runs/47115983654).
Ordinary Activity/UI applications have not yet passed.

## Initial representative inputs

These are public upstream release assets inspected on 3 December 2026, pinned
in `docs/validation/compatibility-inputs.json`. They have **not** been installed
or executed by AndroDos, and this inspection has not authenticated their APK
signatures. Downloaded files are local research inputs, not release bundles.

| App | Version | Intended behavior | Packaged native ABI inspection |
| --- | --- | --- | --- |
| [Markor](https://github.com/gsantner/markor/releases/tag/v2026.10.0) | 2026.10.0 / 164 | Hebrew text/input, edit, save, reopen after process restart, document permissions | No native libraries under `lib/` |
| [NewPipe](https://github.com/TeamNewPipe/NewPipe/releases/tag/v0.29.3) | 0.29.3 | HTTPS, navigation, media decoding and playback | x86_64 variants for every packaged library name |
| [Nextcloud](https://github.com/nextcloud/android/releases/tag/35.1.0) | 35.1.0 generic | Account flow, HTTPS, file transfer, local persistence | x86_64 variants for every packaged library name |

The matrix also needs a signed Kotlin fixture, an ARM-only native APK, explicit
permission denial/revocation, app-to-app isolation, rotation/resize and repeated
launch/shutdown under memory pressure. Account tests need a controlled test
server/account. No private account or credential has been assumed.

All three inspected archives contain resource names differing only in case.
They must remain case-sensitive inside the APK; extracting all resources into
an ordinary Windows directory would lose information. The inspector reports
these pairs without extracting files. Runtime APK/resource access and any
native-library extraction must preserve Android naming and isolation.

## ARM-only native code on x64

`scripts/apk-abi-audit.py APK --output report.json` inspects ELF identification
and ABI directories with bounded ZIP reads. It reports incomplete x86_64
library-name coverage and ARM libraries without x86_64 variants. It never
claims execution, signature authenticity or application support. A missing
variant can be optional; a present variant still needs compatible dependencies,
JNI, TLS and OS services. Native payloads can also be loaded outside `lib/`.

There is currently **no ARM-to-x64 instruction translator** in the engine.
Executing ARM-only code on an x64 CPU therefore needs a translation solution
integrated with the engine's ABI, syscall, TLS, JNI and exception handling.
Porting the host engine to Windows ARM64 does not solve this x64 requirement.

## Google qualification

Required scenarios include account sign-in/sign-out and persistence, push
delivery with lifecycle/background transitions, Maps, authorized Play
installation/update and application-specific Play Integrity requirements.
None is currently implemented or qualified. The generic Nextcloud candidate
does not stand in for its Google Play flavor or prove Google services.

An authorized integration/distribution route for proprietary Google components
has not been established. Do not bundle them, impersonate a certified device
or report a fabricated Integrity result. Record the supported integration and
its actual behavior before making any Google compatibility claim. Framework,
UI, storage, networking and installer work can continue independently.
