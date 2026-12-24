// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import java.net.InetAddress;
import java.net.UnknownHostException;
import java.util.Arrays;

/** The test starts the engine with --block-ads (docs/ADS.md): Java finds no ad server, and every other name as before. */
final class Ads {
    private Ads() {}

    static String run() throws Exception {
        final String[] result = {"did not end"};
        Thread thread = new Thread("ads") {  // no network on the main thread
            @Override public void run() {
                result[0] = names();
            }
        };
        thread.start();
        thread.join(60000);
        return result[0];
    }

    private static String names() {
        for (String name : new String[] {"googleads.g.doubleclick.net", "ADS.AppLovin.com", "applovin.com", "auction.unityads.unity3d.com"}) {
            try {
                return name + " was found: " + Arrays.toString(InetAddress.getAllByName(name));
            } catch (UnknownHostException expected) {
                // The words of a phone whose network does not know the name.
                if (!String.valueOf(expected.getMessage()).contains("No address associated with hostname")) {
                    return name + ": " + expected.getMessage();
                }
            }
        }
        for (String name : new String[] {"aax.amazon-adsystem.com", "cmp.inmobi.com"}) {
            // The test starts the engine with --keep-ads-of amazon-adsystem.com: AndroDos does not refuse it. Whether the PC finds it is the network's matter.
            try {
                InetAddress.getAllByName(name);
            } catch (UnknownHostException expected) {
                if (String.valueOf(expected.getMessage()).contains("No address associated with hostname")) {
                    return name + " was refused";
                }
            }
        }
        try {
            InetAddress here = InetAddress.getByName("localhost");
            return here.isLoopbackAddress() ? null : "localhost is " + here;
        } catch (UnknownHostException e) {
            return e.toString();
        }
    }
}
