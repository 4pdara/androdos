# Owned read-only files

This continuation implements regular disk files behind the original libcore
Linux JNI API. Those Java method names are the Android ABI; operations use
Windows CreateFileW, ReadFile, SetFilePointerEx and file-handle metadata, not
Linux syscalls or a POSIX UID substitution. General streams, sockets and writes
are still unsupported. A build is not Windows execution evidence.

Guest integers identify at most 1024 entries in a private process table. IDs
start above standard streams, increase monotonically and are never recycled.
No raw Windows/CRT handle is exposed. Handles are non-inheritable. Names are
resolved to the current drive and opened in the extended disk namespace so DOS
device aliases do not select NUL/COM ports. Reparse no-follow requests reject
reparse points explicitly; actual Windows ACLs remain authoritative.

Shared references keep an entry alive during concurrent operations. Close
removes the ID immediately; the final active operation releases its handle.
Reads and seeks serialize each file's position. Positioned reads restore the
previous position even after a read error. Close signals cancel owned pending
I/O; non-disk asynchronous I/O has not been ported. Actual concurrent-close
cancellation/stress acceptance remains future work.

Original FileDescriptor ownership tags are tracked in the same table. Tag
exchange and close enforce expected ownership; mismatches fail the worker.
Unknown descriptors cannot access standard streams or any other CRT handle.
The original standard-output adapter remains separately limited to 1 and 2.

The required signed-Java AppContainer acceptance exercises RandomAccessFile ZIP
magic, length, seek, pread without position movement, close/error behavior,
write-mode rejection, the exact descriptor quota and stale-ID rejection while
a new descriptor remains readable. These checks passed on both Windows hosts in run 47206312351 at 6fcf520.
That complete run failed later because the original ZIP reader needs mapped
FileChannel support. The earlier metadata-only run is 47202984459.

Read-only mappings passed on both Windows hosts in run 47214472448 at
b745242 (the full resource run later failed at missing Conscrypt): read-only MapViewOfFile regions, 128 views and 128 MiB of
page-rounded mapped bytes, actual Windows allocation granularity, exact owned
address/length validation before unmap, and mappings that retain their section
handle after file close. The acceptance requires offset reads, managed write
rejection, quota exhaustion/release, post-close mapping lifetime and rejection
of wrong addresses/lengths. NativeThread uses the documented Windows/Java -1
mode without POSIX signals; other channel I/O remains unsupported.

Original `java.io.FileInputStream` natives (`available0`, `skip0`, `length0`,
`position0`) are registered against the same owned table. Android opens these
streams through IoBridge, so the stream descriptor is always an owned ID; the
standard streams and unknown IDs throw IOException. `available0` follows the
original FIONREAD regular-file result (remaining bytes, 0 past EOF, clamped to
INT_MAX). `skip0` follows `lseek(SEEK_CUR)`: skipping past EOF is allowed, a
target before the start or beyond the signed 64-bit range is rejected without
moving the position. Pipe/manual skipping is not part of this profile.
Windows run 47251037411 at 80680fd exposed the missing `available0` when
StreamDecoder/KXmlParser read `/system/etc/fonts.xml` during original
`Typeface.<clinit>`. The signed-Java acceptance now requires
`ANDRODOS_JAVA_FILE_STREAMS`; it passed on both Windows hosts in run
47562073049 at 32ec9a7.

Beta 6 (December 2026): the quotas were too small for real apps (Telegram,
AntennaPod) and are now 1024 files, 1024 views and 4 GiB of mapped address
space, still checked exactly by the acceptance. `FileChannel.map` also gives
READ_WRITE (a shared section of a writable file) and PRIVATE (copy on write)
mappings, and `MappedByteBuffer.load`, `isLoaded` and `force` have their
natives (PrefetchVirtualMemory, QueryWorkingSetEx, FlushViewOfFile and
FlushFileBuffers): their absence failed every image Glide loads from its disk
cache (`load0`, 96 times in one owner log). Checked by the app natives fixture
(`scripts/app-natives-windows-tests.py`).
