package com.androdos.resourcefixture;

// Ordinary platform widgets and generated APK resource IDs. No host drawing or
// engine-specific Android API substitutes. UI execution still needs Windows proof.
public final class ResourceActivity extends android.app.Activity {
    private int clicks;
    public static int greetingResourceId() { return R.string.greeting; }
    @Override public void onCreate(android.os.Bundle state) {
        super.onCreate(state);
        android.widget.LinearLayout root = new android.widget.LinearLayout(this);
        root.setOrientation(android.widget.LinearLayout.VERTICAL);
        final android.widget.TextView greeting = new android.widget.TextView(this);
        greeting.setId(R.id.greeting);
        greeting.setText(R.string.greeting);
        android.widget.Button increment = new android.widget.Button(this);
        increment.setId(R.id.increment);
        increment.setText(R.string.increment);
        increment.setOnClickListener(new android.view.View.OnClickListener() {
            @Override public void onClick(android.view.View view) {
                ++clicks;
                greeting.setText(getString(R.string.counter, clicks));
            }
        });
        // A text field for typed (Hebrew) text from the input method.
        android.widget.EditText entry = new android.widget.EditText(this);
        entry.setId(R.id.entry);
        entry.setSingleLine(true);
        root.addView(greeting);
        root.addView(increment);
        root.addView(entry);
        setContentView(root);
    }
}
