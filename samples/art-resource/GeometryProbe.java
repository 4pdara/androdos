package com.androdos.resourcefixture;

import android.graphics.Matrix;
import android.graphics.RectF;

/** Foundational graphics acceptance; no Window, Canvas or Activity lifecycle. */
public final class GeometryProbe {
    private static void check(boolean okay) {
        if (!okay) throw new AssertionError("Original Matrix geometry mismatch");
    }
    private static void near(float value,float expected) {
        check(Math.abs(value-expected)<0.0001f);
    }
    public static void run(float sx,float sy,float dx,float dy) {
        Matrix matrix=new Matrix();check(matrix.isIdentity());
        matrix.setScale(sx,sy);matrix.postTranslate(dx,dy);
        check(!matrix.isIdentity() && matrix.isAffine() && matrix.rectStaysRect());
        float[] points={2,4,-3,5};matrix.mapPoints(points);
        near(points[0],2*sx+dx);near(points[1],4*sy+dy);
        near(points[2],-3*sx+dx);near(points[3],5*sy+dy);
        Matrix inverse=new Matrix();check(matrix.invert(inverse));inverse.mapPoints(points);
        near(points[0],2);near(points[1],4);near(points[2],-3);near(points[3],5);
        RectF rect=new RectF(0,0,2,4);check(matrix.mapRect(rect));
        near(rect.left,dx);near(rect.top,dy);near(rect.right,2*sx+dx);near(rect.bottom,4*sy+dy);
        Matrix copy=new Matrix(matrix);check(copy.equals(matrix));
        float[] values=new float[9];matrix.getValues(values);copy.reset();copy.setValues(values);check(copy.equals(matrix));
        Matrix singular=new Matrix();singular.setScale(0,0);check(!singular.invert(inverse));
        boolean rejected=false;
        try { matrix.mapPoints(new float[1],0,new float[2],0,1); }
        catch(ArrayIndexOutOfBoundsException expected) { rejected=true; }
        check(rejected);
    }
}
