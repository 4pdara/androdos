"""Symbolize AndroDos crash reports (A5 stability).

The engine's fault lines (ANDRODOS_ENGINE_CRASH, ANDRODOS_BACKTRACE,
ANDRODOS_STACK_CANDIDATE, ANDRODOS_RESOURCE_STACK_CANDIDATE: a module name and
an RVA each) are named with the code symbols the builds record by RVA
(native-symbols.json: framework-jni-windows-build.py for the resource module,
art-vm-windows-java-build.py for the VM modules). The MinGW-built modules have
no PDB; these tables are their symbols.

  crash-symbolize.py --symbols A.json [B.json ...] --log stderr.log
"""
import argparse,bisect,json,re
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
    """The engine's fault summary: the exception code and the faulting pc; for arm64 app code, its own report."""
    return [l for l in text.splitlines() if l.startswith(('ANDRODOS_ENGINE_FAULT','ANDRODOS_ART_CRASH','ANDRODOS_RESOURCE_NATIVE_FAULT','ANDRODOS_APP_NATIVE_CRASH','AppContainer child exit'))][:8]

def crash_report(text,symbols):
    """None when the log has no native fault; else the summary and the named frames."""
    summary=crash_lines(text)
    if not any(l.startswith(('ANDRODOS_ENGINE_FAULT','ANDRODOS_ART_CRASH','ANDRODOS_RESOURCE_NATIVE_FAULT','ANDRODOS_APP_NATIVE_CRASH')) for l in summary):return None
    return {'summary':summary,'frames':symbolize_log(text,symbols)[:48]}

def main():
    p=argparse.ArgumentParser(description=__doc__,formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--symbols',nargs='+',required=True);p.add_argument('--log',required=True)
    a=p.parse_args();symbols=Symbols(a.symbols)
    print(json.dumps(crash_report(Path(a.log).read_text(encoding='utf-8',errors='replace'),symbols),indent=2))
if __name__=='__main__':main()
