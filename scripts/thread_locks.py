"""Link the correction of winpthreads' first use of a lock (art/windows/java/thread_locks.c) into a module.

Each native module is linked statically, with its own winpthreads inside, so each needs its own copy.
"""
import subprocess
from pathlib import Path

SOURCE = Path(__file__).resolve().parents[1] / 'art/windows/java/thread_locks.c'
FUNCTIONS = ['rdlock', 'wrlock', 'tryrdlock', 'trywrlock', 'timedrdlock', 'timedwrlock']


def link_flags(toolchain, folder):
    """The object, made in folder by toolchain (compiler, target, sysroot), and the linker's options."""
    out = Path(folder) / 'thread_locks.o'
    compiler = [x for x in map(str, toolchain) if not x.startswith('-std=')]
    subprocess.run(compiler + ['-x', 'c', '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror', '-c', str(SOURCE), '-o', str(out)],
                   check=True, capture_output=True, text=True)
    return [str(out)] + ['-Wl,--wrap=pthread_rwlock_' + name for name in FUNCTIONS]
