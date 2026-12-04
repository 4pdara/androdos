package com.androdos.resourcefixture;

import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.ImageDecoder;
import android.graphics.NinePatch;
import java.io.IOException;
import java.nio.ByteBuffer;

/** Original managed image decoding; no hardware decoder or display claim. */
public final class ImageProbe {
    private static void check(boolean okay) {
        if (!okay) throw new AssertionError("Original image decoder mismatch");
    }
    private static void pixels(Bitmap bitmap,int red,int blue) {
        check(bitmap!=null && bitmap.getWidth()==32 && bitmap.getHeight()==32);
        for(int y=0;y<32;y++)for(int x=0;x<32;x++) {
            int expected=0xffffffff;
            if(x>=4 && x<12 && y>=4 && y<12)expected=red;
            if(x>=16 && x<20 && y<4)expected=blue;
            if(x>=24 && x<28 && y>=24 && y<28)expected=0xff7f7f7f;
            check(bitmap.getPixel(x,y)==expected);
        }
        bitmap.recycle();
    }
    public static void run(byte[] encoded,int red,int blue) throws IOException {
        BitmapFactory.Options options=new BitmapFactory.Options();
        options.inJustDecodeBounds=true;
        check(BitmapFactory.decodeByteArray(encoded,0,encoded.length,options)==null);
        check(options.outWidth==32 && options.outHeight==32 && "image/png".equals(options.outMimeType));
        options.inJustDecodeBounds=false;options.inPreferredConfig=Bitmap.Config.ARGB_8888;
        options.inMutable=true;pixels(BitmapFactory.decodeByteArray(encoded,0,encoded.length,options),red,blue);
        options.inSampleSize=2;
        Bitmap sampled=BitmapFactory.decodeByteArray(encoded,0,encoded.length,options);
        check(sampled!=null && sampled.getWidth()==16 && sampled.getHeight()==16);sampled.recycle();
        ImageDecoder.OnHeaderDecodedListener software=new ImageDecoder.OnHeaderDecodedListener() {
            @Override public void onHeaderDecoded(ImageDecoder decoder,ImageDecoder.ImageInfo info,ImageDecoder.Source source) {
                check(info.getSize().getWidth()==32 && info.getSize().getHeight()==32);
                check("image/png".equals(info.getMimeType()));decoder.setAllocator(ImageDecoder.ALLOCATOR_SOFTWARE);
            }
        };
        pixels(ImageDecoder.decodeBitmap(ImageDecoder.createSource(ByteBuffer.wrap(encoded)),software),red,blue);
        ByteBuffer direct=ByteBuffer.allocateDirect(encoded.length);direct.put(encoded);direct.flip();
        pixels(ImageDecoder.decodeBitmap(ImageDecoder.createSource(direct),software),red,blue);
        byte[] bad={110,111,116,45,97,110,45,105,109,97,103,101};
        check(BitmapFactory.decodeByteArray(bad,0,bad.length)==null);
        boolean rejected=false;
        try { ImageDecoder.decodeBitmap(ImageDecoder.createSource(ByteBuffer.wrap(bad)),software); }
        catch(ImageDecoder.DecodeException expected) { rejected=true; }
        check(rejected && !NinePatch.isNinePatchChunk(new byte[4]));
        rejected=false;
        try { BitmapFactory.decodeByteArray(encoded,-1,encoded.length); }
        catch(ArrayIndexOutOfBoundsException expected) { rejected=true; }
        check(rejected);
    }
}
