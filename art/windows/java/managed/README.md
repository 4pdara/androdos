# Hosted Java filesystem bring-up

`AndroDosFileSystemProvider` supplies the Android slash/current-volume path
vocabulary over real Windows file metadata and access checks. It does not
advertise POSIX ownership, permissions, mounts, ACL views, streams, mutation or
watch services. Unsupported operations throw explicitly. Metadata follows the
actual opened Windows handle; NOFOLLOW_LINKS opens the reparse point itself.
Volume serial plus file index provides file identity, and Windows timestamps
retain their 100 ns precision. The AppContainer token still controls access.

The exact original DefaultFileSystemProvider source and Windows dispatch edit
are pinned in `art/vm/java-source-profile.json`. The Java builder copies a
private patch view and records both hashes. The hosted provider is separately
hash-pinned and checked again by `java_inputs`; original extracted sources and
old evidence reports are retained unchanged. This is an independent Windows
backend, not an Android/Linux identity substitution.

`tests/java/AndroDosPathTest.java` checks lexical paths on the Linux build host.
Those checks do not establish Windows execution. The actual signed-Java
AppContainer acceptance additionally requires Files.readAttributes on the real
boot jar, checks its size/type/file identity, and emits a required NIO marker.
The new provider is still awaiting that Windows qualification. General owned
file descriptor/stream support is the next missing dependency for JAR resources.
