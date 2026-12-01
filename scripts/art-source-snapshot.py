"""Download hash-locked real AOSP inputs for ART compilation diagnostics."""
if not __debug__:
    raise RuntimeError('Optimized Python disables required validation; run without -O')
from pathlib import Path, PurePosixPath
import argparse, concurrent.futures, hashlib, io, json, tarfile, time, urllib.request
p=argparse.ArgumentParser();p.add_argument('--output',required=True);p.add_argument('--archive-cache');a=p.parse_args()
root=Path(__file__).resolve().parents[1]; lock=json.loads((root/'art/source-inputs.lock.json').read_text());out=Path(a.output);out.mkdir(parents=True,exist_ok=True)
manifest=[]; links=[]
def fetch(spec):
    cached=Path(a.archive_cache)/spec['archive'] if a.archive_cache else None
    if cached and cached.exists(): data=cached.read_bytes()
    else:
        for attempt in range(3):
            try:
                with urllib.request.urlopen(spec['url'],timeout=50) as r:data=r.read(64*1024*1024+1)
                break
            except OSError:
                if attempt==2:raise
                time.sleep(attempt+1)
    assert len(data)<=64*1024*1024
    rows=[]
    with tarfile.open(fileobj=io.BytesIO(data),mode='r:gz') as archive:
        for member in archive.getmembers():
            if member.isfile(): rows.append([member.name,'file',member.mode&0o777,member.size,hashlib.sha256(archive.extractfile(member).read()).hexdigest()])
            elif member.issym() or member.islnk(): rows.append([member.name,'symlink' if member.issym() else 'hardlink',member.linkname])
            elif not member.isdir(): raise ValueError(member.name)
    tree=hashlib.sha256(json.dumps(sorted(rows),separators=(',',':')).encode()).hexdigest()
    assert tree==spec['tree_sha256'],spec['destination']
    return spec,data
with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
    for spec,data in pool.map(fetch,lock['archives']):
        dest=out/'source'/spec['destination'];dest.mkdir(parents=True,exist_ok=True)
        with tarfile.open(fileobj=io.BytesIO(data),mode='r:gz') as archive:
            members=archive.getmembers();byname={m.name:m for m in members}
            for member in members:
                path=PurePosixPath(member.name)
                assert not path.is_absolute() and '..' not in path.parts and '\\' not in member.name
                if path.parts and path.parts[0] in spec.get('exclude_prefixes',[]):continue
                if member.isdir():continue
                source=member
                if member.issym() or member.islnk():
                    # Preserve provenance and materialize only archive-local file links.
                    link=PurePosixPath(member.linkname)
                    target=path.parent/link if member.issym() else link
                    parts=[]
                    for part in target.parts:
                        if part=='..':
                            if not parts:break
                            parts.pop()
                        elif part!='.':parts.append(part)
                    else:
                        source=byname.get('/'.join(parts))
                        if source and source.isfile():
                            links.append({'path':spec['destination']+'/'+member.name,'target':member.linkname,'materialized':True})
                        else:source=None
                        if source is not None:pass
                    if source is member or source is None:
                        links.append({'path':spec['destination']+'/'+member.name,'target':member.linkname,'materialized':False});continue
                assert source.isfile(),member.name
                assert source.size<=32*1024*1024
                content=archive.extractfile(source).read();file=dest.joinpath(*path.parts);file.parent.mkdir(parents=True,exist_ok=True);file.write_bytes(content)
                manifest.append({'file':str(file.relative_to(out)).replace('\\','/'),'bytes':len(content),'sha256':hashlib.sha256(content).hexdigest()})
(out/'source-manifest.json').write_text(json.dumps(manifest,indent=2)+'\n')
(out/'source-inputs.lock.json').write_text(json.dumps(lock,indent=2)+'\n')
(out/'snapshot-report.json').write_text(json.dumps({'art_commit':lock['art_commit'],'archives_verified':len(lock['archives']),'files':len(manifest),'bytes':sum(f['bytes'] for f in manifest),'links':links,'complete_soong_checkout':False},indent=2)+'\n')
print(f'Verified {len(lock["archives"])} archives and {len(manifest)} source files; not a complete Soong checkout')
