// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.content.pm.PackageParser;
import android.content.pm.ServiceInfo;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;

/**
 * Browsers made from Chromium (Chrome, Brave, Edge, Vivaldi) run pages, graphics and helpers in
 * processes of their own: services with {@code android:isolatedProcess}, {@code
 * org.chromium.content.app.SandboxedProcessService*} and {@code PrivilegedProcessService*}. The
 * engine has one process for an app, so such a service would start inside the browser's process,
 * which it is not made for (it ends "its" process when it is let go).
 *
 * <p>Chromium has a mode for that, in which everything is a thread of one process. Its switches are
 * read from a file that the system's owner may write ({@code CommandLineInitUtil}:
 * /data/local/chrome-command-line); the file is this installation's, not the app's. The child services
 * are not started then. What is lost: pages are not kept apart from each other and from the
 * browser. The app's AppContainer around all of them stays. See art/framework/BROWSERS.md.
 */
final class HostBrowserProcess {
    private static final String CHILDREN = "org.chromium.content.app.";
    private static final File SWITCHES = new File("/data/local/chrome-command-line");
    // In one process Chromium draws with OpenGL ES only (gpu_init_2.cc turns Vulkan and Graphite off
    // there), but its browser side may have planned for Vulkan alone (SkipVulkanBlocklist, given to a
    // part of its users), finds nothing to fall back to and ends the app: "GPU process isn't usable".
    // The host has no Vulkan, so it is told so from the start. Nor has it layers under a window that an
    // app gives buffers to; Chromium looks at Android's version only before it relies on them.
    private static final String ONE_PROCESS = "_ --single-process"
            + " --disable-features=Vulkan,SkipVulkanBlocklist,AndroidSurfaceControl --disable-skia-graphite\n";
    private static volatile boolean one;

    private HostBrowserProcess() {}

    /** Before any code of the app runs. */
    static void prepare(PackageParser.Package parsed) {
        for (PackageParser.Service service : parsed.services) {
            if (child(service.info)) {
                one = true;
                break;
            }
        }
        if (!one) {
            return;
        }
        try {
            File directory = SWITCHES.getParentFile();
            if (!directory.isDirectory() && !directory.mkdirs()) {
                throw new IOException("Cannot create " + directory);
            }
            try (FileOutputStream out = new FileOutputStream(SWITCHES)) {
                out.write(ONE_PROCESS.getBytes(StandardCharsets.US_ASCII));
            }
            System.err.println("ANDRODOS_BROWSER=one-process");
        } catch (IOException e) {
            System.err.println("ANDRODOS_BROWSER=failed " + e);
        }
    }

    /** A child process of the browser that is not started: its work is a thread here. */
    static boolean refuses(ServiceInfo info) {
        return one && child(info);
    }

    private static boolean child(ServiceInfo info) {
        return info.name != null && info.name.startsWith(CHILDREN)
                && info.name.contains("ProcessService");
    }
}
