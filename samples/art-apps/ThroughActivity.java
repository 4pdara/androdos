// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import android.app.Activity;
import android.os.Bundle;
import android.widget.TextView;

/** A see-through screen: the first one stays visible under it, in the same desktop window. */
public class ThroughActivity extends Activity {
    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        final TextView view = new TextView(this);
        view.setText("Through");
        setContentView(view);
    }

    @Override
    public void onWindowFocusChanged(boolean focused) {
        if (focused) {
            AppsActivity.record(this, "through", "shown");
            getWindow().getDecorView().postDelayed(new Runnable() {
                @Override public void run() {
                    finishAffinity();  // its own affinity (the manifest): the first screen stays
                    AppsActivity.record(ThroughActivity.this, "finish_affinity", isFinishing() ? "ok" : "not finishing");
                }
            }, 4000);
        }
    }
}
