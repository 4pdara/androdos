// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
package sun.nio.fs;

import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.net.URI;
import java.net.URISyntaxException;
import java.nio.channels.SeekableByteChannel;
import java.nio.ByteBuffer;
import java.nio.channels.ClosedChannelException;
import java.nio.channels.FileChannel;
import java.nio.channels.NonWritableChannelException;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;
import java.nio.file.*;
import java.nio.file.attribute.*;
import java.nio.file.spi.FileSystemProvider;
import java.time.Instant;
import java.util.*;
import java.util.regex.Pattern;

/** Windows-backed metadata for Android's current-volume, slash path vocabulary.
 * Windows ACLs remain authoritative. No POSIX UID, mode or mount table is claimed.
 * Read-only streams use owned libcore descriptors. Mutation/watch services
 * remain explicitly unavailable.
 */
public final class AndroDosFileSystemProvider extends FileSystemProvider {
    private final HostedFileSystem fs = new HostedFileSystem(this);
    private static native long[] readAttributes0(String path, boolean follow) throws IOException;
    private static UnsupportedOperationException unavailable() {
        return new UnsupportedOperationException("Windows file operation is not implemented by this profile");
    }
    private HostedPath path(Path value) {
        Objects.requireNonNull(value);
        if (!(value instanceof HostedPath) || value.getFileSystem() != fs) throw new ProviderMismatchException();
        return (HostedPath)value;
    }
    private static void uri(URI value) {
        if (!"file".equalsIgnoreCase(value.getScheme()) || value.getRawAuthority()!=null ||
                value.getRawQuery()!=null || value.getRawFragment()!=null || value.getPath()==null ||
                !value.getPath().startsWith("/")) throw new IllegalArgumentException("Current-volume file URI required");
    }
    @Override public String getScheme() { return "file"; }
    @Override public FileSystem newFileSystem(URI value,Map<String,?> env) { uri(value);throw new FileSystemAlreadyExistsException(); }
    @Override public FileSystem getFileSystem(URI value) { uri(value);if(!"/".equals(value.getPath()))throw new IllegalArgumentException("Root URI required");return fs; }
    @Override public Path getPath(URI value) { uri(value);return fs.getPath(value.getPath()); }
    private FileInputStream openReadOnly(Path p,Set<? extends OpenOption> options,FileAttribute<?>... attributes) throws IOException {
        HostedPath value=path(p);Objects.requireNonNull(options);Objects.requireNonNull(attributes);
        if(attributes.length!=0)throw unavailable();
        for(OpenOption option:options)if(Objects.requireNonNull(option)!=StandardOpenOption.READ)throw unavailable();
        return new FileInputStream(value.toFile());
    }
    @Override public SeekableByteChannel newByteChannel(Path p,Set<? extends OpenOption> o,FileAttribute<?>... a) throws IOException {
        return new ReadChannel(openReadOnly(p,o,a));
    }
    @Override public FileChannel newFileChannel(Path p,Set<? extends OpenOption> o,FileAttribute<?>... a) throws IOException {
        FileInputStream input=openReadOnly(p,o,a);
        try {return input.getChannel();}
        catch(RuntimeException|Error failure) {
            try {input.close();}catch(IOException close){failure.addSuppressed(close);}
            throw failure;
        }
    }
    /** Heap/direct destination buffers are copied through checked Java ranges;
     * no caller-supplied native address or raw Windows handle is admitted. */
    private static final class ReadChannel implements SeekableByteChannel {
        private final FileInputStream input;
        private volatile boolean open=true;
        ReadChannel(FileInputStream input){this.input=input;}
        private void ensureOpen() throws ClosedChannelException {if(!open)throw new ClosedChannelException();}
        public boolean isOpen(){return open;}
        public synchronized void close() throws IOException {if(open){open=false;input.close();}}
        public synchronized int read(ByteBuffer destination) throws IOException {
            ensureOpen();Objects.requireNonNull(destination);
            if(destination.isReadOnly())throw new IllegalArgumentException("Read-only destination buffer");
            if(!destination.hasRemaining())return 0;
            byte[] block=new byte[Math.min(destination.remaining(),65536)];
            int count=input.read(block);if(count>0)destination.put(block,0,count);return count;
        }
        public synchronized long position() throws IOException {
            ensureOpen();try{return Os.lseek(input.getFD(),0,OsConstants.SEEK_CUR);}
            catch(ErrnoException error){throw error.rethrowAsIOException();}
        }
        public synchronized SeekableByteChannel position(long position) throws IOException {
            ensureOpen();if(position<0)throw new IllegalArgumentException("Negative file position");
            try{Os.lseek(input.getFD(),position,OsConstants.SEEK_SET);return this;}
            catch(ErrnoException error){throw error.rethrowAsIOException();}
        }
        public synchronized long size() throws IOException {
            ensureOpen();try{return Os.fstat(input.getFD()).st_size;}
            catch(ErrnoException error){throw error.rethrowAsIOException();}
        }
        public synchronized int write(ByteBuffer source) throws IOException {ensureOpen();throw new NonWritableChannelException();}
        public synchronized SeekableByteChannel truncate(long size) throws IOException {
            ensureOpen();if(size<0)throw new IllegalArgumentException("Negative size");throw new NonWritableChannelException();
        }
    }
    @Override public DirectoryStream<Path> newDirectoryStream(Path p,DirectoryStream.Filter<? super Path> f) { path(p);Objects.requireNonNull(f);throw unavailable(); }
    @Override public void createDirectory(Path p,FileAttribute<?>... a) { path(p);throw unavailable(); }
    @Override public void delete(Path p) { path(p);throw unavailable(); }
    @Override public void copy(Path a,Path b,CopyOption... o) { path(a);path(b);throw unavailable(); }
    @Override public void move(Path a,Path b,CopyOption... o) { path(a);path(b);throw unavailable(); }
    @Override public FileStore getFileStore(Path p) { path(p);throw unavailable(); }
    @Override public boolean isSameFile(Path a,Path b) throws IOException { return readAttributes(a,BasicFileAttributes.class).fileKey().equals(readAttributes(b,BasicFileAttributes.class).fileKey()); }
    @Override public boolean isHidden(Path p) throws IOException { return (attributes(p).flags & 2)!=0; }
    @Override public void checkAccess(Path p,AccessMode... modes) throws IOException {
        HostedPath value=path(p);attributes(p);
        for(AccessMode mode:modes) {
            boolean allowed;
            switch(Objects.requireNonNull(mode)) {
                case READ: allowed=value.toFile().canRead();break;
                case WRITE: allowed=value.toFile().canWrite();break;
                case EXECUTE: allowed=value.toFile().canExecute();break;
                default: throw new AssertionError();
            }
            if(!allowed)throw new AccessDeniedException(value.toString());
        }
    }
    private Attributes attributes(Path p,LinkOption... options) throws IOException {
        boolean follow=true;
        for(LinkOption option:options) {
            if(Objects.requireNonNull(option)!=LinkOption.NOFOLLOW_LINKS)throw new AssertionError();
            follow=false;
        }
        String value=path(p).toString();
        return new Attributes(readAttributes0(value.isEmpty()?".":value,follow));
    }
    @Override @SuppressWarnings("unchecked") public <A extends BasicFileAttributes>A readAttributes(Path p,Class<A> type,LinkOption... o) throws IOException {
        if(Objects.requireNonNull(type)!=BasicFileAttributes.class)throw unavailable();
        return (A)attributes(p,o);
    }
    @Override @SuppressWarnings("unchecked") public <V extends FileAttributeView>V getFileAttributeView(Path p,Class<V> type,LinkOption... o) {
        path(p);Objects.requireNonNull(type);final LinkOption[] options=o.clone();
        if(type!=BasicFileAttributeView.class)return null;
        return (V)new BasicFileAttributeView() {
            public String name(){return "basic";}
            public BasicFileAttributes readAttributes() throws IOException {return attributes(p,options);}
            public void setTimes(FileTime modified,FileTime access,FileTime created){throw unavailable();}
        };
    }
    @Override public Map<String,Object> readAttributes(Path p,String names,LinkOption... o) throws IOException {
        Objects.requireNonNull(names);int colon=names.indexOf(':');
        if(colon>=0 && !names.substring(0,colon).equals("basic"))throw unavailable();
        String requested=names.substring(colon+1);Attributes a=attributes(p,o);Map<String,Object> all=new LinkedHashMap<>();
        all.put("size",a.size());all.put("creationTime",a.creationTime());all.put("lastAccessTime",a.lastAccessTime());all.put("lastModifiedTime",a.lastModifiedTime());
        all.put("isRegularFile",a.isRegularFile());all.put("isDirectory",a.isDirectory());all.put("isSymbolicLink",a.isSymbolicLink());all.put("isOther",a.isOther());all.put("fileKey",a.fileKey());
        if(requested.equals("*"))return Collections.unmodifiableMap(all);
        Map<String,Object> selected=new LinkedHashMap<>();
        for(String name:requested.split(",",-1)) {
            if(!all.containsKey(name))throw new IllegalArgumentException("Unknown basic attribute: "+name);
            selected.put(name,all.get(name));
        }
        return Collections.unmodifiableMap(selected);
    }
    @Override public void setAttribute(Path p,String a,Object v,LinkOption... o) {path(p);throw unavailable();}

    private static final class Attributes implements BasicFileAttributes {
        final long[] data;final long flags;
        Attributes(long[] values) { if(values.length!=8)throw new AssertionError("Invalid Windows metadata");data=values;flags=data[6]; }
        private FileTime time(int i) {long t=data[i];return FileTime.from(Instant.ofEpochSecond(t/10000000L-11644473600L,(t%10000000L)*100));}
        public FileTime lastModifiedTime(){return time(3);}
        public FileTime lastAccessTime(){return time(2);}
        public FileTime creationTime(){return time(1);}
        public boolean isSymbolicLink(){return data[7]==0xa000000cL;}
        public boolean isDirectory(){return !isSymbolicLink() && (flags&16)!=0;}
        public boolean isOther(){return !isSymbolicLink() && (flags&1024)!=0;}
        public boolean isRegularFile(){return !isDirectory() && !isSymbolicLink() && !isOther();}
        public long size(){return data[0];}
        public Object fileKey(){return Long.toUnsignedString(data[4])+":"+Long.toUnsignedString(data[5]);}
    }
    private static final class HostedFileSystem extends FileSystem {
        final AndroDosFileSystemProvider provider;
        HostedFileSystem(AndroDosFileSystemProvider value){provider=value;}
        public FileSystemProvider provider(){return provider;}
        public void close(){throw unavailable();}
        public boolean isOpen(){return true;}
        public boolean isReadOnly(){return true;}
        public String getSeparator(){return "/";}
        public Iterable<Path> getRootDirectories(){return Collections.singletonList(getPath("/"));}
        public Iterable<FileStore> getFileStores(){throw unavailable();}
        public Set<String> supportedFileAttributeViews(){return Collections.singleton("basic");}
        public Path getPath(String first,String... more) {
            String value=Objects.requireNonNull(first);
            for(String part:more)if(!Objects.requireNonNull(part).isEmpty())value=value.isEmpty()?part:value+(value.endsWith("/")?"":"/")+part.replaceAll("^/+","");
            return new HostedPath(this,value);
        }
        public PathMatcher getPathMatcher(String expression) {
            int colon=expression.indexOf(':');if(colon<=0)throw new IllegalArgumentException("Missing matcher syntax");
            String kind=expression.substring(0,colon),pattern=expression.substring(colon+1);
            Pattern compiled=Pattern.compile(kind.equals("regex")?pattern:kind.equals("glob")?Globs.toUnixRegexPattern(pattern):unsupportedMatcher());
            return path->compiled.matcher(path.toString()).matches();
        }
        private String unsupportedMatcher(){throw unavailable();}
        public UserPrincipalLookupService getUserPrincipalLookupService(){throw unavailable();}
        public WatchService newWatchService(){throw unavailable();}
    }
    private static final class HostedPath implements Path {
        final HostedFileSystem fs;final String value;final String[] names;final boolean absolute;
        HostedPath(HostedFileSystem system,String input) {
            fs=system;
            if(input.indexOf('\0')>=0 || input.indexOf(':')>=0 || input.indexOf('\\')>=0 || input.startsWith("//"))throw new InvalidPathException(input,"Unsupported Windows path namespace");
            absolute=input.startsWith("/");String normalized=input.replaceAll("/+","/");
            if(normalized.length()>1 && normalized.endsWith("/"))normalized=normalized.substring(0,normalized.length()-1);
            value=normalized;names=value.equals("/")?new String[0]:(absolute?value.substring(1):value).split("/",-1);
        }
        private HostedPath checked(Path other){return fs.provider.path(other);}
        public FileSystem getFileSystem(){return fs;}
        public boolean isAbsolute(){return absolute;}
        public Path getRoot(){return absolute?fs.getPath("/"):null;}
        public Path getFileName(){return names.length==0?null:fs.getPath(names[names.length-1]);}
        public Path getParent(){int slash=value.lastIndexOf('/');return slash<0 || value.equals("/")?null:fs.getPath(slash==0?"/":value.substring(0,slash));}
        public int getNameCount(){return names.length;}
        public Path getName(int index){if(index<0 || index>=names.length)throw new IllegalArgumentException("Path index");return fs.getPath(names[index]);}
        public Path subpath(int begin,int end){if(begin<0 || end>names.length || begin>=end)throw new IllegalArgumentException("Path range");return fs.getPath(String.join("/",Arrays.copyOfRange(names,begin,end)));}
        public boolean startsWith(Path other){if(!(other instanceof HostedPath) || other.getFileSystem()!=fs)return false;HostedPath p=(HostedPath)other;return absolute==p.absolute && prefix(names,p.names);}
        public boolean startsWith(String other){return startsWith(fs.getPath(other));}
        public boolean endsWith(Path other){if(!(other instanceof HostedPath) || other.getFileSystem()!=fs)return false;HostedPath p=(HostedPath)other;if(p.absolute)return equals(p);if(p.names.length>names.length)return false;return Arrays.equals(Arrays.copyOfRange(names,names.length-p.names.length,names.length),p.names);}
        public boolean endsWith(String other){return endsWith(fs.getPath(other));}
        private static boolean prefix(String[] all,String[] prefix){return prefix.length<=all.length && Arrays.equals(Arrays.copyOfRange(all,0,prefix.length),prefix);}
        public Path normalize(){List<String> parts=new ArrayList<>();for(String name:names){if(name.isEmpty() || name.equals("."))continue;if(name.equals("..")){if(!parts.isEmpty() && !parts.get(parts.size()-1).equals("..")){parts.remove(parts.size()-1);continue;}if(absolute)continue;}parts.add(name);}return fs.getPath((absolute?"/":"")+String.join("/",parts));}
        public Path resolve(Path other){HostedPath p=checked(other);return p.absolute || value.isEmpty()?p:p.value.isEmpty()?this:fs.getPath(value+(value.endsWith("/")?"":"/")+p.value);}
        public Path resolve(String other){return resolve(fs.getPath(other));}
        public Path resolveSibling(Path other){HostedPath p=checked(other);Path parent=getParent();return parent==null?p:parent.resolve(p);}
        public Path resolveSibling(String other){return resolveSibling(fs.getPath(other));}
        public Path relativize(Path other){HostedPath p=checked(other);if(absolute!=p.absolute)throw new IllegalArgumentException("Different roots");if(value.isEmpty())return p;if(p.value.equals(value))return fs.getPath("");String[] target=p.value.isEmpty()?new String[0]:p.names;int common=0;while(common<names.length && common<target.length && names[common].equals(target[common]))++common;List<String> result=new ArrayList<>();for(int i=common;i<names.length;++i)result.add("..");result.addAll(Arrays.asList(Arrays.copyOfRange(target,common,target.length)));return fs.getPath(String.join("/",result));}
        public URI toUri(){try{return new URI("file",null,toAbsolutePath().toString(),null);}catch(URISyntaxException e){throw new AssertionError(e);}}
        public Path toAbsolutePath(){return absolute?this:fs.getPath(toFile().getAbsolutePath());}
        public Path toRealPath(LinkOption... options) throws IOException {if(options.length!=0)throw unavailable();fs.provider.attributes(this);return fs.getPath(toFile().getCanonicalPath());}
        public File toFile(){return new File(value);}
        public WatchKey register(WatchService watcher,WatchEvent.Kind<?>[] events,WatchEvent.Modifier... modifiers){throw unavailable();}
        public WatchKey register(WatchService watcher,WatchEvent.Kind<?>... events){throw unavailable();}
        public Iterator<Path> iterator(){List<Path> result=new ArrayList<>();for(String name:names)result.add(fs.getPath(name));return Collections.unmodifiableList(result).iterator();}
        public int compareTo(Path other){return value.compareTo(checked(other).value);}
        public boolean equals(Object other){return other instanceof HostedPath && ((HostedPath)other).fs==fs && ((HostedPath)other).value.equals(value);}
        public int hashCode(){return value.hashCode();}
        public String toString(){return value;}
    }
}
