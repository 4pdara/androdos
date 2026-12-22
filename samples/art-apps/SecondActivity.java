// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import android.app.Activity;
import android.graphics.Color;
import android.os.Bundle;
import android.widget.TextView;

/**
 * A screen over the first one: the user leaves it with Escape (Back). First it
 * makes itself again, as apps do after a change of theme or language, and
 * shows the text it kept.
 */
public class SecondActivity extends Activity {
    private String kept;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        kept = state != null ? state.getString("kept") : null;
        TextView view = new TextView(this);
        view.setText(kept != null ? kept : "First");
        view.setBackgroundColor(Color.rgb(0x8f, 0x4c, 0x24));
        setContentView(view);
    }

    @Override
    public void onWindowFocusChanged(boolean focused) {
        if (focused && kept == null) {
            recreate();
        } else if (focused) {
            AppsActivity.record(this, "recreated", "Second".equals(kept) ? "ok" : kept);
            AppsActivity.record(this, "second", "shown");
        }
    }

    @Override
    protected void onSaveInstanceState(Bundle state) {
        super.onSaveInstanceState(state);
        state.putString("kept", "Second");
    }

    @Override
    public void onBackPressed() {
        AppsActivity.record(this, "second_back", "ok");
        super.onBackPressed();
    }
}
