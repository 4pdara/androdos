"""Find Java native methods of the runtime image that nothing registers.

An app that calls one dies with UnsatisfiedLinkError (AndroidCharacter.getMirror,
23 December 2026). This compares every `native` method of the classes in the
runtime image with every registration table compiled into the native modules:
ART's own, libcore's, the original framework JNI, and AndroDos' own.

A method that is knowingly missing stands in art/framework/natives-allowed.json
with its reason. A gap that is not there fails the audit, and so does an entry
that is no longer missing. This reads files only: it does not prove that a
registration runs, which the Framework probe on Windows shows.
"""
import argparse,fnmatch,json,re,struct,sys,zipfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
ALLOWED=ROOT/'art/framework/natives-allowed.json'
# Our own modules, as they are in this checkout (tests and probes left out).
OWN=['art/windows/java','art/framework/windows','art/framework/webview/bridge']
SOURCES={'.c','.cc','.cpp','.h','.hpp','.inc'}

def require(ok,message):
    if not ok:raise ValueError(message)

def natives(data):
    """The class name, and (name, descriptor, is public or protected) of each native method."""
    count=struct.unpack_from('>H',data,8)[0];pool=[None]*count;at=10;i=1
    while i<count:
        tag=data[at]
        if tag==1:
            size=struct.unpack_from('>H',data,at+1)[0];pool[i]=data[at+3:at+3+size].decode('utf-8','replace');at+=3+size
        elif tag in (7,8,16,19,20):pool[i]=struct.unpack_from('>H',data,at+1)[0];at+=3
        elif tag in (3,4,9,10,11,12,17,18):at+=5
        elif tag in (5,6):at+=9;i+=1
        elif tag==15:at+=4
        else:raise ValueError('Unsupported Java pool tag: '+str(tag))
        i+=1
    name=pool[pool[struct.unpack_from('>H',data,at+2)[0]]];at+=6
    at+=2+2*struct.unpack_from('>H',data,at)[0];found=[]
    for methods in (False,True):
        members=struct.unpack_from('>H',data,at)[0];at+=2
        for _ in range(members):
            access,member,descriptor,attributes=struct.unpack_from('>4H',data,at);at+=8
            for _ in range(attributes):at+=6+struct.unpack_from('>I',data,at+2)[0]
            if methods and access&0x100:found.append((pool[member],pool[descriptor],bool(access&5)))
    return name,found

def jar_natives(jars):
    rows={}
    for jar in jars:
        with zipfile.ZipFile(jar) as archive:
            for entry in archive.namelist():
                if not entry.endswith('.class'):continue
                name,found=natives(archive.read(entry))
                if found:
                    require(name not in rows,'Two classes with natives of one name: '+name)
                    rows[name]={'jar':jar.name,'methods':found}
    return rows

TOKEN=re.compile(r'"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'|/\*.*?\*/|//[^\n]*|\b[A-Za-z_]\w*',re.S)
TEXT=r'"((?:\\.|[^"\\])*)"'
def windows_only(text):
    """Without the parts that a build for Windows leaves out (#ifndef _WIN32)."""
    kept=[];stack=[]
    for line in text.splitlines():
        rule=re.match(r'\s*#\s*(ifndef|ifdef|if|else|elif|endif)\b\s*(\w*)',line)
        if rule and rule[1] in ('if','ifdef','ifndef'):stack.append(rule[1]=='ifndef' and rule[2]=='_WIN32')
        elif rule and rule[1]=='else' and stack:
            stack[-1]=False if stack[-1] else stack[-1]
        elif rule and rule[1]=='endif' and stack:stack.pop()
        if not any(stack):kept.append(line)
    return '\n'.join(kept)

def clean(text):
    text=windows_only(text.replace('\\\n',' '))
    text=text.replace('TO_STRING(JNI_JARJAR_PREFIX)','"com/android/"')  # Conscrypt's NativeRef types
    text=TOKEN.sub(lambda m:' ' if m[0].startswith(('//','/*')) else m[0],text)
    names={}
    # Macros and constants that are string literals: "(" FD "I)V".
    for name,value in re.findall(r'#\s*define\s+(\w+)[ \t]+("[^\n]*")[ \t]*$',text,re.M):names[name]=value
    # At file scope only: a local variable's name (type, name) is used all over.
    for name,value in re.findall(r'^(?:static|const|constexpr)\b[^\n=;(]*?\bchar\s*(?:const\s*)?\*?\s*(?:const\s+)?(\w+)\s*(?:\[\])?\s*=\s*('+TEXT.replace('(','(?:',1)+r')\s*;',text,re.M):names[name]=value
    for _ in range(3):text=re.sub(TOKEN,lambda m:names.get(m[0],m[0]),text)
    one=r'"(?:\\.|[^"\\\n])*"'  # adjacent literals are one string
    return re.sub(one+r'(?:\s*'+one+r')+',lambda m:'"'+''.join(part[1:-1] for part in re.findall(one,m[0]))+'"',text)

def pairs_in(text):
    pairs=set(re.findall(r'"([\w$<>]+)"\s*,\s*"([!]?\([^"]*\)[^"\s]+)"',text))
    # Macros that name the function: NATIVE_METHOD(Class, name, "(I)V"), CONSCRYPT_NATIVE_METHOD(name, "(I)V").
    pairs|=set(re.findall(r'\b[A-Z][A-Z0-9_]*\(\s*(?:[\w$]+\s*,\s*)?(\w+)\s*,\s*\(?"([!]?\([^"]*\)[^"\s]+)"',text))
    return {(name,sig.lstrip('!')) for name,sig in pairs}

CLASS=r'"L?((?:[\w$]+/)+[\w$]+);?"'
def registrations(text):
    """What one cleaned source file registers: {class: {(name, descriptor)}}, and its Java_* exports.

    A table goes to the classes it is passed with (bind(env, "a/B", table)). Any
    other goes to every class the file names, which can hide a gap but never
    invents one."""
    bound={};pattern=r'\bJNINativeMethod\s+(\w+)\s*\[\w*\]\s*=\s*\{(.*?)\}\s*;'
    names=[name for name,_ in re.findall(pattern,text,re.S)]
    def table(m):
        users=[] if names.count(m[1])>1 else re.findall(CLASS+r'[^;"{}]*?\b'+m[1]+r'\b',text)
        if not users:return m[0]
        for name in users:bound.setdefault(name,set()).update(pairs_in(m[2]))
        return ' '
    rest=re.sub(pattern,table,text,flags=re.S)
    others=pairs_in(rest)
    for name in re.findall(CLASS,text):bound.setdefault(name,set()).update(others)
    # The platform's Conscrypt is the original's under another package (jarjar).
    for name in [n for n in bound if n.startswith('org/conscrypt/')]:bound.setdefault('com/android/'+name,set()).update(bound[name])
    return bound,set(re.findall(r'\bJava_(\w+)\s*\(',text))

def mangle(name):return ''.join({'_':'_1','/':'_','.':'_','$':'_00024'}.get(c,c) for c in name)

def uncalled(texts):
    """Registration functions that are defined, and never named anywhere else."""
    body=re.compile(r'^(?:static\s+)?(?:int|bool|void|jint)\s+(?:android::)?((?:register_|Register|AndroDosRegister)\w+)\s*\(\s*(?:C?JNIEnv|JavaVM)\s*\*[^;{]*\)\s*\{',re.M)
    defined={}
    for file,text in texts.items():
        for name in body.findall(text):defined.setdefault(name,[]).append(file)
    declaration=re.compile(r'(?m)^[ \t]*(?:extern\s+(?:"C"\s+)?)?(?:static\s+)?(?:int|bool|void|jint)\s+(?:android::)?\w+\s*\([^;{}()]*\)\s*;')
    words={word for text in texts.values() for word in re.findall(r'\w+',declaration.sub('',body.sub('{',text)))}
    # REG_JNI-style tables name the function without a call; a string is a GetProcAddress.
    return {name:files for name,files in defined.items() if name not in words}

def compiled_sources(builds):
    """Original (not our own) sources that the builds compiled, from their reports."""
    files={}
    for build in builds:
        report=json.loads((build/'report.json').read_text())
        for row in report['sources']:
            require(row.get('exit',0)==0,'A source that did not compile: '+row['file'])
            path=None
            if 'command' in row:
                command=row['command']
                path=Path(command[command.index('-c')+1])
            else:
                for base in [build,*sorted(build.glob('*jni*')),build/'source',build/'dex/source']:
                    if (base/row['file']).is_file():path=base/row['file'];break
                if path is None:  # named by its group, compiled from the patched copy beside it
                    same=[x/Path(row['file']).name for x in sorted(build.glob('*jni*')) if (x/Path(row['file']).name).is_file()]
                    if '/' in row['file'] and len(same)==1:path=same[0]
            if path is None:continue
            if not path.is_absolute():path=ROOT/path
            files[str(path)]=path
    return files

def main():
    p=argparse.ArgumentParser(description=__doc__,formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--jar',action='append',required=True,help='a class jar of the runtime image (framework.classes.jar, <boot library>.classes.jar)')
    p.add_argument('--build',action='append',required=True,help='output of a native build with report.json (runtime, java-native, media codec, resource JNI)')
    p.add_argument('--source',action='append',default=[],help='an original JNI source whose build report names no path (the PDF client, Conscrypt)')
    p.add_argument('--output',required=True)
    p.add_argument('--list',action='store_true',help='print each missing method')
    a=p.parse_args()
    declared=jar_natives([Path(j) for j in a.jar])
    files={}
    for path in compiled_sources([Path(b) for b in a.build]).values():
        parts=str(path).replace('\\','/')
        if any('/'+own+'/' in parts and '/artifacts/' not in parts for own in OWN):continue  # read from this checkout below
        require(path.is_file(),'Compiled source is gone: '+str(path))
        files[parts]=path.read_text(errors='replace')
    for source in a.source:files[source]=Path(source).read_text(errors='replace')
    for own in OWN:
        for path in sorted((ROOT/own).rglob('*')):
            if path.suffix in SOURCES:files[str(path.relative_to(ROOT))]=path.read_text(errors='replace')
    files={name:clean(text) for name,text in files.items()}
    by_class={};exported=set()
    for text in files.values():
        bound,names=registrations(text);exported|=names
        for name,pairs in bound.items():by_class.setdefault(name,set()).update(pairs)
    missing=[]
    for name,row in sorted(declared.items()):
        bound=by_class.get(name,set())
        for method,descriptor,public in row['methods']:
            if (method,descriptor) in bound:continue
            symbol=mangle(name)+'_'+mangle(method)
            if any(e==symbol or e.startswith(symbol+'__') for e in exported):continue
            missing.append({'class':name,'method':method,'descriptor':descriptor,'public':public,'jar':row['jar'],'class_bound':bool(bound)})
    allowed=json.loads(ALLOWED.read_text()) if ALLOWED.is_file() else {'missing':[]}
    used=set();unexpected=[]
    for row in missing:
        for index,rule in enumerate(allowed['missing']):
            if fnmatch.fnmatchcase(row['class'],rule['class']) and ('methods' not in rule or row['method'] in rule['methods'] or row['method']+row['descriptor'] in rule['methods']):
                used.add((index,None) if 'methods' not in rule else (index,row['method'] if row['method'] in rule['methods'] else row['method']+row['descriptor']));break
        else:unexpected.append(row)
    stale=[]
    for index,rule in enumerate(allowed['missing']):
        require(rule.get('reason'),'A missing native needs its reason: '+rule['class'])
        for method in rule.get('methods',[None]):
            if (index,method) not in used:stale.append(rule['class']+(' '+method if method else ''))
    never=uncalled(files)
    total=sum(len(r['methods']) for r in declared.values())
    never={k:v for k,v in never.items() if k not in allowed.get('uncalled',{})}
    report={'passed':not unexpected and not stale and not never,'classes':len(declared),'natives':total,'registered':total-len(missing),'known_missing':len(missing)-len(unexpected),
            'unexpected':unexpected,'stale_allowance':stale,'registration_never_called':never,'missing':missing}
    Path(a.output).write_text(json.dumps(report,indent=1)+'\n')
    if a.list:
        for row in missing:print(row['class'],row['method']+row['descriptor'],'public' if row['public'] else '','' if row['class_bound'] else 'whole-class')
    print(json.dumps({k:(v if not isinstance(v,(list,dict)) else len(v)) for k,v in report.items()}))
    for row in unexpected[:200]:print('MISSING NATIVE',row['class']+'.'+row['method']+row['descriptor'],file=sys.stderr)
    for text in stale:print('ALLOWED BUT NOT MISSING',text,file=sys.stderr)
    for name,where in never.items():print('REGISTRATION NEVER CALLED',name,where,file=sys.stderr)
    return 0 if report['passed'] else 1
if __name__=='__main__':sys.exit(main())
