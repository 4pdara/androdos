"""Archive controls for original Framework sources; no native execution proof."""
import gzip,hashlib,importlib.util,io,json,sys,tarfile,tempfile,unittest
from pathlib import Path
from unittest.mock import patch
spec=importlib.util.spec_from_file_location('framework_sources',Path(__file__).with_name('framework-native-sources.py'))
m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)
def archive(entries):
    raw=io.BytesIO();rows=[]
    with tarfile.open(fileobj=raw,mode='w') as tar:
        for name,data,target in entries:
            info=tarfile.TarInfo(name);info.mode=0o644
            if target:
                info.type=tarfile.SYMTYPE;info.linkname=target;tar.addfile(info);rows.append([name,'symlink',target])
            else:
                info.size=len(data);tar.addfile(info,io.BytesIO(data));rows.append([name,'file',0o644,len(data),hashlib.sha256(data).hexdigest()])
    return gzip.compress(raw.getvalue()),hashlib.sha256(json.dumps(sorted(rows),separators=(',',':')).encode()).hexdigest()
class Sources(unittest.TestCase):
    def invoke(self,entries,changed_tree=False,cache_symlink=False,should_pass=True):
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp);lockdir=root/'art/framework';lockdir.mkdir(parents=True);cache=root/'cache';cache.mkdir();out=root/'out'
            data,tree=archive(entries);item={'project':'platform/frameworks/base','commit':'0'*40,'subdirectory':'libs/androidfw','destination':'framework','archive':'input.tar.gz','max_archive_bytes':1024*1024,'tree_sha256':'0'*64 if changed_tree else tree}
            item['url']='https://android.googlesource.com/'+item['project']+'/+archive/'+item['commit']+'/'+item['subdirectory']+'.tar.gz'
            (lockdir/'native-inputs.lock.json').write_text(json.dumps({'archives':[item]}))
            if cache_symlink:
                (root/'data').write_bytes(data);(cache/'input.tar.gz').symlink_to(root/'data')
            else:(cache/'input.tar.gz').write_bytes(data)
            with patch.object(m,'ROOT',root),patch.object(sys,'argv',['sources','--cache',str(cache),'--output',str(out)]):
                if should_pass:m.main()
                else:
                    with self.assertRaises(ValueError):m.main()
            result=json.loads((out/'report.json').read_text());self.assertEqual(result['verified'],should_pass)
            self.assertFalse(result['java_executed']);self.assertFalse(result['compiled'])
            self.assertFalse((root/'escaped').exists())
            if should_pass:
                self.assertEqual((out/'source/framework/header.h').read_bytes(),b'original fixture')
                self.assertFalse((out/'source/framework/link').exists())
                return result
    def test_verified_source_and_unmaterialized_link(self):
        r=self.invoke([('header.h',b'original fixture',None),('link',b'', '../../escaped')]);self.assertFalse(r['archives'][0]['links'][0]['materialized'])
    def test_changed_tree(self):self.invoke([('header.h',b'changed',None)],changed_tree=True,should_pass=False)
    def test_traversal(self):self.invoke([('../escaped',b'bad',None)],should_pass=False)
    def test_duplicate(self):self.invoke([('header.h',b'a',None),('header.h',b'b',None)],should_pass=False)
    def test_cached_symlink(self):self.invoke([('header.h',b'a',None)],cache_symlink=True,should_pass=False)
if __name__=='__main__':unittest.main()
