// A6 M-c: registers ART's JIT compiler (art/compiler/jit/jit_compiler.cc) with the
// runtime it is linked into. Only the app runtime (AndroDosArtVm.dll built with
// the compiler, art-vm-windows-java-build.py --compiler) links this unit, as
// libart links libart-compiler's jit_create() on Android; dex2oat.exe does not.
#include "export/jit_create.h"
#include "jit_platform.h"

namespace {
struct Registration {
    Registration() { art::windows::SetJitCompilerFactory(&art::jit::jit_create); }
};
const Registration registration;
}  // namespace
