// SPDX-License-Identifier: Apache-2.0
package com.androdos.accountfixture;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;

/** Not exported: another app reaches it only through this app's PendingIntent, and gets its result. */
public class ConsentActivity extends Activity {
    static boolean given;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        given = true;
        setResult(RESULT_OK, new Intent().putExtra("consent", "given pid=" + android.os.Process.myPid())
                .setData(android.net.Uri.parse("content://com.androdos.settingsfixture.given/one")).addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION));
        finish();
    }
}
