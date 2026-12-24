// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.renderscript.Allocation;
import android.renderscript.AllocationAdapter;
import android.renderscript.Element;
import android.renderscript.FieldPacker;
import android.renderscript.Int2;
import android.renderscript.RSInvalidStateException;
import android.renderscript.RSRuntimeException;
import android.renderscript.RenderScript;
import android.renderscript.Script;
import android.renderscript.ScriptC;
import android.renderscript.ScriptGroup;
import android.renderscript.ScriptIntrinsic3DLUT;
import android.renderscript.ScriptIntrinsicBlend;
import android.renderscript.ScriptIntrinsicBlur;
import android.renderscript.ScriptIntrinsicColorMatrix;
import android.renderscript.ScriptIntrinsicConvolve3x3;
import android.renderscript.ScriptIntrinsicConvolve5x5;
import android.renderscript.ScriptIntrinsicHistogram;
import android.renderscript.ScriptIntrinsicLUT;
import android.renderscript.ScriptIntrinsicResize;
import android.renderscript.ScriptIntrinsicYuvToRGB;
import android.renderscript.Type;

import java.nio.ByteBuffer;
import java.util.Arrays;
import java.util.concurrent.LinkedBlockingQueue;
import java.util.concurrent.TimeUnit;

/** RenderScript as apps use it (art/framework/RENDERSCRIPT-HOST.md): what is wrong, or null. */
@SuppressWarnings("deprecation")
final class Scripts {
    private static final int WIDTH = 61, HEIGHT = 47;  // no multiple of the 4 cells that a row of 16 bytes has

    private Scripts() {
    }

    static String run(Context context) throws Exception {
        RenderScript rs = RenderScript.create(context);
        StringBuilder wrong = new StringBuilder();
        note(wrong, "blur", blur(rs));
        note(wrong, "colours", colours(rs));
        note(wrong, "cells", cells(rs));
        note(wrong, "tables", tables(rs));
        note(wrong, "video", video(rs));
        note(wrong, "groups", groups(rs));
        note(wrong, "messages", messages(rs));
        note(wrong, "refused", refused(rs));
        Allocation left = Allocation.createSized(rs, Element.U8(rs), 16);
        rs.destroy();  // the process keeps this context for the next create()
        if (RenderScript.create(context) != rs) {
            wrong.append("another context; ");
        }
        RenderScript.releaseAllContexts();
        try {
            left.copyFrom(new byte[16]);
            wrong.append("an allocation outlives its context; ");
        } catch (RSInvalidStateException expected) {
            // as on a device
        }
        for (int i = 0; i < 20; i++) {  // the message thread of each must end
            RenderScript.create(context);
            RenderScript.releaseAllContexts();
        }
        return wrong.length() == 0 ? null : wrong.toString();
    }

    private static void note(StringBuilder wrong, String name, String what) {
        if (what != null) {
            wrong.append(name).append(": ").append(what).append("; ");
        }
    }

    private static int[] picture() {
        int[] pixels = new int[WIDTH * HEIGHT];
        for (int y = 0; y < HEIGHT; y++) {
            for (int x = 0; x < WIDTH; x++) {
                pixels[y * WIDTH + x] = x > 20 && x < 35 && y > 12 && y < 30 ? Color.WHITE : Color.rgb(x * 4, y * 5, (x * 37 + y * 91) & 255);
            }
        }
        return pixels;
    }

    private static Bitmap bitmap(int[] pixels, int width, int height) {
        Bitmap bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
        bitmap.setPixels(pixels, 0, width, 0, 0, width, height);
        return bitmap;
    }

    private static int[] pixels(Bitmap bitmap) {
        int[] pixels = new int[bitmap.getWidth() * bitmap.getHeight()];
        bitmap.getPixels(pixels, 0, bitmap.getWidth(), 0, 0, bitmap.getWidth(), bitmap.getHeight());
        return pixels;
    }

    private static int channel(int pixel, int c) {  // red, green, blue, alpha
        return pixel >> (c == 3 ? 24 : 16 - 8 * c) & 255;
    }

    /** null when no channel of a pixel is further than `far` from the other's. */
    private static String near(int[] got, int[] want, int far) {
        for (int i = 0; i < want.length; i++) {
            for (int c = 0; c < 4; c++) {
                if (Math.abs(channel(got[i], c) - channel(want[i], c)) > far) {
                    return "pixel " + i % WIDTH + "," + i / WIDTH + " is " + Integer.toHexString(got[i]) + ", not " + Integer.toHexString(want[i]);
                }
            }
        }
        return null;
    }

    /** The Gaussian itself, in floating point. */
    private static int[] gaussian(int[] pixels, float radius) {
        int reach = (int) Math.ceil(radius);
        double sigma = 0.4 * radius + 0.6, total = 0;
        double[] weight = new double[2 * reach + 1];
        for (int i = -reach; i <= reach; i++) {
            total += weight[i + reach] = Math.exp(-i * i / (2 * sigma * sigma));
        }
        double[][] down = new double[4][pixels.length];
        int[] made = new int[pixels.length];
        for (int turn = 0; turn < 2; turn++) {
            for (int y = 0; y < HEIGHT; y++) {
                for (int x = 0; x < WIDTH; x++) {
                    int pixel = 0;
                    for (int c = 0; c < 4; c++) {
                        double sum = 0;
                        for (int i = -reach; i <= reach; i++) {
                            sum += weight[i + reach] / total * (turn == 0 ? channel(pixels[Math.max(0, Math.min(HEIGHT - 1, y + i)) * WIDTH + x], c)
                                    : down[c][y * WIDTH + Math.max(0, Math.min(WIDTH - 1, x + i))]);
                        }
                        if (turn == 0) {
                            down[c][y * WIDTH + x] = sum;
                        }
                        pixel |= (int) Math.round(sum) << (c == 3 ? 24 : 16 - 8 * c);
                    }
                    made[y * WIDTH + x] = pixel;
                }
            }
        }
        return made;
    }

    /** As the blur libraries do it. */
    private static String blur(RenderScript rs) {
        int[] before = picture();
        Bitmap bitmap = bitmap(before, WIDTH, HEIGHT);
        for (float radius : new float[] {1.5f, 8, 25}) {
            Allocation input = Allocation.createFromBitmap(rs, bitmap, Allocation.MipmapControl.MIPMAP_NONE, Allocation.USAGE_SCRIPT);
            Allocation output = Allocation.createTyped(rs, input.getType());
            ScriptIntrinsicBlur script = ScriptIntrinsicBlur.create(rs, Element.U8_4(rs));
            script.setRadius(radius);
            script.setInput(input);
            script.forEach(output);
            Bitmap made = Bitmap.createBitmap(WIDTH, HEIGHT, Bitmap.Config.ARGB_8888);
            output.copyTo(made);
            String wrong = near(pixels(made), gaussian(before, radius), 1);
            for (int pixel : pixels(made)) {
                if (Color.alpha(pixel) != 255) {
                    wrong = "an opaque picture became transparent";
                }
            }
            if (wrong != null) {
                return "radius " + radius + ", " + wrong;
            }
            // A part of the output only.
            byte[] all = new byte[WIDTH * HEIGHT * 4], part = new byte[all.length];
            output.copyTo(all);
            output.copyFrom(part);
            script.forEach(output, new Script.LaunchOptions().setX(5, 20).setY(7, 9));
            output.copyTo(part);
            for (int i = 0; i < part.length; i++) {
                int x = i / 4 % WIDTH, y = i / 4 / WIDTH;
                if (part[i] != (x >= 5 && x < 20 && y >= 7 && y < 9 ? all[i] : 0)) {
                    return "radius " + radius + ", the part at " + x + "," + y;
                }
            }
            script.destroy();
            input.destroy();
            output.destroy();
        }
        // One channel, into the memory of the bitmap itself (USAGE_SHARED).
        Bitmap mask = Bitmap.createBitmap(64, 8, Bitmap.Config.ALPHA_8);
        mask.eraseColor(Color.argb(200, 0, 0, 0));
        Allocation shared = Allocation.createFromBitmap(rs, mask), made = Allocation.createTyped(rs, shared.getType());
        ScriptIntrinsicBlur script = ScriptIntrinsicBlur.create(rs, Element.U8(rs));
        script.setInput(shared);
        script.forEach(made);
        byte[] bytes = new byte[64 * 8];
        made.copyTo(bytes);
        for (byte b : bytes) {
            if (b != (byte) 200) {
                return "an even mask of 200 became " + (b & 255);
            }
        }
        return null;
    }

    private static String colours(RenderScript rs) {
        int[] before = picture();
        Bitmap bitmap = bitmap(before, WIDTH, HEIGHT);
        Allocation both = Allocation.createFromBitmap(rs, bitmap);
        ScriptIntrinsicColorMatrix grey = ScriptIntrinsicColorMatrix.create(rs);
        grey.setGreyscale();
        grey.forEach(both, both);
        both.copyTo(bitmap);
        int[] want = new int[before.length];
        for (int i = 0; i < before.length; i++) {
            int v = Color.red(before[i]) * 77 + Color.green(before[i]) * 150 + Color.blue(before[i]) * 29 >> 8;
            want[i] = Color.rgb(v, v, v);
        }
        String wrong = near(pixels(bitmap), want, 0);
        if (wrong != null) {
            return "greyscale, " + wrong;
        }
        // Half of red over green: 128 + 127 * (255 - 128) / 255.
        Allocation top = Allocation.createSized(rs, Element.U8_4(rs), 5), under = Allocation.createSized(rs, Element.U8_4(rs), 5);
        byte[] red = new byte[20], green = new byte[20], got = new byte[20];
        for (int i = 0; i < 20; i += 4) {
            red[i] = red[i + 3] = (byte) 128;
            green[i + 1] = green[i + 3] = (byte) 255;
        }
        top.copyFrom(red);
        under.copyFrom(green);
        ScriptIntrinsicBlend blend = ScriptIntrinsicBlend.create(rs, Element.U8_4(rs));
        blend.forEachSrcOver(top, under);
        under.copyTo(got);
        if ((got[16] & 255) != 128 || (got[17] & 255) != 127 || got[18] != 0 || (got[19] & 255) != 255) {
            return "source over " + Arrays.toString(got);
        }
        blend.forEachSubtract(top, under);
        under.copyTo(got);
        return got[16] == 0 && (got[17] & 255) == 127 && (got[19] & 255) == 127 ? null : "subtract " + Arrays.toString(got);
    }

    private static String cells(RenderScript rs) {
        Allocation numbers = Allocation.createTyped(rs, new Type.Builder(rs, Element.F32_3(rs)).setX(5).setY(3).create());
        numbers.setAutoPadding(true);
        float[] three = new float[45], back = new float[45];
        for (int i = 0; i < three.length; i++) {
            three[i] = i;
        }
        numbers.copyFrom(three);
        numbers.copyTo(back);
        if (!Arrays.equals(three, back)) {
            return "vectors of three " + Arrays.toString(back);
        }
        float[] range = new float[6];
        numbers.copy2DRangeTo(3, 1, 2, 1, range);
        if (!Arrays.equals(range, new float[] {24, 25, 26, 27, 28, 29})) {
            return "a range " + Arrays.toString(range);
        }
        Type cube = new Type.Builder(rs, Element.I16(rs)).setX(3).setY(4).setZ(5).create();
        Allocation one = Allocation.createTyped(rs, cube), two = Allocation.createTyped(rs, cube);
        short[] values = new short[60], other = new short[60];
        for (int i = 0; i < 60; i++) {
            values[i] = (short) (i * 7 - 100);
        }
        one.copyFrom(values);
        two.copy3DRangeFrom(1, 1, 1, 2, 3, 4, one, 0, 0, 0);
        two.copyTo(other);
        if (other[0] != 0 || other[12 + 3 + 1] != values[0] || other[59] != values[36 + 6 + 1] || two.getBytesSize() != 120 || two.getType().getZ() != 5) {
            return "a cube " + Arrays.toString(other);
        }
        Element pair = new Element.Builder(rs).add(Element.F32(rs), "f").add(Element.I32_2(rs), "i").create();
        if (pair.getBytesSize() != 12 || pair.getSubElementCount() != 2 || !"i".equals(pair.getSubElementName(1)) || !Element.RGBA_8888(rs).equals(Element.createPixel(rs, Element.DataType.UNSIGNED_8, Element.DataKind.PIXEL_RGBA))) {
            return "an element";
        }
        Allocation line = Allocation.createSized(rs, pair, 4);
        FieldPacker field = new FieldPacker(8);
        field.addI32(new Int2(6, 7));
        line.setFromFieldPacker(2, 1, field);
        byte[] raw = new byte[48];
        line.copy1DRangeToUnchecked(0, 4, raw);
        if (raw[2 * 12 + 4] != 6 || raw[2 * 12 + 8] != 7) {
            return "a field " + Arrays.toString(raw);
        }
        Allocation bytes = Allocation.createTyped(rs, Type.createXY(rs, Element.U8(rs), 21, 3));
        ByteBuffer direct = bytes.getByteBuffer();
        direct.put((int) bytes.getStride() * 2 + 20, (byte) 9);
        byte[] plain = new byte[63];
        bytes.copyTo(plain);
        if (plain[62] != 9 || bytes.getStride() != 32) {
            return "a direct buffer";
        }
        Bitmap small = Bitmap.createBitmap(4, 4, Bitmap.Config.RGB_565);
        small.eraseColor(Color.RED);
        Allocation levels = Allocation.createFromBitmap(rs, small, Allocation.MipmapControl.MIPMAP_FULL, Allocation.USAGE_SCRIPT);
        AllocationAdapter last = AllocationAdapter.createTyped(rs, levels, Type.createX(rs, levels.getElement(), 1));
        last.setLOD(2);
        small = Bitmap.createBitmap(1, 1, Bitmap.Config.RGB_565);
        last.copyTo(small);
        return small.getPixel(0, 0) == Color.RED ? null : "mipmaps " + Integer.toHexString(small.getPixel(0, 0));
    }

    private static String tables(RenderScript rs) {
        Allocation in = Allocation.createTyped(rs, Type.createXY(rs, Element.RGBA_8888(rs), 256, 2)), out = Allocation.createTyped(rs, in.getType());
        byte[] ramp = new byte[2048], got = new byte[2048];
        for (int i = 0; i < 2048; i++) {
            ramp[i] = (byte) (i / 4 + i % 4 * 10);
        }
        in.copyFrom(ramp);
        ScriptIntrinsicLUT lut = ScriptIntrinsicLUT.create(rs, Element.U8_4(rs));
        for (int i = 0; i < 256; i++) {
            lut.setRed(i, 255 - i);
        }
        lut.forEach(in, out);
        out.copyTo(got);
        for (int i = 0; i < 2048; i++) {
            if (got[i] != (byte) (i % 4 == 0 ? 255 - (ramp[i] & 255) : ramp[i])) {
                return "look-up table at " + i;
            }
        }
        Allocation corners = Allocation.createTyped(rs, new Type.Builder(rs, Element.U8_4(rs)).setX(2).setY(2).setZ(2).create());
        byte[] cube = new byte[32];
        for (int i = 0; i < 8; i++) {  // red and blue change places
            cube[i * 4] = (byte) (i / 4 * 255);
            cube[i * 4 + 1] = (byte) (i / 2 % 2 * 255);
            cube[i * 4 + 2] = (byte) (i % 2 * 255);
        }
        corners.copyFrom(cube);
        ScriptIntrinsic3DLUT turned = ScriptIntrinsic3DLUT.create(rs, Element.U8_4(rs));
        turned.setLUT(corners);
        turned.forEach(in, out);
        out.copyTo(got);
        for (int i = 0; i < 2048; i++) {
            int want = ramp[i % 4 == 0 ? i + 2 : i % 4 == 2 ? i - 2 : i] & 255;
            if (Math.abs((got[i] & 255) - want) > (i % 4 == 3 ? 0 : 1)) {
                return "cube of colours at " + i + ": " + (got[i] & 255) + ", not " + want;
            }
        }
        ScriptIntrinsicHistogram histogram = ScriptIntrinsicHistogram.create(rs, Element.U8_4(rs));
        Allocation counts = Allocation.createSized(rs, Element.I32_4(rs), 256);
        histogram.setOutput(counts);
        histogram.forEach(in);
        histogram.forEach(in);  // each launch counts from zero
        int[] count = new int[1024];
        counts.copyTo(count);
        for (int c : count) {
            if (c != 2) {
                return "histogram " + Arrays.toString(count);
            }
        }
        return null;
    }

    private static String video(RenderScript rs) {
        // A camera's picture as apps give it: NV21 in a plain array.
        int width = 16, height = 8;
        byte[] nv21 = new byte[width * height * 3 / 2];
        Arrays.fill(nv21, 0, width * height, (byte) 82);
        for (int i = width * height; i < nv21.length; i += 2) {  // red
            nv21[i] = (byte) 240;
            nv21[i + 1] = (byte) 90;
        }
        Allocation in = Allocation.createSized(rs, Element.U8(rs), nv21.length), out = Allocation.createTyped(rs, Type.createXY(rs, Element.RGBA_8888(rs), width, height));
        in.copyFrom(nv21);
        ScriptIntrinsicYuvToRGB yuv = ScriptIntrinsicYuvToRGB.create(rs, Element.U8_4(rs));
        yuv.setInput(in);
        yuv.forEach(out);
        Bitmap picture = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
        out.copyTo(picture);
        int pixel = picture.getPixel(width - 1, height - 1);
        if (Color.red(pixel) < 250 || Color.green(pixel) > 5 || Color.blue(pixel) > 5 || Color.alpha(pixel) != 255) {
            return "YUV " + Integer.toHexString(pixel);
        }
        Allocation half = Allocation.createTyped(rs, Type.createXY(rs, Element.RGBA_8888(rs), width / 2, height / 2));
        ScriptIntrinsicResize resize = ScriptIntrinsicResize.create(rs);
        resize.setInput(out);
        resize.forEach_bicubic(half);
        byte[] cells = new byte[width * height];
        half.copyTo(cells);
        for (int i = 0; i < cells.length; i++) {
            if ((cells[i] & 255) != channel(pixel, i % 4)) {
                return "resize " + Arrays.toString(cells);
            }
        }
        return null;
    }

    private static String groups(RenderScript rs) {
        Bitmap bitmap = bitmap(picture(), WIDTH, HEIGHT);
        Allocation in = Allocation.createFromBitmap(rs, bitmap, Allocation.MipmapControl.MIPMAP_NONE, Allocation.USAGE_SCRIPT);
        Allocation between = Allocation.createTyped(rs, in.getType()), wanted = Allocation.createTyped(rs, in.getType()), made = Allocation.createTyped(rs, in.getType());
        ScriptIntrinsicConvolve3x3 sharpen = ScriptIntrinsicConvolve3x3.create(rs, Element.U8_4(rs));
        sharpen.setCoefficients(new float[] {0, -1, 0, -1, 5, -1, 0, -1, 0});
        ScriptIntrinsicColorMatrix grey = ScriptIntrinsicColorMatrix.create(rs);
        grey.setGreyscale();
        grey.forEach(in, between);
        sharpen.setInput(between);
        sharpen.forEach(wanted);
        byte[] want = new byte[WIDTH * HEIGHT * 4], got = new byte[want.length];
        wanted.copyTo(want);
        ScriptIntrinsicConvolve5x5 wide = ScriptIntrinsicConvolve5x5.create(rs, Element.U8_4(rs));
        wide.setCoefficients(new float[] {0, 0, 0, 0, 0, 0, 0, -1, 0, 0, 0, -1, 5, -1, 0, 0, 0, -1, 0, 0, 0, 0, 0, 0, 0});
        wide.setInput(between);
        wide.forEach(made);
        made.copyTo(got);
        if (!java.util.Arrays.equals(want, got)) {
            return "a 5x5 convolution with the same middle differs";
        }
        java.util.Arrays.fill(got, (byte) 0);
        made.copyFrom(got);
        sharpen.setInput(in);
        ScriptGroup group = new ScriptGroup.Builder(rs).addKernel(grey.getKernelID()).addKernel(sharpen.getKernelID())
                .addConnection(in.getType(), grey.getKernelID(), sharpen.getFieldID_Input()).create();
        group.setInput(grey.getKernelID(), in);
        group.setOutput(sharpen.getKernelID(), made);
        group.execute();
        made.copyTo(got);
        if (!Arrays.equals(want, got)) {
            return "a group is not its scripts";
        }
        ScriptGroup.Builder2 builder = new ScriptGroup.Builder2(rs);
        ScriptGroup.Input input = builder.addInput();
        ScriptGroup.Closure first = builder.addKernel(grey.getKernelID(), in.getType(), input);
        ScriptGroup.Closure second = builder.addKernel(sharpen.getKernelID(), in.getType(), new ScriptGroup.Binding(sharpen.getFieldID_Input(), first.getReturn()));
        ScriptGroup later = builder.create("androdos", second.getReturn());
        ((Allocation) later.execute(in)[0]).copyTo(got);
        return Arrays.equals(want, got) ? null : "a group of closures is not its scripts";
    }

    private static String messages(RenderScript rs) throws InterruptedException {
        LinkedBlockingQueue<String> heard = new LinkedBlockingQueue<>();
        rs.setMessageHandler(new RenderScript.RSMessageHandler() {
            @Override public void run() {
                heard.add(mID + " " + mLength + " " + mData[0] + " " + mData[19]);
            }
        });
        int[] sent = new int[20];
        sent[0] = 3;
        sent[19] = -4;
        rs.sendMessage(11, sent);
        String got = heard.poll(10, TimeUnit.SECONDS);
        if (!"11 80 3 -4".equals(got)) {
            return "a message is " + got;
        }
        rs.setErrorHandler(new RenderScript.RSErrorHandler() {
            @Override public void run() {
                heard.add(mErrorNum + " " + mErrorMessage);
            }
        });
        // Two sizes in one launch: an error to the app's handler, not the end of the app.
        ScriptIntrinsicColorMatrix.create(rs).forEach(Allocation.createSized(rs, Element.U8_4(rs), 4), Allocation.createSized(rs, Element.U8_4(rs), 5));
        got = heard.poll(10, TimeUnit.SECONDS);
        rs.setErrorHandler(null);
        rs.setMessageHandler(null);
        return got != null && got.contains("dimensions of input and output allocations do not match") ? null : "an error is " + got;
    }

    private static final class Compiled extends ScriptC {
        Compiled(RenderScript rs) {
            super(rs, "none", new byte[] {1, 2, 3, 4}, new byte[] {1, 2, 3, 4});
        }
    }

    /** What needs a compiler of scripts or a surface, as an exception that an app catches. */
    private static String refused(RenderScript rs) {
        try {
            new Compiled(rs);
            return "a compiled script";
        } catch (RSRuntimeException | UnsupportedOperationException expected) {
            // libraries go on with their own code
        }
        try {
            Allocation.createTyped(rs, Type.createXY(rs, Element.RGBA_8888(rs), 8, 8), Allocation.USAGE_IO_OUTPUT | Allocation.USAGE_SCRIPT);
            return "an allocation with a surface";
        } catch (RSRuntimeException expected) {
            return null;
        }
    }
}
