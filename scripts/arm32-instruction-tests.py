#!/usr/bin/env python3
"""32-bit ARM instructions (ARM and Thumb), run by the translator of AndroDosArm.dll and by QEMU, and compared.

For every pattern of dynarmic's own decoder tables, and for the Advanced SIMD ones it leaves out
(art/windows/arm/a32_extra.hpp), this makes instructions with random fields, drops what LLVM calls
invalid or unpredictable, and puts each into one static program between code that loads and code that
stores a whole register file. The program runs in tests/arm32/instruction_runner.cpp over the patched
dynarmic (arm64-translator-build.py --linux) and in qemu-arm; registers, flags, the vector registers
and the memory around the base register must be the same. Only the patterns that
art/windows/arm/instruction32-tests.lock.json names may differ, in the last bit. The cumulative floating-point
exception bits are not compared: dynarmic does not keep them.
"""
import argparse,json,random,re,shutil,struct,subprocess,sys
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]
LOCK=ROOT/'art/windows/arm/instruction32-tests.lock.json'
STATE,SCRATCH=576,320  # r0-r12, flags, FPSCR, D0-D31, then 256 bytes with the base register r8 in the middle
# LDRT, STRT and their like differ from LDR and STR only in privileged code; no translation has them and no compiler writes them.
UNPRIVILEGED=re.compile(r'(ldr|str)(b|h|sb|sh)?t(eq|ne|hs|lo|mi|pl|vs|vc|hi|ls|ge|lt|gt|le)?(\.w)? ')
# Not here: branches, system calls and privileged state, what faults or traps, and code whose result depends on where it lies.
SHA1=re.compile(r'sha1')  # not announced to programs (AT_HWCAP2), and none uses them unasked
LEFT_OUT=re.compile(r'_(B|BL|BLX|BX|BXJ|CBZ|CBNZ|TBB|TBH|IT|SVC|UDF|BKPT|HVC|SMC|ERET|SRS|RFE|CPS|DBG|ENTERX|LEAVEX|SETEND|CDP|MCR|MCRR|MRC|MRRC|LDC|STC|'
                    r'MSR|MRS|VMSR|VMRS|CLREX|LDREX\w*|STREX\w*|SEV|SEVL|WFE|WFI|YIELD|NOP|ISB|DMB|DSB|ESB|PLD|PLDW|PLI|ADR|PUSH|POP|SUBS_pc|'
                    r'LDA\w*|STL\w*|SG|TT\w*|LDRT|LDRBT|LDRHT|LDRSBT|LDRSHT|STRT|STRBT|STRHT)(_|$)|_(lit|literal|usr|eret|sp|banked|special)|coproc|_UDF|BLX|_option')
FLAGS=0xf80f0000
FPSCR=0xf8000000

def require(value,message):
    if not value:raise RuntimeError(message)
def tool(*names):
    for n in names:
        if shutil.which(n):return n
    raise RuntimeError('Missing tool: '+names[0])
def patterns(tables):
    for kind in ('arm','asimd','vfp','thumb16','thumb32'):
        for line in (tables/(kind+'.inc')).read_text().splitlines():
            m=re.match(r'(//)?INST\((\w+),\s*"[^"]*"\s*,\s*"([^"]+)"\)',line)
            if not m or (m[1] and kind!='asimd') or LEFT_OUT.search(m[2]) or m[2].startswith('v8M'):continue
            yield kind,m[2],m[3]
def fields(pattern):
    found={}
    for i,c in enumerate(pattern):
        if c not in '01':found.setdefault(c,[]).append(len(pattern)-1-i)
    return found
def make(rng,kind,name,pattern):
    word=int(''.join(c if c in '01' else str(rng.getrandbits(1)) for c in pattern),2);f=fields(pattern)
    def put(letter,value):
        nonlocal word
        for bit,at in enumerate(reversed(f[letter])):word=word&~(1<<at)|(value>>bit&1)<<at
    if kind in ('arm','vfp') and len(f.get('c',()))==4 and pattern.startswith('cccc'):put('c',14 if rng.random()<.7 else rng.randrange(14))
    memory=re.search(r'_V?(LD|ST)',name) is not None
    if memory:
        if 'n' in f:put('n',8 if len(f['n'])==4 else rng.choice((0,1)))
        if 'm' in f:put('m',(9 if kind!='asimd' else rng.choice((9,13,15))) if len(f['m'])==4 else 2)
        if 'x' in f:put('x',word_of(f['x'],word)&0x1c7f)
        for letter in 'vi':
            if letter in f and len(f[letter])>5:put(letter,word_of(f[letter],word)&(0x0f if re.search('RD',name) else 0x3f) if kind!='vfp' else word_of(f[letter],word)&7 or 2)
        if 'LDRD' in name or 'STRD' in name:word&=~0x3 if 'v' in f and kind=='arm' else ~0
        if 'rr' in pattern or 'tt0' in pattern:  # a shifted index stays small
            for letter in 'v':
                if letter in f and len(f[letter])==5:put(letter,rng.randrange(3))
            if 'r' in f:put('r',0)
    elif kind=='thumb32' and re.search(r'_(CLZ|RBIT|REV\w*)$',name):put('n',word_of(f['m'],word))  # Rm stands in both places
    return word,memory
def word_of(bits,word):
    return sum((word>>at&1)<<i for i,at in enumerate(reversed(bits)))
MATTR='+neon,+crypto,+crc,+hwdiv,+hwdiv-arm,+fp-armv8'
def disassemble(words,thumb,work):
    """LLVM's text of each word, None where it is invalid or unpredictable."""
    triple='--triple='+('thumbv8a' if thumb else 'armv8a')+'-linux-gnueabi'
    # Invalid ones first: objdump starts anew at each symbol, llvm-mc loses its place after one.
    source,object_file=work/'words.S',work/'words.o'
    source.write_text('.syntax unified\n.text\n'+('.thumb\n' if thumb else '.arm\n')+''.join('c%d: %s 0x%x\n'%(i,{0:'.inst',16:'.inst.n',32:'.inst.w'}[thumb],w) for i,w in enumerate(words)))
    subprocess.run([tool('clang-18','clang'),'--target=armv8a-linux-gnueabi','-c',str(source),'-o',str(object_file)],check=True)
    text=subprocess.run([tool('llvm-objdump-18','llvm-objdump'),'-d','--no-show-raw-insn','--no-leading-addr','--mattr='+MATTR,triple,str(object_file)],check=True,capture_output=True,text=True).stdout
    valid=[False]*len(words)
    for m in re.finditer(r'<c(\d+)>:\n((?:[^\n]+\n)*)',text):valid[int(m[1])]=m[2].count('\n')==1 and '<unknown>' not in m[2]
    good=[i for i,v in enumerate(valid) if v];out=[None]*len(words)
    pack=lambda w:struct.pack('<HH',w>>16,w&65535) if thumb==32 else struct.pack('<H',w) if thumb==16 else struct.pack('<I',w)
    r=subprocess.run([tool('llvm-mc-18','llvm-mc'),'--disassemble',triple,'-mattr='+MATTR],input=''.join(' '.join('0x%02x'%x for x in pack(words[i]))+'\n' for i in good),capture_output=True,text=True)
    require('invalid instruction' not in r.stderr,'llvm-mc and llvm-objdump differ: '+r.stderr[:500])
    bad={int(m[1])-1 for m in re.finditer(r'<stdin>:(\d+):\d+: warning',r.stderr)}
    texts=[l.strip() for l in r.stdout.splitlines() if l.strip() and not l.strip().startswith('.')]
    require(len(texts)==len(good),'llvm-mc: %d texts for %d words'%(len(texts),len(good)))
    for n,(i,line) in enumerate(zip(good,texts)):
        if n not in bad:out[i]=line.replace('\t',' ')
    return out
F32=[0,0x80000000,0x3f800000,0xbf800000,0x7f800000,0xff800000,0x7fc00000,0x7f800001,0xffc12345,1,0x007fffff,0x00800000,0x7f7fffff,0x4f000000,0xcf000000,0x4b800000,0x3f000000,0x3effffff]
F64=[0,1<<63,0x3ff0000000000000,0xbff0000000000000,0x7ff0000000000000,0xfff0000000000000,0x7ff8000000000000,0x7ff0000000000001,1,0x000fffffffffffff,0x0010000000000000,0x7fefffffffffffff,0x41dfffffffc00000,0x43e0000000000000,0x3fe0000000000000]
def wide(rng):
    k=rng.randrange(8)
    if k<2:return rng.getrandbits(64)
    if k==2:return rng.choice(F64)
    if k==3:return rng.choice(F32)|rng.choice(F32)<<32
    if k==4:  # numbers near each other
        return struct.unpack('<Q',struct.pack('<ff',rng.uniform(-9,9),rng.uniform(-70000,70000)))[0]
    if k==5:return struct.unpack('<Q',struct.pack('<d',rng.uniform(-9e9,9e9)))[0]
    if k==6:return int.from_bytes(bytes(rng.choice((0,1,2,7,8,9,0x7f,0x80,0x81,0xff,0xf8,0xf0)) for _ in range(8)),'little')
    return int.from_bytes(b''.join(struct.pack('<h',rng.choice((0,1,-1,15,16,17,-16,-17,32767,-32768,rng.randrange(-40,40)))) for _ in range(4)),'little')
def state(rng,base,fp):
    r=[rng.choice((rng.getrandbits(32),rng.getrandbits(8),0,0xffffffff,0x80000000,0x7fffffff,0x7fff8000)) for _ in range(13)]
    r[8]=r[0]=r[1]=base+SCRATCH+128;r[9]=r[2]=rng.randrange(0,13,4)  # LDRD and LDM want whole words
    head=struct.pack('<13I',*r)+struct.pack('<III',rng.getrandbits(32)&FLAGS,rng.getrandbits(4)<<22 if fp else 0,0)
    return head+b''.join(struct.pack('<Q',wide(rng)) for _ in range(32))+rng.randbytes(256)

ASSEMBLY='''.syntax unified
.arch armv8-a
.fpu crypto-neon-fp-armv8
.text
.arm
load:
 mov sp,r0
 add r1,sp,#64
 vldmia r1!,{d0-d15}
 vldmia r1,{d16-d31}
 ldr r1,[sp,#56]
 vmsr fpscr,r1
 ldr r1,[sp,#52]
 msr APSR_nzcvqg,r1
 ldmia sp,{r0-r12}
 bx lr
save:
 stmia sp,{r0-r12}
 mrs r1,apsr
 str r1,[sp,#52]
 vmrs r1,fpscr
 str r1,[sp,#56]
 add r1,sp,#64
 vstmia r1!,{d0-d15}
 vstmia r1,{d16-d31}
 bx lr
.globl _start
_start:
%s
.arm
.align 2
finish:
 movw r5,#:lower16:states
 movt r5,#:upper16:states
 movw r6,#:lower16:states_end
 movt r6,#:upper16:states_end
1: mov r0,#1
 mov r1,r5
 subs r2,r6,r5
 beq 2f
 mov r7,#4
 svc #0
 cmp r0,#0
 ble 3f
 add r5,r5,r0
 b 1b
2: mov r0,#0
 mov r7,#1
 svc #0
3: mov r0,#9
 mov r7,#1
 svc #0
.data
.balign 64
states: .incbin "states.bin"
states_end:
'''
def unpredictable(text,thumb):
    """What ARM leaves open and LLVM does not say."""
    m=re.match(r'[su]bfx\w*(?:\.w)? \w+, \w+, #(\w+), #(\w+)$',text)
    if m:return int(m[1],0)+int(m[2],0)>32
    if '{' in text and text.startswith('v'):  # a list that runs past D31 or S31
        items=[x.strip() for x in text.split('{')[1].split('}')[0].split(',')]
        numbers=[int(x) for x in re.findall(r'[dqsr](\d+)',' '.join(items))]
        return any(not re.match(r'[dqsr]\d+(\[.*)?$',x) for x in items) or numbers!=sorted(numbers) or 'fpinst' in text or 'mvfr' in text
    if text.startswith('vcvt') and '#-' in text:return True  # more fraction bits than bits
    name,_,rest=text.partition(' ');operands=[x.strip() for x in rest.split(',')]
    if (re.match(r'(vuzp|vzip|vtrn|vswp)',name) or name[:4]=='vmov' and '.' not in name and len(operands)>2) and operands[0]==operands[1]:return True
    if thumb==16 and name.startswith('stm') and '!' in operands[0]:  # the base in its own list, not first
        return operands[0][:-1] in [x.strip(' {}') for x in operands[2:]]
    if re.match(r'[su]m(ull|lal|lsl|aal)',name):return operands[0]==operands[1]
    if thumb and re.match(r'(ld|st)m',name):return rest.count(',')==1  # one register is LDR's
    if thumb==16 and name.startswith('cmp'):return all(re.fullmatch(r'r[0-7]',x) for x in operands)
    m=re.match(r'(ld|st)r',name) and re.search(r'\[(r\d+)(\](, |!)|[^\]]+\]!)',rest)
    if m and m[1] in operands[:2 if 'rd' in name else 1]:return True  # written back over the register it moves
    return name.startswith('ldrd') and operands[0]==operands[1]
def rounding_only(text,before,want,got):
    """VRECPS, VRSQRTS: 2 - a*b and (3 - a*b)/2, whose product was rounded in one of the two and not in the other."""
    lanes=lambda block,r:struct.unpack_from('<4f' if r[0]=='q' else '<2f',block,64+int(r[1:])*(16 if r[0]=='q' else 8))
    d,n,m=[x.strip() for x in text.split(' ',1)[1].split(',')]
    return all(w==g or w!=w and g!=g or abs(w-g)<=max(3,abs(a*b))*2**-23 for w,g,a,b in zip(lanes(want,d),lanes(got,d),lanes(before,n),lanes(before,m)))
def crash(work):
    """The last instructions before QEMU's program stopped."""
    r=subprocess.run([tool('qemu-arm-static','qemu-arm'),'-cpu','max','-one-insn-per-tb','-d','in_asm,nochain','cases'],cwd=work,capture_output=True,text=True,errors='replace')
    return '\n'.join(l for l in r.stderr.splitlines() if l.startswith('0x'))[-600:]
def main():
    p=argparse.ArgumentParser(description=__doc__.split('\n')[0])
    p.add_argument('--translator',required=True,help='output of arm64-translator-build.py --linux')
    p.add_argument('--work',required=True);p.add_argument('--output',required=True);p.add_argument('--samples',type=int,default=100);p.add_argument('--seed',type=int,default=1)
    a=p.parse_args();work=Path(a.work).resolve();require(not work.exists(),'Work directory exists: '+str(work));work.mkdir(parents=True)
    out=Path(a.output).resolve();out.mkdir(parents=True,exist_ok=True);lib=Path(a.translator).resolve();rng=random.Random(a.seed)
    lock=json.loads(LOCK.read_text()) if LOCK.exists() else {'differences':{}}
    table=list(patterns(lib/'include/dynarmic/frontend/A32/decoder'));groups={0:[],16:[],32:[]}
    for kind,name,pattern in table:
        for _ in range(a.samples):
            w,memory=make(rng,kind,name,pattern);groups[{'thumb16':16,'thumb32':32}.get(kind,0)].append((kind,name,w,memory))
            if kind=='asimd':  # the same instruction in Thumb
                t=(0xef000000|(w>>24&1)<<28|w&0xffffff) if w>>25==0x79 else (0xf9000000|w&0xffffff)
                groups[32].append((kind,'thumb_'+name,t,memory))
            if kind=='vfp' and w>>28==14:groups[32].append((kind,'thumb_'+name,w,memory))
    cases=[];covered={}
    for thumb,rows in groups.items():
        for (kind,name,w,memory),text in zip(rows,disassemble([r[2] for r in rows],thumb,work)):
            if text is None or UNPRIVILEGED.match(text) or SHA1.match(text) or unpredictable(text,thumb) or re.search(r'\b(sp|pc|lr)\b',text) or re.match(r'(b|bl|blx|bx|it|svc|udf|bkpt|hlt|cps|setend|mcr|mrc|cdp|ldc|stc|isb|dmb|dsb|pld|pli|hint|nop|yield|vmsr|vmrs|msr|mrs)\w*\b ?',text.split(' ')[0]+' ') and re.match(r'(b|bl|blx|bx)$',re.sub(r'(eq|ne|hs|lo|mi|pl|vs|vc|hi|ls|ge|lt|gt|le)?(\.w|\.n)?$','',text.split(' ')[0])):continue
            if memory and re.search(r'\[r(?!8|0|1\b)|\[r1[0-2]',text):continue
            cases.append((thumb,name,w,text,kind in ('vfp','asimd')));covered[name]=covered.get(name,0)+1
    lines=[];base=0x4000000;states=[]
    for i,(thumb,name,w,text,fp) in enumerate(cases):
        at=base+i*STATE;states.append(state(rng,at,fp))
        code='.inst.n 0x%04x'%w if thumb==16 else '.inst.w 0x%08x'%w if thumb else '.inst 0x%08x'%w
        lines.append('%s\n movw r0,#0x%x\n movt r0,#0x%x\n %s load\n %s\n %s save'%('.thumb' if thumb else '.arm',at&65535,at>>16,'blx' if thumb else 'bl',code,'blx' if thumb else 'bl'))
        # Every stretch of Thumb ends where ARM begins again.
        if thumb and (i+1==len(cases) or not cases[i+1][0]):lines.append(' .balign 4\n bx pc\n nop')
        elif not thumb and i+1<len(cases) and cases[i+1][0]:lines.append(' add r0,pc,#1\n bx r0')
    (work/'states.bin').write_bytes(b''.join(states));(work/'cases.S').write_text(ASSEMBLY%'\n'.join(lines))
    run=lambda argv,**k:subprocess.run([str(x) for x in argv],cwd=work,**k)
    run([tool('clang-18','clang'),'--target=armv8a-linux-gnueabi','-c','cases.S','-o','cases.o'],check=True)
    run([tool('ld.lld-18','ld.lld'),'-Ttext=0x100000','-Tdata=0x%x'%base,'-o','cases','cases.o'],check=True)
    archives=[lib/n for n in ('libdynarmic.a','libfmt.a','libZydis.a','libZycore.a')]+sorted(lib.glob('libmcl*.a'))
    run(['g++','-std=c++20','-O2','-w','-I',lib/'include',ROOT/'tests/arm32/instruction_runner.cpp','-o','runner']+archives,check=True)
    want=run([tool('qemu-arm-static','qemu-arm'),'-cpu','max','cases'],capture_output=True);require(want.returncode==0,'QEMU: %r'%want.stderr[-500:]+crash(work))
    got=run(['./runner','cases'],capture_output=True);require(got.returncode==0,'The translator: %d %s'%(got.returncode,got.stderr[-800:].decode(errors='replace')))
    require(len(want.stdout)==len(got.stdout)==len(cases)*STATE,'Unexpected amount of results')
    different={}
    for i,(thumb,name,w,text,_) in enumerate(cases):
        x,y=want.stdout[i*STATE:(i+1)*STATE],got.stdout[i*STATE:(i+1)*STATE]
        if x==y:continue
        a32,b32=struct.unpack('<144I',x),struct.unpack('<144I',y)
        where=['r%d'%n for n in range(13) if a32[n]!=b32[n]]+(['flags'] if (a32[13]^b32[13])&FLAGS else [])+(['fpscr'] if (a32[14]^b32[14])&FPSCR else [])+\
              ['d%d'%n for n in range(32) if x[64+n*8:72+n*8]!=y[64+n*8:72+n*8]]+(['memory'] if x[SCRATCH:]!=y[SCRATCH:] else [])
        if not where:continue
        if name in lock['differences']:
            require(all(w[0]=='d' for w in where) and rounding_only(text,states[i],x,y),'More than one rounding: %s %s'%(name,text))
        before=states[i]
        different.setdefault(name,[]).append({'word':'%08x'%w,'text':text,'where':where,'before':{k:before[64+int(k[1:])*8:72+int(k[1:])*8][::-1].hex() for k in re.findall(r'\bd\d+',text)},
            'fpscr':'%08x'%struct.unpack_from('<I',before,56),'want':{k:x[64+int(k[1:])*8:72+int(k[1:])*8][::-1].hex() for k in where if k[0]=='d'},'got':{k:y[64+int(k[1:])*8:72+int(k[1:])*8][::-1].hex() for k in where if k[0]=='d'}})
    missing=sorted({n for _,n,_ in table}-set(covered));undefined=sorted(set(re.findall(r'UNDEFINED \w+ \w+',got.stderr.decode(errors='replace'))))
    report={'cases':len(cases),'patterns':len(covered),'patterns_without_a_case':missing,'undefined':undefined,'different':different,'accepted':lock['differences']}
    (out/'arm32-instructions.json').write_text(json.dumps(report,indent=1)+'\n')
    print(json.dumps({'cases':len(cases),'patterns':len(covered),'without_a_case':len(missing),'undefined':len(undefined),'different':{k:len(v) for k,v in sorted(different.items())}}))
    unexpected=sorted(set(different)-set(lock['differences']))
    require(not unexpected and not undefined,'Unexpected differences: %s; without a translation: %s'%(unexpected,undefined))
if __name__=='__main__':main()
