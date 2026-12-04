// SPDX-License-Identifier: Apache-2.0
package sun.nio.fs;
import java.net.URI;
import java.nio.file.*;
import java.util.*;
public final class AndroDosPathTest {
    static int checks;
    static void same(Object got,Object expected) {++checks;if(!Objects.equals(got,expected))throw new AssertionError(got+" != "+expected);}
    interface CheckedAction {void run() throws Exception;}
    static void rejected(Class<? extends Throwable> type,CheckedAction run) {++checks;try{run.run();}catch(Throwable e){if(type.isInstance(e))return;throw new AssertionError(e);}throw new AssertionError("Expected "+type);}
    public static void main(String[] args) {
        AndroDosFileSystemProvider provider=new AndroDosFileSystemProvider();
        FileSystem fs=provider.getFileSystem(URI.create("file:///"));
        same(fs.supportedFileAttributeViews(),Collections.singleton("basic"));
        same(fs.getPath("/","folder","file").toString(),"/folder/file");
        same(fs.getPath("/","/folder").toString(),"/folder");
        same(fs.getPath("/").resolve("file").toString(),"/file");
        same(fs.getPath("a//b/").toString(),"a/b");
        same(fs.getPath("/").getParent(),null);
        same(fs.getPath("/").getFileName(),null);
        same(fs.getPath("/").getNameCount(),0);
        same(fs.getPath("").getNameCount(),1);
        same(fs.getPath("").getFileName().toString(),"");
        same(fs.getPath("a").getParent(),null);
        same(fs.getPath("/a/b").getParent().toString(),"/a");
        same(fs.getPath("/a/b").getName(1).toString(),"b");
        same(fs.getPath("/a/b/c").subpath(0,2).toString(),"a/b");
        same(fs.getPath("/a/b").startsWith("/a"),true);
        same(fs.getPath("/ab/b").startsWith("/a"),false);
        same(fs.getPath("/a/b").startsWith("a"),false);
        same(fs.getPath("/a/b").endsWith("a/b"),true);
        same(fs.getPath("a/b").endsWith("/a/b"),false);
        same(fs.getPath("/a/../b/./c").normalize().toString(),"/b/c");
        same(fs.getPath("../../a/..").normalize().toString(),"../..");
        same(fs.getPath("/../../a").normalize().toString(),"/a");
        same(fs.getPath("a/b").resolveSibling("c").toString(),"a/c");
        same(fs.getPath("a/b").resolve("/c").toString(),"/c");
        same(fs.getPath("a/b").relativize(fs.getPath("a/c/d")).toString(),"../c/d");
        same(fs.getPath("").relativize(fs.getPath("a")).toString(),"a");
        same(fs.getPath("a").relativize(fs.getPath("")).toString(),"..");
        same(fs.getPath("/עברית/space name").toUri().getPath(),"/עברית/space name");
        same(provider.getPath(fs.getPath("/עברית").toUri()),fs.getPath("/עברית"));
        same(fs.getPathMatcher("glob:**/*.apk").matches(fs.getPath("apps/בדיקה.apk")),true);
        same(fs.getPathMatcher("regex:apps/.*").matches(fs.getPath("apps/test")),true);
        rejected(IllegalArgumentException.class,()->fs.getPath("a").relativize(fs.getPath("/a")));
        for(String value:new String[]{"//server/file","C:/file","a\\b","a\0b"})rejected(InvalidPathException.class,()->fs.getPath(value));
        rejected(IllegalArgumentException.class,()->provider.getPath(URI.create("file://server/path")));
        rejected(IllegalArgumentException.class,()->provider.getPath(URI.create("file:/path?query")));
        rejected(ProviderMismatchException.class,()->fs.getPath("a").resolve(Path.of("b")));
        rejected(UnsupportedOperationException.class,()->provider.newByteChannel(fs.getPath("a"),Collections.singleton(StandardOpenOption.WRITE)));
        rejected(UnsupportedOperationException.class,()->provider.newFileChannel(fs.getPath("a"),Collections.singleton(StandardOpenOption.WRITE)));
        rejected(UnsupportedOperationException.class,()->fs.getUserPrincipalLookupService());
        System.out.println("Hosted lexical path controls passed: "+checks+"; no Windows native execution claimed");
    }
}
