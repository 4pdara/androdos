// SPDX-License-Identifier: Apache-2.0
package com.androdos.splitfixture.feature;

/** Code that only the feature split holds (split_feature.apk, classes.dex). */
public final class FeatureGreeter {
    private FeatureGreeter() {}

    public static String greet() {
        return "feature split class " + FeatureGreeter.class.getSimpleName();
    }
}
