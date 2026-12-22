// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import android.app.Activity;
import android.graphics.Color;
import android.os.Bundle;
import android.widget.TextView;

/** A screen over the first one: the user leaves it with Escape (Back). */
public class SecondActivity extends Activity {
    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        TextView view = new TextView(this);
        view.setText("Second");
        view.setBackgroundColor(Color.rgb(0x8f, 0x4c, 0x24));
        setContentView(view);
    }

    @Override
    public void onWindowFocusChanged(boolean focused) {
        if (focused) {
            AppsActivity.record(this, "second", "shown");
        }
    }

    @Override
    public void onBackPressed() {
        AppsActivity.record(this, "second_back", "ok");
        super.onBackPressed();
    }
}
