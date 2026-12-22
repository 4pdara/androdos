// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.Activity;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.ApplicationInfo;
import android.content.pm.ResolveInfo;
import android.net.Uri;
import android.os.Bundle;
import android.provider.DocumentsContract;
import android.text.InputType;
import android.util.TypedValue;
import android.view.inputmethod.EditorInfo;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.AdapterView;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ListView;
import android.widget.TextView;

import java.io.File;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Locale;

/**
 * The document picker the app reaches with {@code ACTION_CREATE_DOCUMENT},
 * {@code ACTION_OPEN_DOCUMENT} or {@code ACTION_GET_CONTENT} (DocumentsUI's
 * role on a device), over the app's shared storage
 * ({@link HostDocumentsProvider}). It runs in the app's process as one of
 * its activities, starts in the folder of {@code EXTRA_INITIAL_URI} when that
 * is a shared-storage document, and returns a document URI with read, write
 * and persistable grants ({@link HostUriGrants}). Creating goes through the
 * provider ({@code DocumentsContract.createDocument}), so an existing name
 * gets a unique one, as on Android.
 *
 * <p>Opening ({@code OPEN_DOCUMENT}, {@code GET_CONTENT}) starts with Windows'
 * own Open dialog, which the engine shows outside the AppContainer
 * ({@link HostWindowsFiles}): the chosen file arrives as a read-only copy and
 * is returned as a document of {@link HostDocumentsProvider}. When the user
 * cancels it, the picker over the app's shared storage stays, with a button
 * that opens the dialog again; with nothing there, the picker closes.
 *
 * <p>Creating starts with Windows' own Save dialog in the same way
 * ({@link HostDesktop}): the app gets the file the user chose, to write and,
 * in later runs too, to open again.
 */
public final class HostDocumentPicker extends Activity {
    private boolean create;
    private File directory;
    private TextView path;
    private EditText name;
    private ArrayAdapter<String> adapter;
    private final List<File> entries = new ArrayList<>();
    private HostDocumentsProvider documents;
    /** One result per picker: Enter's key events and the Done action must not save twice. */
    private boolean delivered;
    /** Windows' Open dialog is open (one at a time). */
    private boolean windowsOpen;
    private Button computer;

    /** Whether the host answers this intent (only when the app has no activity for it). */
    static boolean handles(Intent intent) {
        String action = intent == null ? null : intent.getAction();
        return Intent.ACTION_CREATE_DOCUMENT.equals(action) || Intent.ACTION_OPEN_DOCUMENT.equals(action)
                || Intent.ACTION_GET_CONTENT.equals(action);
    }

    /** The picker as one of the app's activities (same package and process). */
    static ResolveInfo resolveInfo(ApplicationInfo app) {
        ActivityInfo info = new ActivityInfo();
        info.name = HostDocumentPicker.class.getName();
        info.packageName = app.packageName;
        info.applicationInfo = app;
        info.processName = app.processName;
        info.exported = false;
        info.enabled = true;
        info.theme = android.R.style.Theme_DeviceDefault_NoActionBar;
        info.launchMode = ActivityInfo.LAUNCH_MULTIPLE;
        // Hardware accelerated as Android's own picker (DocumentsUI, a current
        // target SDK) is: with HWUI's GPU renderer it draws like the app's
        // windows (A5 milestone 3; without the renderer nothing changes).
        info.flags |= ActivityInfo.FLAG_HARDWARE_ACCELERATED;
        info.screenOrientation = ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED;
        ResolveInfo resolved = new ResolveInfo();
        resolved.activityInfo = info;
        resolved.match = 0x00108000;
        return resolved;
    }

    static String text(String key) {
        String language = Locale.getDefault().getLanguage();
        boolean hebrew = "iw".equals(language) || "he".equals(language);
        boolean french = "fr".equals(language);
        switch (key) {
            case "save-title": return hebrew ? "שמירה בשם" : french ? "Enregistrer sous" : "Save as";
            case "open-title": return hebrew ? "פתיחת קובץ" : french ? "Ouvrir un fichier" : "Open a file";
            case "save": return hebrew ? "שמור" : french ? "Enregistrer" : "Save";
            case "cancel": return hebrew ? "ביטול" : french ? "Annuler" : "Cancel";
            case "storage": return hebrew ? "אחסון פנימי" : french ? "Mémoire interne" : "Internal storage";
            case "up": return hebrew ? "↑ תיקייה למעלה" : french ? "↑ Dossier parent" : "↑ Up";
            case "computer": return hebrew ? "קובץ מהמחשב…" : french ? "Fichier de l’ordinateur…" : "File on this computer…";
            case "to-computer": return hebrew ? "שמירה במחשב…" : french ? "Enregistrer sur l’ordinateur…" : "Save on this computer…";
            case "waiting": return hebrew ? "בוחרים קובץ בחלון של Windows…"
                    : french ? "Choisissez un fichier dans la fenêtre de Windows…" : "Choose a file in the Windows window…";
            default: return key;
        }
    }

    private int dp(float value) {
        return (int) TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, value, getResources().getDisplayMetrics());
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        documents = HostActivityManager.documents();
        Intent intent = getIntent();
        create = Intent.ACTION_CREATE_DOCUMENT.equals(intent.getAction());
        directory = initialDirectory(intent);
        HostLog.record("picker.start " + intent.getAction() + " " + directory);

        LinearLayout layout = new LinearLayout(this);
        layout.setOrientation(LinearLayout.VERTICAL);
        layout.setPadding(dp(24), dp(16), dp(24), dp(16));
        TextView title = new TextView(this);
        title.setText(text(create ? "save-title" : "open-title"));
        title.setTextSize(TypedValue.COMPLEX_UNIT_SP, 22);
        layout.addView(title);
        path = new TextView(this);
        path.setPadding(0, dp(8), 0, dp(8));
        layout.addView(path);
        if (create) {
            name = new EditText(this);
            name.setSingleLine(true);
            name.setInputType(InputType.TYPE_CLASS_TEXT);
            name.setText(suggestedName());
            // Enter (or the keyboard's Done) saves, as the Save button does.
            name.setImeOptions(EditorInfo.IME_ACTION_DONE);
            name.setOnEditorActionListener(new TextView.OnEditorActionListener() {
                @Override public boolean onEditorAction(TextView v, int actionId, KeyEvent event) {
                    if (actionId == EditorInfo.IME_ACTION_DONE || (event != null
                            && event.getKeyCode() == KeyEvent.KEYCODE_ENTER && event.getAction() == KeyEvent.ACTION_DOWN)) {
                        save();
                        return true;
                    }
                    return event != null && event.getKeyCode() == KeyEvent.KEYCODE_ENTER;
                }
            });
            layout.addView(name);
            name.requestFocus();
        }
        ListView list = new ListView(this);
        adapter = new ArrayAdapter<>(this, android.R.layout.simple_list_item_1, new ArrayList<String>());
        list.setAdapter(adapter);
        list.setOnItemClickListener(new AdapterView.OnItemClickListener() {
            @Override public void onItemClick(AdapterView<?> parent, View view, int position, long id) {
                chosen(position);
            }
        });
        layout.addView(list, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f));
        LinearLayout buttons = new LinearLayout(this);
        buttons.setGravity(Gravity.END);
        Button cancel = new Button(this);
        cancel.setText(text("cancel"));
        cancel.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View v) {
                setResult(RESULT_CANCELED);
                finish();
            }
        });
        buttons.addView(cancel);
        if (create ? HostDesktop.available() : HostWindowsFiles.available()) {
            computer = new Button(this);
            computer.setText(text(create ? "to-computer" : "computer"));
            computer.setOnClickListener(new View.OnClickListener() {
                @Override public void onClick(View v) {
                    openWindows(false);
                }
            });
            buttons.addView(computer);
        }
        if (create) {
            Button save = new Button(this);
            save.setText(text("save"));
            save.setOnClickListener(new View.OnClickListener() {
                @Override public void onClick(View v) {
                    save();
                }
            });
            buttons.addView(save);
        }
        layout.addView(buttons);
        setContentView(layout);
        show();
        // Opening starts where the user's files are: Windows' own dialog.
        if (computer != null && state == null) {
            openWindows(true);
        }
    }

    /**
     * Windows' Open dialog, off the main thread (it waits for the user). The
     * chosen file is returned at once; when the user cancels the first time
     * and the app's shared storage has nothing to pick, the picker closes.
     */
    private void openWindows(final boolean first) {
        if (windowsOpen || delivered) {
            return;
        }
        windowsOpen = true;
        computer.setEnabled(false);
        path.setText(text("waiting"));
        HostLog.record("picker.windows");
        Thread thread = new Thread(new Runnable() {
            @Override public void run() {
                Uri document = null;
                try {
                    if (create) {
                        String id = HostDesktop.choose(suggestedName());
                        document = id == null ? null : HostDocumentsProvider.savedDocument(id);
                    } else {
                        File file = HostWindowsFiles.open();
                        document = file == null ? null : documents.windowsDocument(file);
                    }
                } catch (Exception e) {
                    HostLog.record("picker.windows " + e);
                    HostToast.show(HostDesktop.text("failed"));
                }
                final Uri chosen = document;
                runOnUiThread(new Runnable() {
                    @Override public void run() {
                        windowsChosen(chosen, first);
                    }
                });
            }
        }, "AndroDos Windows files");
        thread.setDaemon(true);
        thread.start();
    }

    private String suggestedName() {
        String suggested = getIntent().getStringExtra(Intent.EXTRA_TITLE);
        return suggested != null && !suggested.isEmpty() ? suggested : "document";
    }

    private void windowsChosen(Uri chosen, boolean first) {
        windowsOpen = false;
        if (isFinishing() || isDestroyed() || delivered) {
            return;
        }
        computer.setEnabled(true);
        if (chosen != null) {
            deliver(chosen, create);
            return;
        }
        if (first && entries.isEmpty()) {
            setResult(RESULT_CANCELED);
            finish();
            return;
        }
        show();
    }

    private File initialDirectory(Intent intent) {
        File root = documents.root();
        Uri initial = intent.getParcelableExtra(DocumentsContract.EXTRA_INITIAL_URI, Uri.class);
        if (initial != null && HostDocumentsProvider.AUTHORITY.equals(initial.getAuthority())) {
            try {
                String docId = DocumentsContract.isTreeUri(initial) && !DocumentsContract.isDocumentUri(this, initial)
                        ? DocumentsContract.getTreeDocumentId(initial) : DocumentsContract.getDocumentId(initial);
                File file = new File(root, docId.substring(docId.indexOf(':') + 1));
                File candidate = file.isDirectory() ? file : file.getParentFile();
                if (candidate != null && candidate.isDirectory()) {
                    String base = root.getCanonicalPath();
                    String inside = candidate.getCanonicalPath();
                    if (inside.equals(base) || inside.startsWith(base + "/") || inside.startsWith(base + File.separator)) {
                        return candidate;
                    }
                }
            } catch (Exception e) {
                HostLog.record("picker.initial " + initial + " " + e);
            }
        }
        return root;
    }

    private boolean atRoot() {
        try {
            return directory.getCanonicalPath().equals(documents.root().getCanonicalPath());
        } catch (Exception e) {
            return true;
        }
    }

    private void show() {
        entries.clear();
        List<String> labels = new ArrayList<>();
        if (!atRoot()) {
            entries.add(null);
            labels.add(text("up"));
        }
        File[] children = directory.listFiles();
        if (children != null) {
            Arrays.sort(children, new java.util.Comparator<File>() {
                @Override public int compare(File a, File b) {
                    return a.isDirectory() != b.isDirectory()
                            ? (a.isDirectory() ? -1 : 1) : a.getName().compareToIgnoreCase(b.getName());
                }
            });
            for (File child : children) {
                if (child.getName().startsWith(".")) {
                    continue;
                }
                entries.add(child);
                labels.add(child.isDirectory() ? child.getName() + "/" : child.getName());
            }
        }
        adapter.clear();
        adapter.addAll(labels);
        try {
            String relative = documents.getDocIdForFileForPicker(directory);
            path.setText(text("storage") + (relative.isEmpty() ? "" : " / " + relative.replace("/", " / ")));
        } catch (Exception e) {
            path.setText(text("storage"));
        }
    }

    private void chosen(int position) {
        File entry = entries.get(position);
        if (entry == null) {
            File parent = directory.getParentFile();
            if (parent != null) {
                directory = parent;
            }
            show();
        } else if (entry.isDirectory()) {
            directory = entry;
            show();
        } else if (create) {
            name.setText(entry.getName());
        } else {
            try {
                deliver(DocumentsContract.buildDocumentUri(HostDocumentsProvider.AUTHORITY,
                        HostDocumentsProvider.ROOT_ID + ":" + documents.getDocIdForFileForPicker(entry)), true);
            } catch (Exception e) {
                HostLog.record("picker.open " + entry + " " + e);
            }
        }
    }

    private void save() {
        if (delivered) {
            return;
        }
        String fileName = name.getText().toString().trim();
        if (fileName.isEmpty()) {
            return;
        }
        String type = getIntent().getType();
        if (type == null || type.contains("*")) {
            type = "application/octet-stream";
        }
        try {
            Uri parent = DocumentsContract.buildDocumentUri(HostDocumentsProvider.AUTHORITY,
                    HostDocumentsProvider.ROOT_ID + ":" + documents.getDocIdForFileForPicker(directory));
            Uri created = DocumentsContract.createDocument(getContentResolver(), parent, type, fileName);
            if (created != null) {
                deliver(created, true);
            }
        } catch (Exception e) {
            HostLog.record("picker.create " + fileName + " " + e);
        }
    }

    /** writable: false for a copy of a Windows file (the app may only read it). */
    private void deliver(Uri uri, boolean writable) {
        if (delivered) {
            return;
        }
        delivered = true;
        int flags = Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION
                | (!writable || Intent.ACTION_GET_CONTENT.equals(getIntent().getAction()) ? 0 : Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
        HostUriGrants.grant(uri, flags);
        HostLog.record("picker.result " + uri);
        setResult(RESULT_OK, new Intent().setData(uri).addFlags(flags));
        finish();
    }

}
