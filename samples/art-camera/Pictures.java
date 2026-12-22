// SPDX-License-Identifier: Apache-2.0
package com.androdos.camerafixture;

import android.graphics.Bitmap;
import android.media.Image;

/**
 * The test camera's picture (engine/src/camera_frame.h test_picture): red and
 * green above blue and white, a black square on the middle line. Read as four
 * letters, the middle of each quarter from the top left: "RGBW". The front
 * camera's preview, which only the script reads, is mirrored: "GRWB".
 */
final class Pictures {
    static final String STRAIGHT = "RGBW";

    private Pictures() {}

    private static char letter(int r, int g, int b) {
        if (r > 170 && g > 170 && b > 170) {
            return 'W';
        }
        if (r < 80 && g < 80 && b < 80) {
            return 'K';
        }
        return r > 170 && g < 90 && b < 90 ? 'R' : g > 170 && r < 90 && b < 90 ? 'G' : b > 170 && r < 90 && g < 90 ? 'B' : '?';
    }

    /** BT.601 with the full range, as JPEG and Android's camera use it. */
    private static char letter(byte luma, byte blue, byte red) {
        double y = luma & 255;
        double u = (blue & 255) - 128;
        double v = (red & 255) - 128;
        return letter((int) (y + 1.402 * v), (int) (y - 0.344 * u - 0.714 * v), (int) (y + 1.772 * u));
    }

    static String read(Bitmap bitmap) {
        StringBuilder text = new StringBuilder();
        for (int i = 0; i < 4; i++) {
            int color = bitmap.getPixel(bitmap.getWidth() * (1 + 2 * (i % 2)) / 4, bitmap.getHeight() * (1 + 2 * (i / 2)) / 4);
            text.append(letter(color >> 16 & 255, color >> 8 & 255, color & 255));
        }
        return text.toString();
    }

    /** Whether NV21 pixels, or an image's luma, have no light at all. */
    static boolean black(byte[] nv21) {
        for (int i = 0; i < nv21.length * 2 / 3; i += 97) {
            if (nv21[i] != 0) {
                return false;
            }
        }
        return true;
    }

    static boolean black(Image image) {
        for (int y = 8; y < image.getHeight(); y += 40) {
            for (int x = 8; x < image.getWidth(); x += 40) {
                if (at(image.getPlanes()[0], x, y) != 0) {
                    return false;
                }
            }
        }
        return true;
    }

    /** NV21 as a preview callback gets it. */
    static String read(byte[] nv21, int width, int height) {
        StringBuilder text = new StringBuilder();
        for (int i = 0; i < 4; i++) {
            int x = width * (1 + 2 * (i % 2)) / 4;
            int y = height * (1 + 2 * (i / 2)) / 4;
            int chroma = width * height + y / 2 * width + x / 2 * 2;
            text.append(letter(nv21[y * width + x], nv21[chroma + 1], nv21[chroma]));
        }
        return text.toString();
    }

    /** The planes of a YUV_420_888 image, whatever their strides. */
    static String read(Image image) {
        Image.Plane[] planes = image.getPlanes();
        StringBuilder text = new StringBuilder();
        for (int i = 0; i < 4; i++) {
            int x = image.getWidth() * (1 + 2 * (i % 2)) / 4;
            int y = image.getHeight() * (1 + 2 * (i / 2)) / 4;
            text.append(letter(at(planes[0], x, y), at(planes[1], x / 2, y / 2), at(planes[2], x / 2, y / 2)));
        }
        return text.toString();
    }

    private static byte at(Image.Plane plane, int x, int y) {
        return plane.getBuffer().get(y * plane.getRowStride() + x * plane.getPixelStride());
    }

    /** Where the black square is on the middle line, or -1. */
    static int square(byte[] nv21, int width, int height) {
        int first = -1;
        int count = 0;
        for (int x = 0; x < width; x++) {
            if ((nv21[(height / 2 - 1) * width + x] & 255) < 24) {
                first = first < 0 ? x : first;
                count++;
            }
        }
        return count >= height / 16 ? first : -1;
    }
}
