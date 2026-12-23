"""Fetch tree-locked original Framework sources without claiming build or execution."""
import time,argparse,base64,gzip,hashlib,importlib.util,io,json,shutil,tarfile,tempfile,urllib.request
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]
spec=importlib.util.spec_from_file_location('source_safety',ROOT/'scripts/art-vm-sources.py')
safety=importlib.util.module_from_spec(spec);spec.loader.exec_module(safety)
def require(value,message):
    if not value:raise ValueError(message)
def sha(path):return hashlib.sha256(path.read_bytes()).hexdigest()
def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--output',required=True);p.add_argument('--cache',required=True)
    p.add_argument('--profile',choices=['resources','graphics','hwui','sqlite','conscrypt','cacerts','tzdata','sounds','bionic-libm','bionic-libz','bionic-libc','media','mediacodec','connectivity','appgl','opensles','pdf','apachehttp','calendar'],default='resources');a=p.parse_args()
    out=Path(a.output).resolve();out.mkdir(parents=True,exist_ok=False);cache=Path(a.cache).resolve();cache.mkdir(parents=True,exist_ok=True)
    lock_path=ROOT/'art/framework'/{'resources':'native-inputs.lock.json','graphics':'graphics-inputs.lock.json','hwui':'hwui-inputs.lock.json','sqlite':'sqlite-inputs.lock.json','conscrypt':'conscrypt-inputs.lock.json','cacerts':'cacerts-inputs.lock.json','tzdata':'tzdata-inputs.lock.json','sounds':'sounds-inputs.lock.json','bionic-libm':'bionic-libm-inputs.lock.json','bionic-libz':'bionic-libz-inputs.lock.json','bionic-libc':'bionic-libc-inputs.lock.json','media':'media-inputs.lock.json','mediacodec':'media-codec-inputs.lock.json','connectivity':'connectivity-inputs.lock.json','appgl':'app-gl-inputs.lock.json','opensles':'opensles-inputs.lock.json','pdf':'pdf-inputs.lock.json','apachehttp':'apache-http-inputs.lock.json','calendar':'calendar-inputs.lock.json'}[a.profile];lock=json.loads(lock_path.read_text())
    report={'verified':False,'compiled':False,'linked':False,'art_vm_created':False,'java_executed':False,'ui_verified':False,
            'lock_sha256':sha(lock_path),'archives':[]};manifest=[]
    def save():(out/'report.json').write_text(json.dumps(report,indent=2)+'\n')
    save()
    try:
        for item in lock['archives']:
            dest=safety.safe_path(item['destination']);name=safety.safe_path(item['archive'])
            require(len(name.parts)==1,'Cache name must be a basename')
            expected='https://android.googlesource.com/'+item['project']+'/+archive/'+item['commit']+('/'+item['subdirectory'] if item['subdirectory'] else '')+'.tar.gz'
            require(item['url']==expected,'Unexpected original source origin')
            archive=cache/name
            if archive.exists():
                require(archive.is_file() and not archive.is_symlink(),'Invalid cached source archive')
                require(archive.stat().st_size<=item['max_archive_bytes'],'Cached archive too large');data=archive.read_bytes()
            else:
                # googlesource answers bursts from hosted runners with 503: back off.
                for attempt in range(6):
                    try:
                        with urllib.request.urlopen(expected,timeout=30) as response:data=response.read(item['max_archive_bytes']+1)
                        break
                    except OSError:
                        if attempt==5:raise
                        time.sleep(15*2**attempt)
            require(len(data)<=item['max_archive_bytes'],'Compressed source limit exceeded')
            rows=[];files=[];links=[];seen=set();total=0
            with tempfile.TemporaryDirectory(prefix='source-',dir=out) as temporary:
                stage=Path(temporary)
                with gzip.GzipFile(fileobj=io.BytesIO(data)) as stream,tarfile.open(fileobj=safety.BoundedReader(stream,256*1024*1024),mode='r|') as tar:
                    for index,member in enumerate(tar):
                        require(index<100000,'Source entry limit exceeded');path=safety.safe_path(member.name)
                        require(path.as_posix() not in seen,'Duplicate source member');seen.add(path.as_posix())
                        if member.isfile():
                            total+=member.size;require(member.size<=32*1024*1024 and total<=256*1024*1024,'Expanded source limit exceeded')
                            body=tar.extractfile(member).read();require(len(body)==member.size,'Truncated source member')
                            digest=hashlib.sha256(body).hexdigest();rows.append([member.name,'file',member.mode&0o777,member.size,digest])
                            target=stage/path;target.parent.mkdir(parents=True,exist_ok=True);target.write_bytes(body)
                            files.append({'file':('source'/dest/path).as_posix(),'bytes':len(body),'sha256':digest})
                        elif member.issym() or member.islnk():
                            rows.append([member.name,'symlink' if member.issym() else 'hardlink',member.linkname]);links.append({'file':member.name,'target':member.linkname,'materialized':False})
                        else:require(member.isdir(),'Unsupported source member')
                tree=hashlib.sha256(json.dumps(sorted(rows),separators=(',',':')).encode()).hexdigest()
                require(tree==item['tree_sha256'],'Changed original source tree: '+str(dest))
                destination=out/'source'/dest;require(not destination.exists(),'Overlapping source destinations');destination.parent.mkdir(parents=True,exist_ok=True);shutil.move(str(stage),destination)
                # Gitiles gzip/tar timestamps can vary. The canonical complete
                # tree is authoritative; record the actual transport hash too.
                if not archive.exists():
                    with tempfile.NamedTemporaryFile(dir=cache,delete=False) as f:f.write(data);temporary_cache=Path(f.name)
                    temporary_cache.replace(archive)
                manifest+=files;report['archives'].append({'destination':str(dest),'tree_sha256':tree,'received_archive_sha256':hashlib.sha256(data).hexdigest(),'files':len(files),'links':links})
        for item in lock.get('files',[]):
            source=safety.safe_path(item['file']);destination=safety.safe_path(item['destination'])
            require(item['bytes']<=16*1024*1024,'JNI source file size limit')
            url='https://android.googlesource.com/'+item['project']+'/+/'+item['commit']+'/'+source.as_posix()+'?format=TEXT'
            cached=cache/('file-'+item['sha256'])
            if cached.exists():
                require(cached.is_file() and not cached.is_symlink() and cached.stat().st_size==item['bytes'],'Invalid cached JNI source');body=cached.read_bytes()
            else:
                # As for the archives: googlesource answers bursts with 429/503, back off.
                for attempt in range(6):
                    try:
                        with urllib.request.urlopen(url,timeout=30) as response:encoded=response.read(item['bytes']*2+1024)
                        body=base64.b64decode(encoded);break
                    except OSError:
                        if attempt==5:raise
                        time.sleep(15*2**attempt)
            require(len(body)==item['bytes'] and hashlib.sha256(body).hexdigest()==item['sha256'],'Changed original JNI source')
            target=out/'source'/destination;require(not target.exists(),'Overlapping JNI source');target.parent.mkdir(parents=True,exist_ok=True);target.write_bytes(body)
            if not cached.exists():
                with tempfile.NamedTemporaryFile(dir=cache,delete=False) as f:f.write(body);temp=Path(f.name)
                temp.replace(cached)
            manifest.append({'file':('source'/destination).as_posix(),'bytes':len(body),'sha256':item['sha256']})
        (out/'source-manifest.json').write_text(json.dumps(manifest,indent=2)+'\n');report.update(verified=True,files=len(manifest))
    except BaseException as e:report['error']=str(e);raise
    finally:save()
    print(json.dumps({k:report[k] for k in ['verified','files','compiled','java_executed','ui_verified']}))
if __name__=='__main__':main()
