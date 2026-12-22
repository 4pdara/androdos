"""Fetch unmodified, hash-pinned OFL font data and its bundled license notices,
and make the pinned derived fonts: a subset of a pinned source font, cut with
the pinned fontTools wheel; the result must equal its pinned SHA-256."""
import argparse,hashlib,io,json,sys,urllib.request
from pathlib import Path,PurePosixPath
ROOT=Path(__file__).resolve().parents[1]
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def require(value,message):
    if not value:raise ValueError(message)
def safe_asset(name):
    path=PurePosixPath(name);require(not path.is_absolute() and '..' not in path.parts and path.as_posix()==name,'Unsafe font asset path')
    return path
def fetch(row,prefix,limit):
    """Downloads a pinned file; its URL, size and SHA-256 must be the lock's."""
    require(row['url'].startswith(prefix) and 0<row['bytes']<limit,'Unpinned font origin or size: '+row['url'])
    with urllib.request.urlopen(row['url'],timeout=120) as response:data=response.read(row['bytes']+1)
    require(len(data)==row['bytes'] and hashlib.sha256(data).hexdigest()==row['sha256'],'Changed pinned file: '+row['url'])
    return data
def font_assets(lock):
    """Every asset the font data holds (the signed fixture and the system
    fonts carry exactly these): the pinned files, then each derived font and
    its licence notice."""
    rows=[{'asset':r['asset'],'bytes':r['bytes'],'sha256':r['sha256']} for r in lock['files']]
    for d in lock.get('derived',[]):
        rows.append({'asset':d['asset'],'bytes':d['bytes'],'sha256':d['sha256']})
        rows.append({'asset':d['license_asset'],'bytes':d['license_file']['bytes'],'sha256':d['license_file']['sha256']})
    return rows
def subset(derived,source,wheel,work):
    """The derived font: the source font cut to the pinned Unicode ranges with
    fontTools from the pinned wheel (imported from the verified file only)."""
    wheel_path=work/'fonttools.whl';wheel_path.write_bytes(wheel)
    sys.path.insert(0,str(wheel_path))
    try:
        from fontTools import subset as subsetter
        from fontTools.ttLib import TTFont
        require(Path(subsetter.__file__).resolve().is_relative_to(wheel_path.resolve()),'fontTools not loaded from the pinned wheel')
    finally:
        sys.path.remove(str(wheel_path))
    font=TTFont(io.BytesIO(source),recalcTimestamp=False,lazy=False)
    options=subsetter.Options()
    for key,value in derived['subsetter']['options'].items():setattr(options,key,value)
    cutter=subsetter.Subsetter(options)
    cutter.populate(unicodes=[c for first,last in derived['unicodes'] for c in range(first,last+1)])
    cutter.subset(font)
    out=io.BytesIO();font.save(out);data=out.getvalue()
    mapped=TTFont(io.BytesIO(data)).getBestCmap()
    require(len(mapped)==derived['glyphs_mapped'] and 0xFF0B in mapped,'Unexpected derived font coverage: %d characters'%len(mapped))
    require(len(data)==derived['bytes'] and hashlib.sha256(data).hexdigest()==derived['sha256'],
            'Derived font differs from its pin: %d bytes, %s'%(len(data),hashlib.sha256(data).hexdigest()))
    return data
def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--output',required=True);a=p.parse_args()
    out=Path(a.output).resolve();out.mkdir(parents=True,exist_ok=False);assets=out/'assets';assets.mkdir()
    lock_path=ROOT/'art/framework/font-data.lock.json';lock=json.loads(lock_path.read_text());rows=[]
    require(len(lock['files'])==26 and len({r['asset'] for r in lock['files']})==26,'Unexpected font-data selection')
    google='https://raw.githubusercontent.com/google/fonts/'+lock['commit']+'/ofl/'
    emoji='https://raw.githubusercontent.com/googlefonts/noto-emoji/'+lock['emoji_tag']+'/fonts/'
    for row in lock['files']:
        name=safe_asset(row['asset'])
        data=fetch(row,emoji if 'notocoloremoji' in name.parts else google,16*1024*1024)
        target=assets/name;target.parent.mkdir(parents=True,exist_ok=True);target.write_bytes(data);rows.append({'asset':row['asset'],'bytes':row['bytes'],'sha256':row['sha256']})
    require(all('SIL OPEN FONT LICENSE' in (assets/'fonts'/family/'OFL.txt').read_text() for family in sorted({PurePosixPath(r['asset']).parts[1] for r in lock['files']})),'Missing bundled OFL notices')
    derived_rows=[]
    require(len(lock.get('derived',[]))==1,'Unexpected derived font selection')
    for derived in lock['derived']:
        font_name,license_name=safe_asset(derived['asset']),safe_asset(derived['license_asset'])
        source=fetch(derived['source'],google,32*1024*1024)
        notice=fetch(derived['license_file'],google,64*1024)
        fetch(derived['metadata'],google,64*1024)
        require(b'SIL OPEN FONT LICENSE' in notice,'Missing the derived font\'s OFL notice')
        wheel=fetch(derived['subsetter'],'https://files.pythonhosted.org/packages/',8*1024*1024)
        work=out/'work';work.mkdir(exist_ok=True)
        data=subset(derived,source,wheel,work)
        for name,value in [(font_name,data),(license_name,notice)]:
            target=assets/name;target.parent.mkdir(parents=True,exist_ok=True);target.write_bytes(value)
            rows.append({'asset':name.as_posix(),'bytes':len(value),'sha256':hashlib.sha256(value).hexdigest()})
        derived_rows.append({'asset':derived['asset'],'source_sha256':derived['source']['sha256'],'subsetter_sha256':derived['subsetter']['sha256'],'glyphs_mapped':derived['glyphs_mapped']})
        (work/'fonttools.whl').unlink();work.rmdir()
    require(rows==font_assets(lock),'Font assets differ from the lock')
    result={'verified':True,'java_executed':False,'text_verified':False,'lock_sha256':sha(lock_path),'files':rows,'derived':derived_rows};(out/'report.json').write_text(json.dumps(result,indent=2)+'\n');print(json.dumps({'verified':True,'files':len(rows)}))
if __name__=='__main__':main()
