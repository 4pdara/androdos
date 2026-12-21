// SPDX-License-Identifier: Apache-2.0
package com.androdos.pickerfixture;

import android.app.Activity;
import android.content.Intent;
import android.database.Cursor;
import android.graphics.Color;
import android.net.Uri;
import android.os.Bundle;
import android.provider.OpenableColumns;
import android.view.Gravity;
import android.widget.TextView;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;

// The file pick fixture (art/framework/ACTIVITY-HOST.md "Files of the Windows
// user"): at start it asks for any openable document with
// ACTION_OPEN_DOCUMENT, as BookLibrary and most apps do, and writes what it
// got to files/picked.txt (ending with end=1):
//   status=picked|cancelled
//   uri, authority, the name and size from OpenableColumns (the name as UTF-8
//   hex, so the report stays ASCII), the bytes read through the
//   ContentResolver and their SHA-256, whether writing to the document was
//   refused (the app gets a read-only copy), and whether the read grant could
//   be persisted.
// It writes files/started.txt when it has asked.
public class PickerActivity extends Activity {
    private static final int PICK = 1;
    private TextView view;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        view = new TextView(this);
        view.setBackgroundColor(Color.rgb(0x24, 0x4c, 0x8f));
        view.setTextColor(Color.WHITE);
        view.setTextSize(20);
        view.setGravity(Gravity.CENTER);
        view.setText("Picking…");
        setContentView(view);
        if (state == null) {
            Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            intent.addCategory(Intent.CATEGORY_OPENABLE);
            intent.setType("*/*");
            startActivityForResult(intent, PICK);
            write("started.txt", "started=1\nend=1\n");
        }
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request != PICK) {
            return;
        }
        StringBuilder report = new StringBuilder();
        Uri uri = data == null ? null : data.getData();
        if (result != RESULT_OK || uri == null) {
            report.append("status=cancelled\n");
        } else {
            report.append("status=picked\nuri=").append(uri).append("\nauthority=").append(uri.getAuthority()).append('\n');
            try (Cursor cursor = getContentResolver().query(uri, new String[] {OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE},
                    null, null, null)) {
                if (cursor != null && cursor.moveToFirst()) {
                    report.append("name_hex=").append(hex(cursor.getString(0).getBytes(StandardCharsets.UTF_8))).append('\n');
                    report.append("size=").append(cursor.getLong(1)).append('\n');
                }
            } catch (Exception e) {
                report.append("query_error=").append(e.getClass().getName()).append('\n');
            }
            try (InputStream in = getContentResolver().openInputStream(uri)) {
                MessageDigest digest = MessageDigest.getInstance("SHA-256");
                byte[] buffer = new byte[65536];
                long total = 0;
                for (int n; (n = in.read(buffer)) > 0; ) {
                    digest.update(buffer, 0, n);
                    total += n;
                }
                report.append("read=").append(total).append("\nsha256=").append(hex(digest.digest())).append('\n');
            } catch (Exception e) {
                report.append("read_error=").append(e.getClass().getName()).append('\n');
            }
            try (OutputStream out = getContentResolver().openOutputStream(uri, "wa")) {
                out.write('x');
                out.flush();
                report.append("write=allowed\n");
            } catch (Exception e) {
                report.append("write=refused\n");
            }
            try {
                getContentResolver().takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
                report.append("persisted=1\n");
            } catch (Exception e) {
                report.append("persisted=0\n");
            }
        }
        report.append("end=1\n");
        write("picked.txt", report.toString());
        view.setText(report.toString());
    }

    private static String hex(byte[] bytes) {
        StringBuilder text = new StringBuilder();
        for (byte b : bytes) {
            text.append(String.format("%02x", b & 0xff));
        }
        return text.toString();
    }

    private void write(String name, String text) {
        try (FileOutputStream out = new FileOutputStream(new File(getFilesDir(), name))) {
            out.write(text.getBytes(StandardCharsets.UTF_8));
        } catch (Exception e) {
            view.setText(e.toString());
        }
    }
}
