package com.androdos.artfixture;
public final class ProbeActivity extends android.app.Activity {
    @Override public void onCreate(android.os.Bundle state) {
        super.onCreate(state);
        android.widget.TextView view = new android.widget.TextView(this);
        view.setText("AndroDos ART " + Bootstrap.answer());
        setContentView(view);
    }
}
