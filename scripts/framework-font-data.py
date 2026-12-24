"""Fetch unmodified, hash-pinned OFL font data and its bundled license notices."""
import argparse,hashlib,json,time,urllib.error,urllib.request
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
    for wait in (15,30,60,120,None):  # GitHub may ask to come later (429); the pins say whether it is the file
        try:
            with urllib.request.urlopen(row['url'],timeout=120) as response:data=response.read(row['bytes']+1)
            break
        except urllib.error.HTTPError as error:
            if wait is None or error.code not in (429,500,502,503,504):raise
            after=error.headers.get('Retry-After') or '';time.sleep(min(int(after),300) if after.isdigit() else wait)
    require(len(data)==row['bytes'] and hashlib.sha256(data).hexdigest()==row['sha256'],'Changed pinned file: '+row['url'])
    return data
def font_assets(lock):
    """Every asset the font data holds: the signed fixture and the system fonts carry exactly these."""
    return [{'asset':r['asset'],'bytes':r['bytes'],'sha256':r['sha256']} for r in lock['files']]
def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--output',required=True);a=p.parse_args()
    out=Path(a.output).resolve();out.mkdir(parents=True,exist_ok=False);assets=out/'assets';assets.mkdir()
    lock_path=ROOT/'art/framework/font-data.lock.json';lock=json.loads(lock_path.read_text());rows=[]
    require(len(lock['files'])==116 and len({r['asset'] for r in lock['files']})==116,'Unexpected font-data selection')
    google='https://raw.githubusercontent.com/google/fonts/'+lock['commit']+'/ofl/'
    emoji='https://raw.githubusercontent.com/googlefonts/noto-emoji/'+lock['emoji_tag']+'/fonts/'
    for row in lock['files']:
        name=safe_asset(row['asset'])
        data=fetch(row,emoji if 'notocoloremoji' in name.parts else google,24*1024*1024)
        target=assets/name;target.parent.mkdir(parents=True,exist_ok=True);target.write_bytes(data);rows.append({'asset':row['asset'],'bytes':row['bytes'],'sha256':row['sha256']})
    require(all('SIL OPEN FONT LICENSE' in (assets/'fonts'/family/'OFL.txt').read_text() for family in sorted({PurePosixPath(r['asset']).parts[1] for r in lock['files']})),'Missing bundled OFL notices')
    require(rows==font_assets(lock),'Font assets differ from the lock')
    result={'verified':True,'java_executed':False,'text_verified':False,'lock_sha256':sha(lock_path),'files':rows};(out/'report.json').write_text(json.dumps(result,indent=2)+'\n');print(json.dumps({'verified':True,'files':len(rows)}))
if __name__=='__main__':main()
