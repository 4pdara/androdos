package com.androdos.resourcefixture;

import android.content.res.AssetManager;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.fonts.Font;
import android.graphics.fonts.FontFamily;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.ByteBuffer;
import java.util.HashMap;
import java.util.Map;

/** Real font builders and text APIs; platform JNI installs the resulting map. */
public final class FontProbe {
    /** How languages call themselves: a script each. */
    static final String[] LANGUAGES={"עברית","العربية","English","Français","Русский","Ελληνικά","Tiếng Việt","አማርኛ","ትግርኛ",
            "ไทย","Հայերեն","ქართული","हिन्दी","मराठी","नेपाली","ગુજરાતી","ਪੰਜਾਬੀ","தமிழ்","മലയാളം","বাংলা","অসমীয়া","తెలుగు","ಕನ್ನಡ","ଓଡ଼ିଆ",
            "සිංහල","ខ្មែរ","ລາວ","မြန်မာ","ދިވެހި","ᐃᓄᒃᑎᑐᑦ","ᏣᎳᎩ","ᠮᠣᠩᠭᠣᠯ","ܣܘܪܝܝܐ","ⵜⴰⵎⴰⵣⵉⵖⵜ","ߒߞߏ","𞤆𞤵𞤤𞤢𞤪","ꦧꦱꦗꦮ","ꆈꌠꉙ","བོད་སྐད་",
            "简体中文","繁體中文","日本語","ひらがな カタカナ","ㄅㄆㄇㄈ","한국어","اردو","فارسی","ئۇيغۇرچە","Azərbaycan","Oʻzbek","Қазақ","ⴰⴱ"};
    private static void check(boolean value) {
        if(!value)throw new AssertionError("Original font/text mismatch");
    }
    private static void check(boolean value,String detail) {
        if(!value)throw new AssertionError("Original font/text mismatch: "+detail);
    }
    private static Font load(AssetManager assets,String name) throws IOException {
        ByteArrayOutputStream bytes=new ByteArrayOutputStream();
        try(InputStream input=assets.open(name)) {
            byte[] block=new byte[4096];int count;
            while((count=input.read(block))!=-1) { bytes.write(block,0,count);check(bytes.size()<2*1024*1024); }
        }
        byte[] data=bytes.toByteArray();ByteBuffer direct=ByteBuffer.allocateDirect(data.length);
        direct.put(data);direct.flip();return new Font.Builder(direct).setWeight(400).setSlant(0).build();
    }
    public static Map<String,FontFamily[]> systemFamilies(AssetManager assets) throws IOException {
        Font latin=load(assets,"fonts/roboto/font.ttf");Font hebrew=load(assets,"fonts/notosanshebrew/font.ttf");
        check(latin.getStyle().getWeight()==400 && hebrew.getStyle().getWeight()==400);
        FontFamily first=new FontFamily.Builder(latin).build();FontFamily fallback=new FontFamily.Builder(hebrew).build();
        check(first.getSize()==1 && fallback.getSize()==1);
        Map<String,FontFamily[]> result=new HashMap<String,FontFamily[]>();
        result.put("sans-serif",new FontFamily[]{first,fallback});return result;
    }
    public static void systemFiles() throws IOException {
        java.io.File config=new java.io.File("/system/etc/./fonts.xml");
        check(config.isFile() && config.getCanonicalPath().equals("/system/etc/fonts.xml"),"system canonical config");
        byte[] xml=java.nio.file.Files.readAllBytes(config.toPath());
        check(new String(xml,"UTF-8").contains("androdos-system-sans"),"system XML bytes");
        java.nio.channels.SeekableByteChannel channel=java.nio.file.Files.newByteChannel(config.toPath());
        try {
            check(channel.size()==xml.length && channel.position()==0,"NIO initial size and offset");
            ByteBuffer direct=ByteBuffer.allocateDirect(7);check(channel.read(direct)==7 && channel.position()==7,"NIO direct read");
            direct.flip();for(int i=0;i<7;++i)check(direct.get()==xml[i],"NIO direct bytes");
            channel.position(3);ByteBuffer heap=ByteBuffer.allocate(5);check(channel.read(heap)==5 && channel.position()==8,"NIO seek read");
            for(int i=0;i<5;++i)check(heap.get(i)==xml[i+3],"NIO heap bytes");
            boolean denied=false;
            try {channel.write(ByteBuffer.allocate(1));}catch(java.nio.channels.NonWritableChannelException expected){denied=true;}
            check(denied && channel.position()==8,"NIO write rejection");
            channel.position(xml.length);check(channel.read(ByteBuffer.allocate(1))==-1,"NIO EOF");
            check(channel.read(ByteBuffer.allocate(0))==0,"NIO empty EOF read");
        } finally {channel.close();}
        boolean closed=false;
        try {channel.position();}catch(java.nio.channels.ClosedChannelException expected){closed=true;}
        check(closed && !channel.isOpen(),"NIO closed channel");
        boolean write=false;
        try {java.nio.file.Files.newByteChannel(config.toPath(),java.nio.file.StandardOpenOption.WRITE).close();}
        // The original provider (sun.nio.fs over libcore's open): the
        // AppContainer may not write /system, so Windows refuses (EACCES).
        catch(java.nio.file.AccessDeniedException expected){write=true;}
        check(write,"NIO write option rejected");
        // More opens than the native outstanding-descriptor quota: each close
        // must actually release its owned handle, not only mark Java state.
        for(int i=0;i<270;++i)try(java.nio.channels.SeekableByteChannel next=java.nio.file.Files.newByteChannel(config.toPath())) {
            check(next.read(ByteBuffer.allocate(1))==1,"NIO close/reopen ownership");
        }
        java.io.File font=new java.io.File("/system/fonts/../fonts/Roboto.ttf");
        check(font.isFile() && font.getCanonicalPath().equals("/system/fonts/Roboto.ttf"),"system canonical font");
        check(java.nio.file.Files.size(font.toPath())==488584,"system font size");
        try(InputStream input=new java.io.FileInputStream(font)) {
            check(input.read()==0 && input.read()==1 && input.read()==0 && input.read()==0,"system font stream");
        }
        // The 39 fonts of font-data.lock.json, each with its OFL notice.
        String[] names=new java.io.File("/system/fonts").list();check(names!=null && names.length==78,"system directory enumeration");
        check(!new java.io.File("/systematic/fonts/Roboto.ttf").exists(),"mount prefix collision");
        check(!new java.io.File("/system/../host-canary.txt").exists(),"mount parent traversal");
    }
    /**
     * U+FF0B FULLWIDTH PLUS SIGN (as in "\uFF0B  \u05D1\u05D7\u05D9\u05E8\u05EA ...") through the
     * system fonts: the default typeface's fallback chain has a glyph for it
     * (Noto Sans SC), one em wide as a fullwidth form; drawn
     * without antialiasing into a 96x96 PNG for the native check of its shape.
     */
    public static byte[] drawFullwidth(int color) throws IOException {
        Paint paint=new Paint(0);paint.setTextSize(48);paint.setColor(color);
        check(paint.hasGlyph("\uFF0B"),"fullwidth plus sign glyph");
        check(paint.hasGlyph("\uFF21") && paint.hasGlyph("\uFF5E") && paint.hasGlyph("\uFFE5") && paint.hasGlyph("\uFFEE"),"Halfwidth and Fullwidth Forms");
        // Every letter has a glyph, not the box of a missing one. (A mark alone is drawn with a circle: two glyphs.)
        for(String name:LANGUAGES) {
            for(int at=0;at<name.length();at+=Character.charCount(name.codePointAt(at))) {
                int letter=name.codePointAt(at),type=Character.getType(letter);
                check(letter==' ' || type==Character.NON_SPACING_MARK || type==Character.COMBINING_SPACING_MARK
                        || paint.hasGlyph(new String(Character.toChars(letter))),"no glyph in "+name+" for U+"+Integer.toHexString(letter));
            }
            check(paint.measureText(name)>20,"width of "+name);
        }
        float width=paint.measureText("\uFF0B");check(width>=44 && width<=52,"fullwidth advance="+width);
        Bitmap bitmap=Bitmap.createBitmap(96,96,Bitmap.Config.ARGB_8888);Canvas canvas=new Canvas(bitmap);
        canvas.drawColor(0xffffffff);canvas.drawText("\uFF0B",24,68,paint);
        ByteArrayOutputStream png=new ByteArrayOutputStream();check(bitmap.compress(Bitmap.CompressFormat.PNG,100,png));
        canvas.setBitmap(null);bitmap.recycle();return png.toByteArray();
    }
    public static byte[] draw(int red,int blue) throws IOException {
        check(android.graphics.Typeface.DEFAULT!=null);
        Paint paint=new Paint(0);paint.setTextSize(28);
        check(paint.hasGlyph("A") && paint.hasGlyph("ש") && !paint.hasGlyph("\udbff\udfff"));
        String latin="AndroDos 42";String hebrew="שלום";
        float width=paint.measureText(latin);check(width>80 && width<250);
        float[] advances=new float[latin.length()];check(paint.getTextWidths(latin,advances)==latin.length());
        float sum=0;for(float advance:advances) {check(advance>=0);sum+=advance;}
        // Original Paint.measureText returns ceil(nativeAdvance); widths remain fractional.
        check((float)Math.ceil(sum)==width,"ceil advances="+sum+" measure="+width);
        // Font hinting is intentionally size dependent. Request original linear
        // metrics explicitly before checking proportional scaling.
        paint.setLinearText(true);check(paint.isLinearText());
        float[] linear=new float[latin.length()];paint.getTextWidths(latin,linear);
        float linearSum=0;for(float advance:linear)linearSum+=advance;
        paint.setTextSize(56);float[] larger=new float[latin.length()];paint.getTextWidths(latin,larger);
        float largeSum=0;for(float advance:larger)largeSum+=advance;
        check(Math.abs(largeSum-2*linearSum)<0.2f && paint.measureText(latin)==(float)Math.ceil(largeSum),
                "linear scaling small="+linearSum+" large="+largeSum+" measure="+paint.measureText(latin));
        paint.setTextSize(28);paint.setLinearText(false);check(!paint.isLinearText());
        char[] rtl=hebrew.toCharArray();float rtlWidth=paint.getRunAdvance(rtl,0,rtl.length,0,rtl.length,true,rtl.length);
        check(rtlWidth>20 && rtlWidth<150 && (float)Math.ceil(rtlWidth)==paint.measureText(hebrew),"RTL advance="+rtlWidth+" measure="+paint.measureText(hebrew));
        Bitmap bitmap=Bitmap.createBitmap(320,100,Bitmap.Config.ARGB_8888);Canvas canvas=new Canvas(bitmap);
        canvas.drawColor(0xffffffff);paint.setColor(red);canvas.drawText(latin,8,36,paint);
        paint.setColor(blue);canvas.drawText(hebrew,8,80,paint);
        boolean rejected=false;
        try { new Font.Builder(ByteBuffer.allocateDirect(16)).build(); }
        catch(IllegalArgumentException expected) {rejected=true;}
        catch(IOException expected) {rejected=true;}
        check(rejected);
        ByteArrayOutputStream png=new ByteArrayOutputStream();check(bitmap.compress(Bitmap.CompressFormat.PNG,100,png));
        canvas.setBitmap(null);bitmap.recycle();return png.toByteArray();
    }
}
