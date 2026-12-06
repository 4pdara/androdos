# Windows-hosted libcore bootstrap

This source profile links original AOSP ART and the seven original boot jars;
it does not invoke an external Android engine or a host Java VM. Native libraries
are PE images, including the libraries named `lib*.so` expected by ART.

[Windows qualification](../../../docs/ART-JAVA-WINDOWS-VALIDATION.md) passed on Windows 2022/2025 x64 on 3 December 2026.

The acceptance gate is actual Java methods from the officially signed fixture
APK inside the independent engine's AppContainer on Windows x64. Compilation,
linking, ICU initialization and boot-class initialization are earlier stages.

`os_bootstrap.cpp` implements Unicode environment access, Windows version/name,
thread ID, processor/page-size queries, read-only file metadata and access checks.
`file_system.cpp` registers the read-only path operations needed by the loader.
Windows ACLs and the AppContainer token remain authoritative. Java paths use
forward slashes on the worker's current volume; drive-qualified and UNC input
paths are outside this bootstrap profile. Native file operations use UTF-16.
Metadata projects file/directory permissions into POSIX mode bits, while actual
access checks open the object with the requested Windows access rights. UID/GID
fields have the unsupported sentinel `-1`; there is no emulated Android identity.
General file streams, mutation and networking remain unregistered.
(Note, 6 December 2026: this describes the bootstrap profile. Owned files
were added later ([OWNED-FILES.md](OWNED-FILES.md), `owned_files.cpp`), and
sockets in `owned_sockets.cpp`, qualified with HTTPS in run 47689106264,
`docs/validation/windows-network-https-2026-12-06.json`.)

The builder evaluates all 568 constants selected by the original
`android_system_OsConstants.cpp` in the Linux x64 hosted libcore profile. This
retains the same compatibility vocabulary as the Linux reference runtime;
these values are not passed to Windows as syscall numbers. Supported Windows
services translate the corresponding values explicitly. The generated source,
table and hashes are retained for review. Publishing constants does not implement
the corresponding OS operations. The VM acceptance checks every initialized
constant, the actual processor count and a real Unicode-staged boot file through
Java before it tests APK methods.

The engine maps the packaged, original ICU common data with read-only Unicode
Win32 APIs before VM startup, and retains the mapping through VM shutdown.
It uses the original ICU `udata_setCommonData_76` and `u_init_76` APIs. The ANSI
filename/CRT-environment fallback cannot reliably locate data in the worker's
Unicode staging directory.

AppContainer denies volume-wide free-space and DOS mount-name queries in this
profile. File geometry comes from `FileStorageInfo` on the admitted handle;
canonicalization compares NT/volume-relative paths against the worker volume.
Inherited stream writes support byte arrays and direct byte buffers with checked
ranges and bounded writes. Java stdout and stderr use separate inherited handles
to the bounded diagnostic drain. The binary child report has its own explicit
pipe handle, so application output cannot be confused with report bytes. The
Java fixture checks both PrintStreams through real JNI. This change still needs
fresh Windows qualification; the earlier linked qualification covered stderr.
