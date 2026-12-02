# Original ART palette services from the isolated ELF engine

The Windows engine now has a bounded path from Android-target ELF to the
unchanged AOSP palette client, then to the real Windows service provider.
The guest calls `androdos_art_palette(operation, argument)` through the same
typed resource adapters used by the existing memory/thread test ABI. x64 uses
an explicit System V-to-Windows assembly adapter; ARM64 uses the existing
integer-only calling subset.

This is a finite AndroDos test ABI, not the Android palette ABI, JNI or an ART
VM. It does not extend the native-only APK launcher's allowlist.

## Boundary and ownership

- The interface accepts only operation/value integers. It accepts no guest
  pointers, paths, native symbol names, handles or OS thread IDs. Priority
  operations apply only to the calling thread. Trace labels are fixed numbers
  1–64. Invalid operations and values fail explicitly.
- The engine and ELF support library retain their static CRT. The new
  `AndroDos.ArtPalette.Client.dll` contains the original client and translates
  status/errno inside its shared-CRT boundary. It calls the unchanged Windows
  provider in `AndroDos.ArtPalette.System.dll`; no CRT objects cross into the
  engine. Only a fixed C interface and a fixed-size statistics struct cross.
- The controller detects the bridge import, snapshots both trusted adjacent
  DLLs without write sharing and stages them read-only with the existing
  per-AppContainer SID ACLs. It does not load the native components itself.
  The child loads full adjacent paths with restricted dependency search.
  Missing package components fail without a CWD/PATH or unrestricted fallback.
- Native components are trusted package inputs, just like the engine binary.
  This is not a verifier for arbitrary third-party Windows DLLs.
- Each guest RuntimeBinding has per-thread palette context. Worker cleanup
  occurs after guest finalizers and before publishing done. It closes leftover
  spans and restores the original kernel priority, independently verifies that
  restoration, then permits join. Main-thread close follows the same rule.
  Cleanup failure terminates the child rather than producing successful proof.

The original four AOSP source/header blobs and hash checks are unchanged.
Tracing remains a local QPC timing recorder. Unsupported JNI reporting remains
NOT_SUPPORTED; the bridge verifies the untouched output and returns ENOSYS.

## Real acceptance fixture

`scripts/build-engine-fixtures.py` builds x64 and ARM64 Android ELF guests with
real unresolved bridge/thread imports. `engine-smoke.py` runs each matching
guest through the engine's actual AppContainer path. The fixture:

1. Requests all ten Java priority levels and checks the canonical results. The
   bridge independently checks the actual Windows priority after each set.
2. Holds three guest-created workers concurrently. Each observes its own trace
   depth, lowers its own actual priority and opens two spans. The main thread
   retains its original priority and independent span stack.
3. Joins the workers after they deliberately leave one span and lowered priority.
   Main also returns with an open span and changed priority. The host must show
   four verified cleanups, four automatic span ends, seven begins/ends, fifteen
   actual kernel priority verifications, positive elapsed time and no cleanup
   error. Statistics come from the native provider, not a guest-written report.
4. Retains the existing private-file success, host/peer access denial,
   parent-verified SID, inherited-handle/environment rejection, resource cleanup
   and profile/workspace removal checks.
5. Rejects nine invalid/unsupported requests and rejects missing client/provider
   packages even when a complete package is present in the working directory.

The new DLL-boundary host test independently checks real priority restoration,
span unwinding and idempotent cleanup. The full native-engine workflow runs the
ELF fixtures on Windows 2022/2025 x64 and Windows 11 ARM64, retaining JSON proof
and exact engine/DLL outputs. Its Linux parser checks retain ASan/UBSan. Consult
the workflow for completed results on the tested commit.

## Remaining work

This connects actual ART platform services to the restricted execution path.
It does not build or initialize libart on Windows and does not load DEX/Java.
Full bionic/TLS, runtime memory maps, stack/signal handling, JNI native library
closure and Android Framework/Activity bootstrap remain separate requirements.
Engine `doctor` keeps `art`, `jni` and general APK support false.
