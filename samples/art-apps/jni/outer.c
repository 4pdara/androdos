// SPDX-License-Identifier: Apache-2.0
// libouter.so: the library the app loads. It has no native method of its own (inner.c has them).
int inner_value(int value);
int outer_value(int value) { return inner_value(value); }
