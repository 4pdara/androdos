// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Matrix;
import android.graphics.Paint;
import android.graphics.pdf.PdfDocument;
import android.graphics.pdf.PdfRenderer;
import android.os.ParcelFileDescriptor;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.util.ArrayList;
import java.util.List;

/** PDF documents, as readers and apps that preview attachments show them (PdfRenderer). */
final class Pdfs {
    private static final int[] COLORS = {Color.RED, Color.BLUE};

    private Pdfs() {}

    /** A document of two pages, each with its upper left quarter in its colour. */
    private static File draw(Context context) throws IOException {
        File file = new File(context.getCacheDir(), "drawn.pdf");
        PdfDocument document = new PdfDocument();
        for (int i = 0; i < COLORS.length; i++) {
            PdfDocument.Page page = document.startPage(new PdfDocument.PageInfo.Builder(200, 300, i + 1).create());
            Paint paint = new Paint();
            paint.setColor(COLORS[i]);
            page.getCanvas().drawRect(0, 0, 100, 150, paint);
            document.finishPage(page);
        }
        FileOutputStream out = new FileOutputStream(file);
        document.writeTo(out);
        out.close();
        document.close();
        return file;
    }

    /** A document this app wrote: its size and pages, and what is drawn where. Null when all is well. */
    static String render(Context context) throws Exception {
        File file = draw(context);
        PdfRenderer renderer = new PdfRenderer(ParcelFileDescriptor.open(file, ParcelFileDescriptor.MODE_READ_ONLY));
        try {
            if (renderer.getPageCount() != 2) {
                return renderer.getPageCount() + " pages";
            }
            for (int i = 0; i < COLORS.length; i++) {
                PdfRenderer.Page page = renderer.openPage(i);
                if (page.getWidth() != 200 || page.getHeight() != 300) {
                    return "page of " + page.getWidth() + "x" + page.getHeight();
                }
                Bitmap bitmap = white(400, 600);
                page.render(bitmap, null, null, PdfRenderer.Page.RENDER_MODE_FOR_DISPLAY);
                String wrong = expect(bitmap, 100, 100, COLORS[i]) + expect(bitmap, 300, 500, Color.WHITE)
                        + expect(bitmap, 300, 100, Color.WHITE);
                // The part of the page a reader zoomed in to: only its lower right quarter.
                bitmap.eraseColor(Color.WHITE);
                Matrix zoom = new Matrix();
                zoom.setScale(4, 4);
                zoom.postTranslate(-200, -400);
                page.render(bitmap, null, zoom, PdfRenderer.Page.RENDER_MODE_FOR_DISPLAY);
                wrong += expect(bitmap, 100, 100, COLORS[i]) + expect(bitmap, 300, 100, Color.WHITE)
                        + expect(bitmap, 100, 300, Color.WHITE);
                page.close();
                if (!wrong.isEmpty()) {
                    return "page " + i + ":" + wrong;
                }
            }
        } finally {
            renderer.close();
        }
        return null;
    }

    /**
     * A document that carries no font: the text is drawn with the device's,
     * found, and has a link. Its script does nothing.
     */
    static String text(Context context) throws Exception {
        String content = "BT /F1 24 Tf 20 220 Td (Hello PDF) Tj ET";
        File file = write(context, "text.pdf", new String[] {
            "<< /Type /Catalog /Pages 2 0 R /OpenAction << /S /JavaScript /JS (this.closeDoc\\(\\);) >> >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 300] /Contents 4 0 R"
                + " /Resources << /Font << /F1 5 0 R >> >> /Annots [6 0 R] >>",
            "<< /Length " + content.length() + " >>\nstream\n" + content + "\nendstream",
            "<< /Type /Font /Subtype /TrueType /BaseFont /Roboto /Encoding /WinAnsiEncoding >>",
            "<< /Type /Annot /Subtype /Link /Rect [20 210 150 250] /Border [0 0 0]"
                + " /A << /S /URI /URI (https://example.com/) >> >>"});
        PdfRenderer renderer = new PdfRenderer(ParcelFileDescriptor.open(file, ParcelFileDescriptor.MODE_READ_ONLY));
        try {
            PdfRenderer.Page page = renderer.openPage(0);
            Bitmap bitmap = white(400, 600);
            page.render(bitmap, null, null, PdfRenderer.Page.RENDER_MODE_FOR_DISPLAY);
            int ink = 0;
            for (int y = 100; y < 170; y++) {
                for (int x = 40; x < 300; x++) {
                    ink += Color.red(bitmap.getPixel(x, y)) < 128 ? 1 : 0;
                }
            }
            String all = page.getTextContents().get(0).getText().trim();
            int found = page.searchText("pdf").size();
            String link = page.getLinkContents().isEmpty() ? "none"
                    : page.getLinkContents().get(0).getUri().toString();
            page.close();
            return ink > 300 && all.equals("Hello PDF") && found == 1 && link.equals("https://example.com/") ? null
                    : "ink=" + ink + " text=" + all + " found=" + found + " link=" + link;
        } finally {
            renderer.close();
        }
    }

    /** What is no PDF, and a document cut short: refused as on a device, and the app goes on. */
    static String refused(Context context) throws Exception {
        File file = new File(context.getCacheDir(), "refused.pdf");
        byte[] whole = read(new File(context.getCacheDir(), "drawn.pdf"));
        byte[][] bad = {"This is no PDF document.".getBytes("US-ASCII"), new byte[0],
            java.util.Arrays.copyOf(whole, 60)};
        for (int i = 0; i < bad.length; i++) {
            FileOutputStream out = new FileOutputStream(file);
            out.write(bad[i]);
            out.close();
            ParcelFileDescriptor input = ParcelFileDescriptor.open(file, ParcelFileDescriptor.MODE_READ_ONLY);
            try {
                new PdfRenderer(input).close();
                return "document " + i + " opened";
            } catch (IOException expected) {
                input.close();
            }
        }
        ParcelFileDescriptor[] pipe = ParcelFileDescriptor.createPipe();
        try {
            new PdfRenderer(pipe[0]).close();
            return "a pipe opened";
        } catch (IllegalArgumentException expected) {
            return null;
        } finally {
            pipe[0].close();
            pipe[1].close();
        }
    }

    /** A document locked with a password (as banks send them): refused without it and with a wrong one, shown with it. */
    static String password(Context context) throws Exception {
        String hex = "28BF4E5E4E758A4164004E56FFFA01082E2E00B6D0683E802F0CA9FE6453697A";
        byte[] pad = new byte[32], secret = "1234".getBytes("US-ASCII"), user = new byte[32];
        for (int i = 0; i < 32; i++) {
            pad[i] = (byte) Integer.parseInt(hex.substring(2 * i, 2 * i + 2), 16);
        }
        System.arraycopy(secret, 0, user, 0, 4);
        System.arraycopy(pad, 0, user, 4, 28);
        byte[] id = "AndroDos fixture".getBytes("US-ASCII"), allowed = {-4, -1, -1, -1};
        // The standard handler's first revision (40-bit RC4), the shortest to write.
        byte[] owner = rc4(java.util.Arrays.copyOf(md5(user), 5), user);
        byte[] key = java.util.Arrays.copyOf(md5(user, owner, allowed, id), 5);
        String content = "0 0 1 rg 0 0 200 300 re f";
        String locked = new String(rc4(java.util.Arrays.copyOf(md5(key, new byte[] {4, 0, 0, 0, 0}), 10),
                content.getBytes("US-ASCII")), "ISO-8859-1");
        File file = write(context, "locked.pdf", new String[] {
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 300] /Contents 4 0 R >>",
            "<< /Length " + content.length() + " >>\nstream\n" + locked + "\nendstream",
            "<< /Filter /Standard /V 1 /R 2 /O <" + hex(owner) + "> /U <" + hex(rc4(key, pad)) + "> /P -4 >>"},
            " /Encrypt 5 0 R /ID [<" + hex(id) + "> <" + hex(id) + ">]");
        for (String wrong : new String[] {null, "4321"}) {
            ParcelFileDescriptor input = ParcelFileDescriptor.open(file, ParcelFileDescriptor.MODE_READ_ONLY);
            try {
                (wrong == null ? new PdfRenderer(input) : new PdfRenderer(input,
                        new android.graphics.pdf.LoadParams.Builder().setPassword(wrong).build())).close();
                return "opened with " + wrong;
            } catch (SecurityException expected) {
                input.close();
            }
        }
        PdfRenderer renderer = new PdfRenderer(ParcelFileDescriptor.open(file, ParcelFileDescriptor.MODE_READ_ONLY),
                new android.graphics.pdf.LoadParams.Builder().setPassword("1234").build());
        PdfRenderer.Page page = renderer.openPage(0);
        Bitmap bitmap = white(200, 300);
        page.render(bitmap, null, null, PdfRenderer.Page.RENDER_MODE_FOR_DISPLAY);
        page.close();
        renderer.close();
        String wrong = expect(bitmap, 100, 100, Color.BLUE);
        return wrong.isEmpty() ? null : wrong;
    }

    private static byte[] md5(byte[]... parts) throws Exception {
        java.security.MessageDigest digest = java.security.MessageDigest.getInstance("MD5");
        for (byte[] part : parts) {
            digest.update(part);
        }
        return digest.digest();
    }

    /** RC4, which is its own reverse. */
    private static byte[] rc4(byte[] key, byte[] text) {
        int[] box = new int[256];
        for (int i = 0; i < 256; i++) {
            box[i] = i;
        }
        for (int i = 0, j = 0; i < 256; i++) {
            j = (j + box[i] + (key[i % key.length] & 255)) & 255;
            int swap = box[i];
            box[i] = box[j];
            box[j] = swap;
        }
        byte[] out = new byte[text.length];
        for (int n = 0, i = 0, j = 0; n < text.length; n++) {
            i = (i + 1) & 255;
            j = (j + box[i]) & 255;
            int swap = box[i];
            box[i] = box[j];
            box[j] = swap;
            out[n] = (byte) (text[n] ^ box[(box[i] + box[j]) & 255]);
        }
        return out;
    }

    private static String hex(byte[] bytes) {
        StringBuilder text = new StringBuilder();
        for (byte b : bytes) {
            text.append(String.format(java.util.Locale.ROOT, "%02x", b & 255));
        }
        return text.toString();
    }

    /** An image of 1.6 thousand million points, nearly all missing: the page shows without it, or in part. */
    static String large(Context context) throws Exception {
        String content = "1 0 0 rg 0 0 100 150 re f q 100 0 0 150 100 150 cm /I1 Do Q";
        File file = write(context, "large.pdf", new String[] {
            "<< /Type /Catalog /Pages 2 0 R >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 300] /Contents 4 0 R"
                + " /Resources << /XObject << /I1 5 0 R >> >> >>",
            "<< /Length " + content.length() + " >>\nstream\n" + content + "\nendstream",
            "<< /Type /XObject /Subtype /Image /Width 40000 /Height 40000 /ColorSpace /DeviceRGB"
                + " /BitsPerComponent 8 /Length 6 >>\nstream\nabcdef\nendstream"});
        PdfRenderer renderer = new PdfRenderer(ParcelFileDescriptor.open(file, ParcelFileDescriptor.MODE_READ_ONLY));
        PdfRenderer.Page page = renderer.openPage(0);
        Bitmap bitmap = white(200, 300);
        page.render(bitmap, null, null, PdfRenderer.Page.RENDER_MODE_FOR_DISPLAY);
        page.close();
        renderer.close();
        String wrong = expect(bitmap, 50, 225, Color.RED) + expect(bitmap, 150, 225, Color.WHITE);
        return wrong.isEmpty() ? null : wrong;
    }

    /** PdfRenderer writes the document it has open to another file (Android 15). */
    static String save(Context context) throws Exception {
        File from = new File(context.getCacheDir(), "drawn.pdf");
        File to = new File(context.getCacheDir(), "saved.pdf");
        PdfRenderer renderer = new PdfRenderer(ParcelFileDescriptor.open(from, ParcelFileDescriptor.MODE_READ_ONLY));
        renderer.write(ParcelFileDescriptor.open(to, ParcelFileDescriptor.MODE_READ_WRITE
                | ParcelFileDescriptor.MODE_CREATE | ParcelFileDescriptor.MODE_TRUNCATE), true);
        renderer.close();
        renderer = new PdfRenderer(ParcelFileDescriptor.open(to, ParcelFileDescriptor.MODE_READ_ONLY));
        int pages = renderer.getPageCount();
        renderer.close();
        // Both files are free again.
        return pages == 2 && to.delete() && from.delete() ? null : pages + " pages, " + to.exists() + " " + from.exists();
    }

    /**
     * The print spooler's class, hidden from apps (PdfEditor): a page taken
     * out, another shifted, and the document written. Runs first: the class
     * finds the PDF library by itself.
     */
    static String edit(Context context) throws Exception {
        File from = draw(context);
        File to = new File(context.getCacheDir(), "edited.pdf");
        Class<?> type = Class.forName("android.graphics.pdf.PdfEditor");
        Object editor = type.getConstructor(ParcelFileDescriptor.class)
                .newInstance(ParcelFileDescriptor.open(from, ParcelFileDescriptor.MODE_READ_ONLY));
        type.getMethod("removePage", int.class).invoke(editor, 0);
        Matrix shift = new Matrix();
        shift.setTranslate(50, 0);
        type.getMethod("setTransformAndClip", int.class, Matrix.class, android.graphics.Rect.class)
                .invoke(editor, 0, shift, null);
        type.getMethod("write", ParcelFileDescriptor.class).invoke(editor,
                ParcelFileDescriptor.open(to, ParcelFileDescriptor.MODE_READ_WRITE | ParcelFileDescriptor.MODE_CREATE));
        type.getMethod("close").invoke(editor);
        PdfRenderer renderer = new PdfRenderer(ParcelFileDescriptor.open(to, ParcelFileDescriptor.MODE_READ_ONLY));
        try {
            if (renderer.getPageCount() != 1) {
                return renderer.getPageCount() + " pages";
            }
            PdfRenderer.Page page = renderer.openPage(0);
            Bitmap bitmap = white(200, 300);
            page.render(bitmap, null, null, PdfRenderer.Page.RENDER_MODE_FOR_DISPLAY);
            page.close();
            String wrong = expect(bitmap, 25, 50, Color.WHITE) + expect(bitmap, 125, 50, Color.BLUE);
            return wrong.isEmpty() ? null : wrong;
        } finally {
            renderer.close();
            if (!to.delete()) {
                return "the edited file is still open";
            }
        }
    }

    private static Bitmap white(int width, int height) {
        Bitmap bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
        new Canvas(bitmap).drawColor(Color.WHITE);
        return bitmap;
    }

    private static String expect(Bitmap bitmap, int x, int y, int color) {
        int found = bitmap.getPixel(x, y);
        return found == color ? "" : " " + x + "," + y + "=" + Integer.toHexString(found);
    }

    private static byte[] read(File file) throws IOException {
        FileInputStream in = new FileInputStream(file);
        byte[] bytes = new byte[(int) file.length()];
        int count = 0;
        while (count < bytes.length) {
            count += in.read(bytes, count, bytes.length - count);
        }
        in.close();
        return bytes;
    }

    /** A PDF file of these objects, numbered from 1. */
    private static File write(Context context, String name, String[] objects) throws IOException {
        return write(context, name, objects, "");
    }

    private static File write(Context context, String name, String[] objects, String trailer) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        out.write("%PDF-1.7\n".getBytes("US-ASCII"));
        List<Integer> offsets = new ArrayList<>();
        for (int i = 0; i < objects.length; i++) {
            offsets.add(out.size());
            out.write(((i + 1) + " 0 obj\n" + objects[i] + "\nendobj\n").getBytes("ISO-8859-1"));
        }
        StringBuilder table = new StringBuilder("xref\n0 " + (objects.length + 1) + "\n0000000000 65535 f \n");
        for (int offset : offsets) {
            table.append(String.format(java.util.Locale.ROOT, "%010d 00000 n \n", offset));
        }
        table.append("trailer\n<< /Size " + (objects.length + 1) + " /Root 1 0 R" + trailer + " >>\nstartxref\n" + out.size() + "\n%%EOF\n");
        out.write(table.toString().getBytes("US-ASCII"));
        File file = new File(context.getCacheDir(), name);
        FileOutputStream stream = new FileOutputStream(file);
        out.writeTo(stream);
        stream.close();
        return file;
    }
}
