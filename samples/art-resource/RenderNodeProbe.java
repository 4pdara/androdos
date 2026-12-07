package com.androdos.resourcefixture;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RecordingCanvas;
import android.graphics.RenderNode;

/**
 * RenderNode recording through the original RecordingCanvas JNI, as Jetpack
 * Compose records its graphics layers (GraphicsLayerV29) even in a software
 * window. A software Canvas refuses drawRenderNode (Android behavior), so
 * Compose draws the same layer content directly on it; this probe does the
 * same. The native canvas check (canvas_check.cpp) draws a node recorded here
 * with HWUI's RenderNodeDrawable into a Skia raster canvas.
 */
public final class RenderNodeProbe {
    private static void check(boolean okay, String what) {
        if (!okay) throw new AssertionError("RenderNode: " + what);
    }

    /** The layer content: one filled rectangle on a 32x32 node. */
    private static void content(Canvas canvas, int color) {
        Paint paint = new Paint(0);
        paint.setColor(color);
        canvas.drawRect(4, 4, 12, 12, paint);
    }

    /** beginRecording, drawRect, endRecording; the node then has a display list. */
    public static RenderNode record(int color) {
        RenderNode node = new RenderNode("AndroDosProbe");
        check(node.setPosition(0, 0, 32, 32), "setPosition");
        check(!node.hasDisplayList(), "display list before recording");
        RecordingCanvas canvas = node.beginRecording();
        check(canvas.isHardwareAccelerated() && canvas.getWidth() == 32 && canvas.getHeight() == 32, "recording canvas");
        content(canvas, color);
        node.endRecording();
        check(node.hasDisplayList(), "no display list after endRecording");
        return node;
    }

    /** The exact result the product run requires (rendernode.txt). */
    public static String run() {
        final int red = 0xffd92531;
        RenderNode node = record(red);
        StringBuilder result = new StringBuilder("recorded=").append(node.hasDisplayList());
        // A second recording reuses the pooled RecordingCanvas (nResetDisplayListCanvas).
        RecordingCanvas again = node.beginRecording(32, 32);
        content(again, red);
        node.endRecording();
        result.append(" rerecorded=").append(node.hasDisplayList());
        // A parent node drawing the child node (nDrawRenderNode).
        RenderNode parent = new RenderNode("AndroDosParent");
        parent.setPosition(0, 0, 32, 32);
        RecordingCanvas outer = parent.beginRecording();
        outer.drawRenderNode(node);
        parent.endRecording();
        result.append(" nested=").append(parent.hasDisplayList());
        // Software rendering: Android's Canvas refuses a RenderNode, so the
        // layer content is drawn on the software canvas itself (Compose's path).
        Bitmap bitmap = Bitmap.createBitmap(32, 32, Bitmap.Config.ARGB_8888);
        Canvas software = new Canvas(bitmap);
        software.drawColor(0xffffffff);
        String refused = "no";
        try {
            software.drawRenderNode(node);
        } catch (IllegalArgumentException expected) {
            refused = "yes";
        }
        result.append(" software-refused=").append(refused);
        if (!software.isHardwareAccelerated()) content(software, red);
        int[] pixels = new int[32 * 32];
        bitmap.getPixels(pixels, 0, 32, 0, 0, 32, 32);
        int inside = 0, outside = 0;
        for (int y = 0; y < 32; y++) {
            for (int x = 0; x < 32; x++) {
                boolean in = x >= 4 && x < 12 && y >= 4 && y < 12;
                int expected = in ? red : 0xffffffff;
                if (pixels[y * 32 + x] == expected) {
                    if (in) inside++; else outside++;
                }
            }
        }
        result.append(" pixels=").append(inside).append('+').append(outside);
        bitmap.recycle();
        parent.discardDisplayList();
        node.discardDisplayList();
        result.append(" discarded=").append(!node.hasDisplayList() && !parent.hasDisplayList());
        return result.toString();
    }
}
