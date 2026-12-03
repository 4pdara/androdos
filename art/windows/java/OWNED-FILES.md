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
a new descriptor remains readable. These checks are written and compiled
locally; inspect the ensuing Windows CI before claiming they passed. The
earlier metadata-only run is 47202984459. The new file code is not in that run.
