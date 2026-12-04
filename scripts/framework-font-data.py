"""Fetch unmodified, hash-pinned OFL font data and its bundled license notices."""
import argparse,hashlib,json,urllib.request
from pathlib import Path,PurePosixPath
ROOT=Path(__file__).resolve().parents[1]
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def require(value,message):
    if not value:raise ValueError(message)
def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--output',required=True);a=p.parse_args()
    out=Path(a.output).resolve();out.mkdir(parents=True,exist_ok=False);assets=out/'assets';assets.mkdir()
    lock_path=ROOT/'art/framework/font-data.lock.json';lock=json.loads(lock_path.read_text());rows=[]
    require(len(lock['files'])==6 and len({r['asset'] for r in lock['files']})==6,'Unexpected font-data selection')
    for row in lock['files']:
        name=PurePosixPath(row['asset']);require(not name.is_absolute() and '..' not in name.parts and name.as_posix()==row['asset'],'Unsafe font asset path')
        require(row['url'].startswith('https://raw.githubusercontent.com/google/fonts/'+lock['commit']+'/ofl/') and 0<row['bytes']<2*1024*1024,'Unpinned font origin or size')
        with urllib.request.urlopen(row['url'],timeout=45) as response:data=response.read(row['bytes']+1)
        require(len(data)==row['bytes'] and hashlib.sha256(data).hexdigest()==row['sha256'],'Changed font data: '+row['asset'])
        target=assets/name;target.parent.mkdir(parents=True,exist_ok=True);target.write_bytes(data);rows.append({'asset':row['asset'],'bytes':row['bytes'],'sha256':row['sha256']})
    require(all((assets/'fonts'/family/'OFL.txt').read_text().find('SIL OPEN FONT LICENSE')>=0 for family in ['roboto','notosanshebrew']),'Missing bundled OFL notices')
    result={'verified':True,'java_executed':False,'text_verified':False,'lock_sha256':sha(lock_path),'files':rows};(out/'report.json').write_text(json.dumps(result,indent=2)+'\n');print(json.dumps({'verified':True,'files':len(rows)}))
if __name__=='__main__':main()
