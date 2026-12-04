# Owned read-only files

This continuation implements regular disk files behind the original libcore
Linux JNI API. Those Java method names are the Android ABI; operations use
Windows CreateFileW, ReadFile, SetFilePointerEx and file-handle metadata, not
Linux syscalls or a POSIX UID substitution. General streams, sockets and writes
are still unsupported. A build is not Windows execution evidence.

Guest integers identify at most 256 entries in a private process table. IDs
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
