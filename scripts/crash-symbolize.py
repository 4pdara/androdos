"""Symbolize AndroDos crash reports and Windows minidumps (A5 stability).

The engine's fault lines (ANDRODOS_ENGINE_CRASH, ANDRODOS_BACKTRACE,
ANDRODOS_STACK_CANDIDATE, ANDRODOS_RESOURCE_STACK_CANDIDATE: a module name and
an RVA each) are named with the code symbols the builds record by RVA
(native-symbols.json: framework-jni-windows-build.py for the resource module,
art-vm-windows-java-build.py for the VM modules). The MinGW-built modules have
no PDB; these tables are their symbols.

A minidump (WER LocalDumps of AndroDos.Engine.exe in CI) is read without
dbghelp: the exception, every thread's registers and stack memory, and the
module list. Each thread's stack is scanned for return addresses into the
modules (a candidate list, as ANDRODOS_STACK_CANDIDATE is), so the other
threads at the moment of the crash are visible too.

  crash-symbolize.py --symbols A.json [B.json ...] (--log stderr.log | --dump file.dmp)
"""
import argparse,bisect,json,re,struct,sys
from pathlib import Path

class Symbols:
    """Code symbols of one or more modules, by module name (lower case)."""
    def __init__(self,paths=()):
        self.tables={}
        for path in paths:
            data=json.loads(Path(path).read_text(encoding='utf-8'))
            for entry in (data if isinstance(data,list) else [data]):
                code=sorted((row['rva'],row['name']) for row in entry.get('code',[]))
                if code:self.tables[entry['module'].lower()]=([c[0] for c in code],[c[1] for c in code])
    def name(self,module,rva):
        table=self.tables.get((module or '').lower())
        if not table:return None
        index=bisect.bisect_right(table[0],rva)-1
        return None if index<0 else '%s+0x%x'%(table[1][index],rva-table[0][index])

LINE=re.compile(r'^(ANDRODOS_[A-Z_]+)\b.*?\brva=(?:0x)?([0-9a-fA-F]+) module=(\S+)')
def symbolize_log(text,symbols):
    """Every fault line with a module and RVA, named; the first fault's lines only
    (the engine prints its record once per handler; repeats are dropped)."""
    rows=[];seen=set()
    for line in text.splitlines():
        m=LINE.match(line)
        if not m:continue
        label,rva,module=m.group(1),int(m.group(2),16),m.group(3)
        key=(label.replace('ANDRODOS_RESOURCE_','ANDRODOS_'),rva,module)
        if key in seen:continue
        seen.add(key)
        rows.append({'line':label,'module':module,'rva':'0x%x'%rva,'symbol':symbols.name(module,rva)})
    return rows

def crash_lines(text):
    """The engine's fault summary: the exception code and the faulting pc."""
    return [l for l in text.splitlines() if l.startswith(('ANDRODOS_ENGINE_FAULT','ANDRODOS_ART_CRASH','ANDRODOS_RESOURCE_NATIVE_FAULT','AppContainer child exit'))][:8]

def crash_report(text,symbols):
    """None when the log has no native fault; else the summary and the named frames."""
    summary=crash_lines(text)
    if not any(l.startswith(('ANDRODOS_ENGINE_FAULT','ANDRODOS_ART_CRASH','ANDRODOS_RESOURCE_NATIVE_FAULT')) for l in summary):return None
    return {'summary':summary,'frames':symbolize_log(text,symbols)[:48]}

# Minidump (minidumpapiset.h): the streams read here.
THREAD_LIST,MODULE_LIST,EXCEPTION,THREAD_NAMES=3,4,6,24
def read_minidump(path):
    data=Path(path).read_bytes()
    if data[:4]!=b'MDMP':raise ValueError('not a minidump')
    count,directory=struct.unpack_from('<II',data,8)
    streams={}
    for index in range(count):
        kind,size,rva=struct.unpack_from('<III',data,directory+12*index)
        streams.setdefault(kind,(size,rva))
    def string(rva):
        length=struct.unpack_from('<I',data,rva)[0]
        return data[rva+4:rva+4+length].decode('utf-16-le',errors='replace')
    modules=[]
    if MODULE_LIST in streams:
        _,rva=streams[MODULE_LIST];n=struct.unpack_from('<I',data,rva)[0]
        for i in range(n):
            base,size=struct.unpack_from('<QI',data,rva+4+108*i);name_rva=struct.unpack_from('<I',data,rva+4+108*i+20)[0]
            modules.append({'base':base,'size':size,'name':string(name_rva).replace('/','\\').split('\\')[-1]})
    def context(rva):  # AMD64 CONTEXT: Rsp at 0x98, Rip at 0xF8
        rsp=struct.unpack_from('<Q',data,rva+0x98)[0];rip=struct.unpack_from('<Q',data,rva+0xF8)[0]
        return rip,rsp
    threads=[]
    if THREAD_LIST in streams:
        _,rva=streams[THREAD_LIST];n=struct.unpack_from('<I',data,rva)[0]
        for i in range(n):
            tid,_,_,_,teb,start,size,mem_rva,ctx_size,ctx_rva=struct.unpack_from('<IIIIQQIIII',data,rva+4+48*i)
            rip,rsp=context(ctx_rva) if ctx_size>=0x100 else (0,0)
            threads.append({'tid':tid,'stack_start':start,'stack':data[mem_rva:mem_rva+size],'rip':rip,'rsp':rsp})
    names={}
    if THREAD_NAMES in streams:
        _,rva=streams[THREAD_NAMES];n=struct.unpack_from('<I',data,rva)[0]
        for i in range(n):
            tid,name_rva=struct.unpack_from('<IQ',data,rva+4+12*i)
            try:names[tid]=string(name_rva)
            except Exception:pass
    exception=None
    if EXCEPTION in streams:
        _,rva=streams[EXCEPTION]
        tid=struct.unpack_from('<I',data,rva)[0];code,flags,record,address,params=struct.unpack_from('<IIQQI',data,rva+8)
        info=struct.unpack_from('<15Q',data,rva+8+32)
        ctx_size,ctx_rva=struct.unpack_from('<II',data,rva+8+152)
        rip,rsp=context(ctx_rva) if ctx_size>=0x100 else (0,0)
        exception={'tid':tid,'code':'0x%08x'%code,'address':'0x%x'%address,'information':['0x%x'%v for v in info[:params]],'rip':rip,'rsp':rsp}
    return {'modules':modules,'threads':threads,'names':names,'exception':exception}

def locate(modules,address):
    for m in modules:
        if m['base']<=address<m['base']+m['size']:return m
    return None

def dump_report(path,symbols,frames=32):
    """Every thread: where it was (its registers; the faulting thread's from the
    exception) and the return-address candidates on its stack, named."""
    dump=read_minidump(path);modules=dump['modules'];exception=dump['exception']
    def where(address):
        m=locate(modules,address)
        if not m:return {'address':'0x%x'%address}
        rva=address-m['base'];return {'module':m['name'],'rva':'0x%x'%rva,'symbol':symbols.name(m['name'],rva)}
    out={'exception':exception and {k:v for k,v in exception.items() if k not in ('rip','rsp')},'threads':[]}
    for t in dump['threads']:
        rip,rsp=(exception['rip'],exception['rsp']) if exception and exception['tid']==t['tid'] else (t['rip'],t['rsp'])
        candidates=[];stack=t['stack'];offset=max(0,rsp-t['stack_start']) if rsp>=t['stack_start'] else 0
        for i in range(offset-offset%8,len(stack)-7,8):
            value=struct.unpack_from('<Q',stack,i)[0];m=locate(modules,value)
            if not m or not (m['name'].lower().startswith('androdos') or m['name'].lower() in ('libglesv2.dll','libegl.dll')):continue
            rva=value-m['base'];name=symbols.name(m['name'],rva)
            if symbols.tables.get(m['name'].lower()) and not name:continue
            candidates.append({'module':m['name'],'rva':'0x%x'%rva,'symbol':name})
            if len(candidates)>=frames:break
        out['threads'].append({'tid':t['tid'],'name':dump['names'].get(t['tid']),'faulting':bool(exception and exception['tid']==t['tid']),
            'pc':where(rip),'stack_candidates':candidates})
    out['threads'].sort(key=lambda t:not t['faulting'])
    return out

def main():
    p=argparse.ArgumentParser(description=__doc__,formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--symbols',nargs='+',required=True);p.add_argument('--log');p.add_argument('--dump');p.add_argument('--frames',type=int,default=32)
    a=p.parse_args();symbols=Symbols(a.symbols)
    if not (a.log or a.dump):p.error('--log or --dump')
    if a.log:print(json.dumps(crash_report(Path(a.log).read_text(encoding='utf-8',errors='replace'),symbols),indent=2))
    if a.dump:print(json.dumps(dump_report(a.dump,symbols,a.frames),indent=2))
if __name__=='__main__':main()
