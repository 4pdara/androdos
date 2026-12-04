package com.androdos.resourcefixture;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import java.io.ByteArrayOutputStream;
import java.nio.ByteBuffer;

/** Original managed raster APIs in a signed APK. No Window or lifecycle claim. */
public final class CanvasProbe {
    private static void check(boolean okay) {
        if (!okay) throw new AssertionError("Original Bitmap/Canvas mismatch");
    }
    public static byte[] run(int red,int blue,int offset) {
        Bitmap bitmap=Bitmap.createBitmap(32,32,Bitmap.Config.ARGB_8888);
        bitmap.setDensity(Bitmap.DENSITY_NONE);
        Canvas canvas=new Canvas(bitmap);
        check(canvas.getWidth()==32 && canvas.getHeight()==32 && !canvas.isHardwareAccelerated());
        Paint paint=new Paint(0);
        canvas.drawColor(0xffffffff);
        paint.setColor(red);canvas.drawRect(4,4,12,12,paint);
        check(bitmap.getPixel(5,5)==red && bitmap.getPixel(0,0)==0xffffffff);
        int saved=canvas.save();canvas.translate(offset,0);check(canvas.clipRect(0,0,4,4));
        paint.setColor(blue);canvas.drawRect(0,0,8,8,paint);canvas.restoreToCount(saved);
        check(bitmap.getPixel(offset+1,1)==blue && bitmap.getPixel(offset+5,1)==0xffffffff);
        paint.setColor(0x80000000);canvas.drawRect(24,24,28,28,paint);
        check(bitmap.getPixel(25,25)==0xff7f7f7f);
        int[] pixels=new int[1024];bitmap.getPixels(pixels,0,32,0,0,32,32);
        for(int y=0;y<32;y++)for(int x=0;x<32;x++) {
            int expected=0xffffffff;
            if(x>=4 && x<12 && y>=4 && y<12)expected=red;
            if(x>=offset && x<offset+4 && y<4)expected=blue;
            if(x>=24 && x<28 && y>=24 && y<28)expected=0xff7f7f7f;
            check(pixels[y*32+x]==expected);
        }
        Bitmap copy=bitmap.copy(Bitmap.Config.ARGB_8888,true);check(copy!=null && copy.sameAs(bitmap));
        copy.setPixel(0,0,red);check(copy.getPixel(0,0)==red && bitmap.getPixel(0,0)==0xffffffff);
        ByteBuffer raw=ByteBuffer.allocateDirect(bitmap.getByteCount());bitmap.copyPixelsToBuffer(raw);raw.rewind();
        copy.copyPixelsFromBuffer(raw);check(copy.sameAs(bitmap));copy.recycle();check(copy.isRecycled());
        boolean rejected=false;
        try { bitmap.getPixel(-1,0); }catch(IllegalArgumentException expected) { rejected=true; }
        check(rejected);rejected=false;
        try { copy.getPixel(0,0); }catch(IllegalStateException expected) { rejected=true; }
        check(rejected);
        ByteArrayOutputStream png=new ByteArrayOutputStream();
        check(bitmap.compress(Bitmap.CompressFormat.PNG,100,png));
        byte[] encoded=png.toByteArray();check(encoded.length>32 && encoded.length<16384);
        check(encoded[0]==(byte)137 && encoded[1]==80 && encoded[2]==78 && encoded[3]==71);
        canvas.setBitmap(null);bitmap.recycle();return encoded;
    }
}
