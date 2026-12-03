"""Inspect packaged native CPU requirements. This never installs or runs an APK."""
import argparse,hashlib,json,struct,zipfile
from pathlib import Path,PurePosixPath
ABIS={'x86_64':(2,62),'arm64-v8a':(2,183),'armeabi-v7a':(1,40),'armeabi':(1,40),'x86':(1,3),'riscv64':(2,243)}
def require(value,message):
    if not value:raise ValueError(message)
def audit(path):
    path=Path(path);require(path.is_file() and path.stat().st_size<=1024**3,'APK input size limit')
    digest=hashlib.sha256()
    with path.open('rb') as f:
        while block:=f.read(1024*1024):digest.update(block)
    libraries=[];names=set();folded={};case_aliases=[];expanded=0;dex=[];unknown=[]
    with zipfile.ZipFile(path) as archive:
        require(len(archive.infolist())<=100000,'APK entry count limit')
        for entry in archive.infolist():
            name=entry.filename;p=PurePosixPath(name)
            require(name and not p.is_absolute() and p.as_posix()==name.rstrip('/') and '..' not in p.parts and '\\' not in name and '\x00' not in name and ':' not in name,'Unsafe APK member')
            require(name not in names,'Duplicate APK archive name');names.add(name)
            # Android resource names are case-sensitive inside the archive. We
            # never extract them here; preserve valid APKs and expose collisions
            # which a Windows filesystem-based installer would need to avoid.
            key=name.casefold()
            if key in folded:case_aliases.append([folded[key],name])
            else:folded[key]=name
            expanded+=entry.file_size;require(entry.file_size<=1024**3 and expanded<=4*1024**3,'APK expansion limit')
            require((entry.external_attr>>16)&0o170000!=0o120000,'APK symlink member')
            if entry.is_dir():continue
            if len(p.parts)==1 and (name=='classes.dex' or (name.startswith('classes') and name.endswith('.dex') and name[7:-4].isdigit())):dex.append(name)
            if p.parts[0]!='lib':continue
            if len(p.parts)!=3 or not name.endswith('.so') or p.parts[1] not in ABIS:
                unknown.append(name);continue
            abi=p.parts[1]
            with archive.open(entry) as member:header=member.read(64)
            require(len(header)>=52 and header[:4]==b'\x7fELF' and header[5:7]==b'\x01\x01','Invalid packaged ELF identification: '+name)
            bits,machine=ABIS[abi]
            require(header[4]==bits and struct.unpack_from('<HHI',header,16)==(3,machine,1),'Packaged ELF disagrees with its ABI directory: '+name)
            require(bits!=2 or len(header)>=64,'Truncated ELF64 header')
            libraries.append({'file':name,'library':p.parts[2],'abi':abi,'elf_class':bits,'elf_machine':machine,'bytes':entry.file_size})
    by_name={}
    for row in libraries:by_name.setdefault(row['library'],set()).add(row['abi'])
    missing_x64=sorted(name for name,abis in by_name.items() if 'x86_64' not in abis)
    arm_missing_x64=sorted(name for name,values in by_name.items() if 'x86_64' not in values and any(abi.startswith('arm') for abi in values))
    abis=sorted({row['abi'] for row in libraries});arm=any(a.startswith('arm') for a in abis)
    if unknown:assessment='nonstandard-native-payload-needs-review'
    elif not libraries:assessment='no-packaged-native-libraries' if dex else 'no-executable-payload-identified'
    elif not missing_x64:assessment='x86_64-variants-present-for-all-packaged-library-names'
    elif arm and not any(a in ['x86','x86_64','riscv64'] for a in abis):assessment='arm-only-packaged-native-code'
    else:assessment='incomplete-x86_64-native-library-coverage'
    return {'apk_sha256':digest.hexdigest(),'inspection_only':True,'signature_authenticated':False,
        'apk_execution_proven':False,'native_execution_proven':False,'android_apk_supported':False,
        'target_host':'Windows x64','arm_to_x64_translation_available':False,'assessment':assessment,
        'packaged_abis':abis,'dex_files':sorted(dex),'native_libraries':libraries,
        'library_abi_matrix':{name:sorted(values) for name,values in sorted(by_name.items())},
        'windows_filesystem_case_aliases':case_aliases,
        'library_names_without_x86_64_variant':missing_x64,'arm_library_names_without_x86_64_variant':arm_missing_x64,'nonstandard_native_entries':unknown,
        'requires_translation_to_execute_packaged_arm_code':bool(arm_missing_x64),
        'limits':'ABI metadata does not prove ELF dependency closure, JNI compatibility, code reachability or application support. Libraries may be optional or loaded dynamically outside lib/. ARM execution needs an in-engine instruction translator plus matching TLS, ABI, syscall and JNI bridges; a Windows ARM64 host port does not provide translation on an x64 CPU.'}
def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('apk');p.add_argument('--output');a=p.parse_args();r=audit(a.apk)
    data=json.dumps(r,indent=2)+'\n'
    if a.output:Path(a.output).write_text(data)
    print(data,end='')
if __name__=='__main__':main()
