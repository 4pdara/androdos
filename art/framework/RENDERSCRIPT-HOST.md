# android.renderscript on the processor (24 December 2026)

Image and blur libraries still use `RenderScript` with `ScriptIntrinsicBlur`, often as the
last way they try. The class loads `librs_jni` in its static initializer; there was none,
so such a library ended with `RSRuntimeException: Error loading RS jni library`.

`windows/renderscript.cpp` registers every native method of
`android.renderscript.RenderScript`, and `System.loadLibrary("rs_jni")` succeeds
(`kEngineLibraries` in `art/windows/vm/loader_platform.cpp`). The arithmetic is in
`windows/renderscript_intrinsics.h`, which has no JNI and no Windows in it. Android's own
Java classes do the rest unchanged.

## What works

- Contexts, their message thread, error handlers, `finish`, `destroy` and
  `releaseAllContexts`. Waiting for a message ends when the context is destroyed.
- Elements (vectors, matrices, structures with arrays), types in one to three dimensions,
  cube maps and mipmaps, YUV types.
- Allocations: copies of whole ones and of 1D, 2D and 3D ranges, one field of a cell,
  `resize`, `getByteBuffer`, `generateMipmaps`, adapters, and bitmaps in `ARGB_8888`,
  `RGB_565` and `ALPHA_8`. With `USAGE_SHARED` the allocation is the bitmap's
  own memory.
- The intrinsics Blur, ColorMatrix, Convolve3x3, Convolve5x5, Blend, LUT, 3DLUT, YuvToRGB,
  Resize and Histogram, with `LaunchOptions`; `ScriptGroup` from both of its builders.

Each call has done its work when it returns, so there is no queue. A big image is shared
between up to eight threads, and AVX2 is used when the processor has it. A blur of radius
25 over 1920x1080 took 23 ms on the four processors of a Linux test machine, and one over
480x270, the size such libraries usually blur, 1.6 ms.

## Which result

Android's processor driver (`frameworks/rs/cpu_ref`) has plain C and 64-bit ARM code, which
can differ in the last bit. Phones show the ARM result, so its fixed-point rules are used:
a blur keeps an even colour exactly. `Resize` may still differ from it by 1. A phone whose
maker had a GPU driver could differ from both.

## What fails, as an exception an app can catch

- Compiled scripts (`ScriptC`): they are LLVM bitcode, and there is no compiler for it. The
  constructor throws `UnsupportedOperationException`, as Android 16 does on a device whose
  ABI has no such compiler, or `RSRuntimeException`.
- Allocations with `USAGE_IO_INPUT` or `USAGE_IO_OUTPUT` (surfaces), `RenderScriptGL`,
  programs, meshes, fonts and A3D files, and `ScriptIntrinsicBLAS`:
  `RSRuntimeException`.
- The AndroidX and support libraries' RenderScript is another package with libraries of its
  own inside the app; nothing here changes it.

## Evidence

- `tests/renderscript_intrinsics_test.cpp` (`renderscript-intrinsics` in
  `engine/CMakeLists.txt`) compares the arithmetic with slow formulas written separately,
  with and without AVX2, in one thread and several.
- `samples/art-apps/Scripts.java` is the check `renderscript` of
  `scripts/apps-windows-tests.py`; it covers every intrinsic, the groups, the messages, the kinds
  of copies, and the failures of compiled scripts and surfaces.
- `scripts/framework-natives-audit.py` finds no native of the class without a function.
- Not compared with a phone's output pixel by pixel.
