package com.androdos.resourcefixture;

// Ordinary platform widgets and generated APK resource IDs. No host drawing or
// engine-specific Android API substitutes. UI execution still needs Windows proof.
public final class ResourceActivity extends android.app.Activity {
    private int clicks;
    public static int greetingResourceId() { return R.string.greeting; }
    @Override public void onCreate(android.os.Bundle state) {
        super.onCreate(state);
        // App state that must survive closing and restarting: the click count
        // in SharedPreferences, in a private file and in an SQLite database.
        final android.content.SharedPreferences prefs = getSharedPreferences("state", MODE_PRIVATE);
        clicks = prefs.getInt("clicks", 0);
        android.widget.LinearLayout root = new android.widget.LinearLayout(this);
        root.setOrientation(android.widget.LinearLayout.VERTICAL);
        final android.widget.TextView greeting = new android.widget.TextView(this);
        greeting.setId(R.id.greeting);
        if (clicks > 0) {
            greeting.setText(getString(R.string.counter, clicks));
        } else {
            greeting.setText(R.string.greeting);
        }
        android.widget.Button increment = new android.widget.Button(this);
        increment.setId(R.id.increment);
        increment.setText(R.string.increment);
        increment.setOnClickListener(new android.view.View.OnClickListener() {
            @Override public void onClick(android.view.View view) {
                ++clicks;
                greeting.setText(getString(R.string.counter, clicks));
                prefs.edit().putInt("clicks", clicks).commit();
                try (java.io.FileOutputStream out = openFileOutput("clicks.txt", MODE_PRIVATE)) {
                    out.write(("clicks=" + clicks).getBytes(java.nio.charset.StandardCharsets.UTF_8));
                } catch (java.io.IOException e) {
                    throw new RuntimeException(e);
                }
                // And a row per click in an SQLite database.
                try (android.database.sqlite.SQLiteDatabase db = openOrCreateDatabase("state.db", MODE_PRIVATE, null)) {
                    db.execSQL("CREATE TABLE IF NOT EXISTS clicks (id INTEGER PRIMARY KEY, clicks INTEGER NOT NULL, label TEXT)");
                    android.content.ContentValues row = new android.content.ContentValues();
                    row.put("clicks", clicks);
                    row.put("label", "\u05dc\u05d7\u05d9\u05e6\u05d4 " + clicks);
                    db.insertOrThrow("clicks", null, row);
                }
            }
        });
        // A text field for typed (Hebrew) text from the input method.
        android.widget.EditText entry = new android.widget.EditText(this);
        entry.setId(R.id.entry);
        entry.setSingleLine(true);
        root.addView(greeting);
        root.addView(increment);
        root.addView(entry);
        // Content taller than the window, so the mouse wheel scrolls it.
        android.view.View spacer = new android.view.View(this);
        root.addView(spacer, new android.widget.LinearLayout.LayoutParams(
                android.view.ViewGroup.LayoutParams.MATCH_PARENT, 2400));
        android.widget.ScrollView scroll = new android.widget.ScrollView(this);
        scroll.setId(R.id.scroll);
        scroll.addView(root);
        setContentView(scroll);
    }
}
