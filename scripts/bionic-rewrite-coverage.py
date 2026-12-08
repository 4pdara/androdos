"""Prove the loader's %fs and syscall rewrite plan covers every site (A4, art/windows/NDK-HOST.md).

For each ELF library: tests/bionic/x86-decode-check.cpp (the loader's own
decoder and planner, art/windows/java/elf_rewrite.hpp, compiled for the host)
prints every instruction start, every %fs-relative instruction with its form
and every syscall instruction with its stub window.  llvm-objdump disassembles
the same file.  Required, per library:
  - the %fs instructions are exactly objdump's (each address, none missing,
    none extra) and each has a form the loader rewrites;
  - the syscall instructions are exactly objdump's, and each is patchable;
  - inside every .eh_frame function range, the instruction starts are exactly
    objdump's (the decoder's lengths agree with LLVM's on every instruction).
Writes report.json with per-library and per-form counts.
"""
import argparse,collections,json,re,shutil,subprocess,sys
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
REWRITTEN={'abs_tp','abs_canary','reg_relative'}  # forms the loader rewrites (reg_relative: libraries whose TLS it places in the TEB)
INSN=re.compile(r'^\s*([0-9a-f]+):\s+((?:[0-9a-f]{2} ?)+)\s*(?:\t(\S+)(?:\s+(.*))?)?$')
# objdump prints some prefixes as lines of their own; the instruction starts at the prefix.
PREFIXES={'lock','rep','repe','repz','repne','repnz','data16','data32','addr32','cs','ds','es','ss','fs','gs','notrack','bnd','xacquire','xrelease'}
def require(v,m):
    if not v:raise RuntimeError(m)
def objdump(tool,lib):
    """{address: (mnemonic, operands)}: every instruction llvm-objdump decodes in the executable sections."""
    out={};prefix=None
    for line in subprocess.run([tool,'-d','--no-print-imm-hex',str(lib)],capture_output=True,text=True,check=True).stdout.splitlines():
        m=INSN.match(line)
        if not m:prefix=None;continue
        addr=int(m.group(1),16)
        if m.group(3) is None:continue  # continuation line of a long instruction's bytes
        mnemonic,operands=m.group(3),(m.group(4) or '').split('#')[0].strip()
        if (mnemonic in PREFIXES or mnemonic.startswith('rex')) and not operands:
            if prefix is None:prefix=addr
            continue
        out[prefix if prefix is not None else addr]=(mnemonic,operands);prefix=None
    return out
def main():
    p=argparse.ArgumentParser(description=__doc__.split('\n')[0])
    p.add_argument('--objdump',required=True);p.add_argument('--output',required=True);p.add_argument('--work',required=True)
    p.add_argument('libraries',nargs='+');a=p.parse_args()
    work=Path(a.work);work.mkdir(parents=True,exist_ok=True)
    tool=work/'x86-decode-check'
    cxx=shutil.which('g++') or shutil.which('clang++');require(cxx,'A host C++ compiler is required')
    subprocess.run([cxx,'-std=c++17','-O2','-Wall','-Wextra','-Werror','-o',str(tool),str(ROOT/'tests/bionic/x86-decode-check.cpp')],check=True)
    report={'passed':False,'decoder':'art/windows/java/x86_decode.hpp','planner':'art/windows/java/elf_rewrite.hpp','libraries':[]}
    try:
        for lib in map(Path,a.libraries):
            plan=json.loads(subprocess.run([str(tool),str(lib)],capture_output=True,text=True,check=True).stdout)
            dis=objdump(a.objdump,lib)
            ours_fs={s['vaddr']:s for s in plan['fs']};ours_sys={s['vaddr']:s for s in plan['syscalls']}
            ref_fs={k for k,(m,o) in dis.items() if '%fs:' in o};ref_sys={k for k,(m,o) in dis.items() if m=='syscall'}
            fns=plan['function_ranges'];starts=set(plan['starts'])
            def in_fn(x):
                import bisect
                i=bisect.bisect_right(fns,[x,float('inf')])-1
                return i>=0 and fns[i][0]<=x<fns[i][1]
            ref_starts={k for k in dis if in_fn(k)};our_starts={k for k in starts if in_fn(k)}
            row={'library':lib.name,'eh_frame':plan['eh_frame'],'functions':plan['functions'],'instructions':plan['instructions'],
                 'undecodable':plan['undecodable'],'resyncs':plan['resyncs'],
                 'fs_by_form':dict(sorted(collections.Counter(s['form'] for s in plan['fs']).items())),'fs_total':len(ours_fs),
                 'objdump_fs':len(ref_fs),'fs_missing':sorted(hex(x) for x in ref_fs-set(ours_fs)),'fs_extra':sorted(hex(x) for x in set(ours_fs)-ref_fs),
                 'syscalls':len(ours_sys),'syscalls_patchable':sum(1 for s in ours_sys.values() if s['patchable']),'objdump_syscalls':len(ref_sys),
                 'syscalls_missing':sorted(hex(x) for x in ref_sys-set(ours_sys)),'syscalls_extra':sorted(hex(x) for x in set(ours_sys)-ref_sys),
                 'unpatchable':[{'vaddr':hex(s['vaddr']),'reason':s['reason']} for s in ours_sys.values() if not s['patchable']],
                 'starts_compared':len(ref_starts),'starts_only_objdump':sorted(hex(x) for x in ref_starts-our_starts)[:20],
                 'starts_only_ours':sorted(hex(x) for x in our_starts-ref_starts)[:20]}
            row['fs_not_rewritable']=sorted(f for f in row['fs_by_form'] if f not in REWRITTEN)
            row['complete']=not (row['fs_missing'] or row['fs_extra'] or row['syscalls_missing'] or row['syscalls_extra'] or row['unpatchable']
                                 or row['starts_only_objdump'] or row['starts_only_ours'] or row['fs_not_rewritable'] or row['undecodable'])
            report['libraries'].append(row)
        report['passed']=all(r['complete'] for r in report['libraries'])
        require(report['passed'],'Rewrite coverage incomplete: '+json.dumps([r for r in report['libraries'] if not r['complete']])[:4000])
    finally:
        Path(a.output).write_text(json.dumps(report,indent=2)+'\n')
    print(json.dumps([{k:r[k] for k in ('library','fs_by_form','syscalls','syscalls_patchable','starts_compared','complete')} for r in report['libraries']]))
if __name__=='__main__':main()
