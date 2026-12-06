#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 AndroDos contributors
"""Research only: measures what loading the original bionic (libc.so, libm.so,
libdl.so, ...) with AndroDos' own ELF loader would require.

Usage: analyze.py <out_dir> <elf>...
Needs llvm-readelf / llvm-objdump (PATH, versioned -NN names, or $LLVM_BIN).

For every ELF: size, SHA-256, DT_NEEDED, imports, exports, relocation types,
PT_TLS, init/fini arrays; every `syscall` instruction with the number loaded
into eax before it (and whether the site is the patchable 7-byte form
`mov $N,%eax; syscall` with no branch landing on the syscall); every call or
tail call to syscall() with the number loaded into edi; every %fs-relative
instruction grouped by form, cross-checked against a raw byte scan of the
executable segments. Writes <out_dir>/<name>.json and <out_dir>/report.md.
"""
import collections, hashlib, json, os, re, shutil, subprocess, sys

def tool(name):
    llvm_bin = os.environ.get("LLVM_BIN")
    if llvm_bin and os.path.exists(os.path.join(llvm_bin, name)):
        return os.path.join(llvm_bin, name)
    for candidate in [name] + ["%s-%d" % (name, v) for v in range(21, 13, -1)]:
        if shutil.which(candidate):
            return candidate
    sys.exit("missing " + name)

READELF, OBJDUMP = tool("llvm-readelf"), tool("llvm-objdump")

def run(*args):
    return subprocess.run(args, check=True, capture_output=True, text=True).stdout

# Linux x86-64 syscall numbers (arch/x86/entry/syscalls/syscall_64.tbl); the
# host's <asm/unistd_64.h> fills the table, these cover newer numbers.
EXTRA_NAMES = {424: "pidfd_send_signal", 434: "pidfd_open", 435: "clone3", 436: "close_range", 438: "pidfd_getfd",
               439: "faccessat2", 440: "process_madvise", 441: "epoll_pwait2", 448: "process_mrelease",
               449: "futex_waitv", 453: "map_shadow_stack", 462: "mseal"}

def syscall_names():
    names = dict(EXTRA_NAMES)
    for header in ("/usr/include/x86_64-linux-gnu/asm/unistd_64.h", "/usr/include/asm/unistd_64.h"):
        if os.path.exists(header):
            for m in re.finditer(r"#define __NR_(\w+)\s+(\d+)", open(header).read()):
                names[int(m.group(2))] = m.group(1)
            break
    return names

NAMES = syscall_names()

def name_of(number):
    return NAMES.get(number, "nr%d" % number) if number is not None else "dynamic"

# Groups for the report (a Windows syscall layer would be organized this way).
GROUPS = [
    ("memory", {"mmap", "munmap", "mprotect", "brk", "mremap", "msync", "mincore", "madvise", "mlock", "munlock", "mlockall",
                "munlockall", "mlock2", "memfd_create", "process_madvise", "mseal", "process_vm_readv", "process_vm_writev"}),
    ("files", {"read", "write", "open", "close", "fstat", "lseek", "pread64", "pwrite64", "readv", "writev", "dup", "dup3",
               "fcntl", "flock", "fsync", "fdatasync", "truncate", "ftruncate", "getcwd", "chdir", "fchdir", "fchmod", "fchown",
               "umask", "statfs", "fstatfs", "getdents64", "fadvise64", "openat", "mkdirat", "mknodat", "fchownat", "newfstatat",
               "unlinkat", "linkat", "symlinkat", "readlinkat", "fchmodat", "faccessat", "faccessat2", "utimensat", "fallocate",
               "pipe2", "preadv", "pwritev", "preadv2", "pwritev2", "statx", "renameat2", "copy_file_range", "sendfile", "splice",
               "tee", "vmsplice", "sync_file_range", "syncfs", "sync", "readahead", "close_range", "setxattr", "lsetxattr",
               "fsetxattr", "getxattr", "lgetxattr", "fgetxattr", "listxattr", "llistxattr", "flistxattr", "removexattr",
               "lremovexattr", "fremovexattr", "ioctl", "inotify_init1", "inotify_add_watch", "inotify_rm_watch"}),
    ("threads/futex/scheduling", {"futex", "clone", "set_tid_address", "gettid", "sched_yield", "sched_setaffinity",
                "sched_getaffinity", "sched_setparam", "sched_getparam", "sched_setscheduler", "sched_getscheduler",
                "sched_get_priority_max", "sched_get_priority_min", "sched_rr_get_interval", "sched_setattr",
                "sched_getattr", "getcpu", "arch_prctl", "getpriority", "setpriority", "futex_waitv"}),
    ("signals", {"rt_sigaction", "rt_sigprocmask", "rt_sigreturn", "rt_sigpending", "rt_sigtimedwait", "rt_sigqueueinfo",
                 "rt_sigsuspend", "sigaltstack", "kill", "tgkill", "rt_tgsigqueueinfo", "signalfd4", "pidfd_send_signal"}),
    ("time/timers", {"nanosleep", "getitimer", "setitimer", "gettimeofday", "settimeofday", "times", "adjtimex",
                     "timer_create", "timer_settime", "timer_gettime", "timer_getoverrun", "timer_delete", "clock_settime",
                     "clock_gettime", "clock_getres", "clock_nanosleep", "clock_adjtime", "timerfd_create",
                     "timerfd_settime", "timerfd_gettime"}),
    ("process/identity/limits", {"getpid", "getppid", "exit", "exit_group", "wait4", "waitid", "execve", "vfork", "uname",
                "getuid", "getgid", "geteuid", "getegid", "setuid", "setgid", "setpgid", "setsid", "setreuid", "setregid",
                "getgroups", "setgroups", "setresuid", "getresuid", "setresgid", "getresgid", "getpgid", "setfsuid",
                "setfsgid", "getsid", "capget", "capset", "personality", "prctl", "getrlimit", "setrlimit", "prlimit64",
                "getrusage", "sysinfo", "ptrace", "unshare", "setns", "pidfd_open", "pidfd_getfd", "getrandom"}),
    ("network", {"socket", "connect", "sendto", "recvfrom", "sendmsg", "recvmsg", "shutdown", "bind", "listen", "getsockname",
                 "getpeername", "socketpair", "setsockopt", "getsockopt", "accept4", "recvmmsg", "sendmmsg"}),
    ("event polling", {"epoll_ctl", "epoll_pwait", "epoll_pwait2", "epoll_create1", "eventfd2", "pselect6", "ppoll"}),
    ("SysV IPC (through syscall())", {"shmget", "shmat", "shmctl", "shmdt", "semget", "semctl", "semtimedop", "msgget",
                 "msgsnd", "msgrcv", "msgctl"}),
    ("privileged/system admin (ENOSYS/EPERM is the faithful answer)", {"syslog", "chroot", "acct", "mount", "umount2",
                 "swapon", "swapoff", "reboot", "sethostname", "setdomainname", "init_module", "delete_module",
                 "quotactl", "bpf"}),
]

def group_of(name):
    for group, names in GROUPS:
        if name in names:
            return group
    return "other"

def dynamic(path):
    out = run(READELF, "-d", "-W", path)
    needed = re.findall(r"\(NEEDED\)\s+Shared library: \[([^\]]+)\]", out)
    tags = {}
    for m in re.finditer(r"0x[0-9a-f]+ \((\w+)\)\s+(.*)", out):
        tags.setdefault(m.group(1), []).append(m.group(2).strip())
    return needed, tags

def program_headers(path):
    out = run(READELF, "-l", "-W", path)
    rows = []
    for line in out.splitlines():
        parts = line.split()
        if parts and re.match(r"^(LOAD|TLS|DYNAMIC|GNU_RELRO|GNU_STACK|NOTE|GNU_EH_FRAME|PHDR|INTERP|GNU_PROPERTY)$", parts[0]):
            rows.append(parts)
    return rows

def symbols(path):
    out = run(READELF, "--dyn-syms", "-W", path)
    imports, exports, exported_names = [], collections.Counter(), []
    for line in out.splitlines():
        parts = line.split()
        if len(parts) < 8 or not parts[0].endswith(":"):
            continue
        kind, bind, vis, ndx, name = parts[3], parts[4], parts[5], parts[6], parts[7]
        if ndx == "UND":
            if name:
                imports.append({"name": name, "bind": bind})
        elif bind in ("GLOBAL", "WEAK") and vis != "HIDDEN":
            exports[kind] += 1
            exported_names.append({"name": name, "type": kind})
    return imports, exports, exported_names

def relocations(path):
    out = run(READELF, "-r", "-W", path)
    types = collections.Counter(re.findall(r"\b(R_X86_64_\w+)\b", out))
    special = [line.strip() for line in out.splitlines()
               if re.search(r"R_X86_64_(TPOFF|DTPMOD|DTPOFF|TLSDESC|IRELATIVE|COPY)", line)]
    return dict(types), special

INSN = re.compile(r"^\s*([0-9a-f]+):\s+((?:[0-9a-f]{2} )+)\s*\t(\S+)(?:\t(.*))?$")
FUNC = re.compile(r"^([0-9a-f]+) <(.+)>:$")
TARGET = re.compile(r"^(?:\*?)(0x[0-9a-f]+|[0-9a-f]+) <")

def disassemble(path):
    """(function, address, bytes, mnemonic, operands) for every instruction."""
    function, insns = "?", []
    for line in run(OBJDUMP, "-d", path).splitlines():
        m = FUNC.match(line)
        if m:
            function = m.group(2)
            continue
        m = INSN.match(line)
        if m:
            operands = (m.group(4) or "").split("#")[0].strip()
            insns.append((function, int(m.group(1), 16), m.group(2).strip(), m.group(3), operands))
    return insns

def immediate(operands, register_re):
    m = re.match(r"^\$(-?0x[0-9a-f]+|-?\d+), %(" + register_re + r")$", operands)
    return int(m.group(1), 0) if m else None

def writes(operands, regs):
    return any(operands.endswith(", %" + r) for r in regs)

def executable_ranges(path):
    ranges = []
    for parts in program_headers(path):
        if parts[0] == "LOAD" and "E" in parts[6:-1]:
            ranges.append((int(parts[1], 16), int(parts[4], 16)))  # file offset, file size
    return ranges

FS_ABSOLUTE = re.compile(rb"\x64[\x48\x4c]\x8b[\x04\x0c\x14\x1c\x24\x2c\x34\x3c]\x25(?:\x00|\x28)\x00\x00\x00", re.S)

def scan(path, data):
    insns = disassemble(path)
    targets = set()
    for _, _, _, mnem, ops in insns:
        if mnem.startswith("j") or mnem.startswith("call") or mnem.startswith("loop"):
            m = TARGET.match(ops)
            if m:
                targets.add(int(m.group(1), 16))
    sites, calls, fs = [], [], []
    for i, (func, addr, raw, mnem, ops) in enumerate(insns):
        if "%fs:" in ops:
            form = re.sub(r"%r\w+|%e\w+|%[a-d][lx]|%[sd]il?|%[sb]pl?", "REG", ops)
            fs.append({"function": func, "address": hex(addr), "bytes": raw, "insn": mnem + " " + ops, "form": mnem + " " + form})
        if mnem == "syscall":
            number, how = None, "not found"
            for j in range(i - 1, max(i - 24, -1), -1):
                f2, _, _, m2, o2 = insns[j]
                if f2 != func:
                    break
                if m2.startswith("j") or m2.startswith("ret") or m2.startswith("call"):
                    how = "stopped at " + m2
                    break
                if m2.startswith("xor") and o2 in ("%eax, %eax", "%rax, %rax"):
                    number, how = 0, "xor"
                    break
                if writes(o2, ("eax", "rax")):
                    number = immediate(o2, "eax|rax") if m2.startswith("mov") else None
                    how = "imm" if number is not None else (m2 + " " + o2)
                    break
            prev = insns[i - 1] if i else None
            adjacent = bool(prev and prev[0] == func and prev[2].startswith("b8 ") and prev[1] + 5 == addr)
            sites.append({"function": func, "address": hex(addr), "number": number, "name": name_of(number),
                          "group": group_of(name_of(number)), "how": how,
                          "patchable_7_byte": adjacent and addr not in targets, "branch_target": addr in targets})
        if (mnem.startswith("call") or mnem.startswith("jmp")) and re.search(r"<(__dl_)?syscall(@plt)?>", ops):
            number = None
            for j in range(i - 1, max(i - 24, -1), -1):
                f2, _, _, m2, o2 = insns[j]
                if f2 != func or m2.startswith("call") or m2.startswith("j") or m2.startswith("ret"):
                    break
                if writes(o2, ("edi", "rdi")):
                    number = immediate(o2, "edi|rdi") if m2.startswith("mov") else None
                    break
            calls.append({"function": func, "address": hex(addr), "kind": mnem, "number": number,
                          "name": name_of(number), "group": group_of(name_of(number))})
    byte_fs = sum(len(FS_ABSOLUTE.findall(data[o:o + n])) for o, n in executable_ranges(path))
    byte_syscall = sum(data[o:o + n].count(b"\x0f\x05") for o, n in executable_ranges(path))
    return sites, calls, fs, byte_fs, byte_syscall

def analyze(path):
    data = open(path, "rb").read()
    needed, tags = dynamic(path)
    imports, exports, exported_names = symbols(path)
    reloc_types, special = relocations(path)
    sites, calls, fs, byte_fs, byte_syscall = scan(path, data)
    return {
        "file": os.path.basename(path), "size": len(data), "sha256": hashlib.sha256(data).hexdigest(),
        "needed": needed, "soname": tags.get("SONAME", []), "flags": tags.get("FLAGS", []) + tags.get("FLAGS_1", []),
        "init_array": tags.get("INIT_ARRAYSZ", []), "fini_array": tags.get("FINI_ARRAYSZ", []),
        "preinit_array": tags.get("PREINIT_ARRAYSZ", []), "init": tags.get("INIT", []),
        "relocation_tables": sorted(k for k in tags if "REL" in k),
        "program_headers": [" ".join(p) for p in program_headers(path)],
        "imports": imports, "exports": dict(exports), "exported_names": exported_names,
        "relocation_types": reloc_types, "special_relocations": special,
        "syscall_sites": sites, "syscall_calls": calls, "fs_instructions": fs,
        "byte_scan": {"fs_absolute_0_or_0x28": byte_fs, "0f05_pairs": byte_syscall},
    }

SUPPORTED = {"R_X86_64_NONE", "R_X86_64_RELATIVE", "R_X86_64_64", "R_X86_64_GLOB_DAT", "R_X86_64_JUMP_SLOT"}

def summary_line(counter, entries):
    out = []
    for (n, name), c in sorted(counter.items(), key=lambda kv: (kv[0][0] is None, kv[0][0] or 0)):
        funcs = sorted({s["function"] for s in entries if s["number"] == n})
        out.append("- %s `%s` x%d: %s" % (n if n is not None else "?", name, c, ", ".join(funcs[:8]) + (" ..." if len(funcs) > 8 else "")))
    return out

def report(results):
    lines = ["# bionic analysis (tools/research/bionic/analyze.py)", ""]
    for r in results:
        sites, calls = r["syscall_sites"], r["syscall_calls"]
        lines += ["## " + r["file"], "",
                  "- size: %d bytes, sha256 `%s`" % (r["size"], r["sha256"]),
                  "- DT_NEEDED: " + (", ".join(r["needed"]) or "none"),
                  "- flags: " + " ".join(r["flags"]),
                  "- relocation tables: " + (", ".join(r["relocation_tables"]) or "none"),
                  "- init_array: %s, fini_array: %s, preinit_array: %s" % (r["init_array"], r["fini_array"], r["preinit_array"]),
                  "- exports: " + ", ".join("%s %d" % kv for kv in sorted(r["exports"].items())) + " (total %d)" % sum(r["exports"].values()),
                  "- imports (%d): %s" % (len(r["imports"]), ", ".join("%s(%s)" % (i["name"], i["bind"]) for i in r["imports"])),
                  "- relocation types: " + ", ".join("%s %d%s" % (k, v, "" if k in SUPPORTED else " (NOT in app_native.cpp)")
                                                     for k, v in sorted(r["relocation_types"].items())),
                  ]
        ifuncs = [e["name"] for e in r["exported_names"] if e["type"] == "IFUNC"]
        if ifuncs:
            lines.append("- IFUNC exports (the loader must call the resolver): " + ", ".join(ifuncs))
        tls = [p for p in r["program_headers"] if p.startswith("TLS")]
        lines.append("- PT_TLS: " + (tls[0] if tls else "none"))
        for s in r["special_relocations"]:
            lines.append("  - special relocation: `%s`" % s)
        numbers = {s["number"] for s in sites} | {c["number"] for c in calls}
        lines += ["", "### syscall instructions: %d (raw 0f05 byte pairs in executable segments: %d); distinct numbers incl. syscall() callers: %d"
                  % (len(sites), r["byte_scan"]["0f05_pairs"], len(numbers - {None})), ""]
        patchable = sum(1 for s in sites if s["patchable_7_byte"])
        lines.append("- sites in the 7-byte form `mov $N,%%eax; syscall` with no branch onto the syscall: %d of %d" % (patchable, len(sites)))
        for s in sites:
            if not s["patchable_7_byte"]:
                lines.append("  - other form at %s in %s (%s, number %s)" % (s["address"], s["function"], s["how"], s["number"]))
        by_group = collections.defaultdict(list)
        for s in sites + calls:
            by_group[s["group"]].append(s)
        for group in [g for g, _ in GROUPS] + ["other"]:
            entries = by_group.get(group)
            if not entries:
                continue
            counter = collections.Counter((s["number"], s["name"]) for s in entries)
            lines += ["", "#### %s (%d numbers)" % (group, len(counter))]
            lines += summary_line(counter, entries)
        lines += ["", "### calls/tail calls to syscall(): %d" % len(calls), ""]
        lines += summary_line(collections.Counter((s["number"], s["name"]) for s in calls), calls)
        lines += ["", "### %%fs-relative instructions: %d (raw byte scan of `mov reg,%%fs:0x0/0x28` forms: %d)"
                  % (len(r["fs_instructions"]), r["byte_scan"]["fs_absolute_0_or_0x28"]), ""]
        for form, c in collections.Counter(f["form"] for f in r["fs_instructions"]).most_common():
            encodings = collections.Counter(" ".join(f["bytes"].split()[:4]) for f in r["fs_instructions"] if f["form"] == form)
            lines.append("- `%s` x%d (encodings: %s)" % (form, c, ", ".join("%s.. x%d" % kv for kv in encodings.most_common(4))))
        other = [f for f in r["fs_instructions"] if not re.search(r"%fs:0x(0|28),", f["insn"])]
        if other:
            lines.append("- functions with register-relative %fs forms (ELF TLS through TPOFF): " +
                         ", ".join(sorted({f["function"] for f in other})))
        lines.append("")
    return "\n".join(lines)

def main():
    out_dir, paths = sys.argv[1], sys.argv[2:]
    os.makedirs(out_dir, exist_ok=True)
    results = []
    for path in paths:
        r = analyze(path)
        results.append(r)
        with open(os.path.join(out_dir, r["file"] + ".json"), "w") as f:
            json.dump(r, f, indent=1)
    text = report(results)
    with open(os.path.join(out_dir, "report.md"), "w") as f:
        f.write(text)
    print(text)

if __name__ == "__main__":
    main()
