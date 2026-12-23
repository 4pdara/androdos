// SPDX-License-Identifier: Apache-2.0
package com.google.common.annotations;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;

/** The one name the calendar provider uses of Guava: a mark for readers, not in the built jar. */
@Retention(RetentionPolicy.SOURCE)
public @interface VisibleForTesting {}
