"""Adversarial checks for the Framework archive/class importer; no execution proof."""
import hashlib,importlib.util,struct,tempfile,unittest
from pathlib import Path
spec=importlib.util.spec_from_file_location('framework_import',Path(__file__).with_name('framework-dex-build.py'))
m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)
def tiny_class(stub=False):
    name=b'android/app/Activity'
    cp=b'\x01'+struct.pack('>H',len(name))+name+b'\x07\x00\x01'
    if stub:cp+=b'\x01\x00\x05Stub!'
    return b'\xca\xfe\xba\xbe\x00\x00\x00\x34'+struct.pack('>H',4 if stub else 3)+cp+struct.pack('>HHH',1,2,0)
class ImportSafety(unittest.TestCase):
    def test_member_names(self):
        for value in ['../escape','/absolute','a/../b','a\\b','a//b','a/./b','x\x00y','']:
            with self.subTest(value=value),self.assertRaises(ValueError):m.safe_name(value)
        m.safe_name('android/app/Activity.class');m.safe_name('res/layout/')
    def test_class_truncations(self):
        valid=tiny_class()
        self.assertEqual(m.class_info(valid)['name'],'android/app/Activity')
        for length in range(len(valid)):
            with self.subTest(length=length),self.assertRaises((ValueError,struct.error,IndexError,TypeError)):m.class_info(valid[:length])
    def test_stub_detection(self):
        self.assertFalse(m.class_info(tiny_class())['stub_marker']);self.assertTrue(m.class_info(tiny_class(True))['stub_marker'])
    def test_invalid_pool_tag(self):
        bad=bytearray(tiny_class());bad[10]=99
        with self.assertRaises(ValueError):m.class_info(bytes(bad))
    def test_changed_cache(self):
        with tempfile.TemporaryDirectory() as root:
            path=Path(root)/'framework.jar';path.write_bytes(b'changed')
            with self.assertRaises(ValueError):m.download({'bytes':7,'sha256':'0'*64},path)
    def test_cache_symlink(self):
        with tempfile.TemporaryDirectory() as root:
            root=Path(root);(root/'data').write_bytes(b'x');(root/'cache').symlink_to(root/'data')
            with self.assertRaises(ValueError):m.download({'bytes':1,'sha256':'0'*64},root/'cache')
    def test_reflective_detection_requires_exact_reviewed_class(self):
        data=b'fixture bytes';name='fixture/Detection';literal='org.robolectric.Robolectric'
        lock={'forbidden_runtime_prefixes':['org/robolectric/'],'absent_runner_detection_checks':[{'class':name,'sha256':hashlib.sha256(data).hexdigest(),'strings':[literal]}]}
        info={'name':name,'references':['java/lang/Class'],'utf8':[literal]}
        self.assertEqual(m.audit_runner_references(info,data,lock)['class'],name)
        for changed in [b'changed',data+b'x']:
            with self.assertRaises(ValueError):m.audit_runner_references(info,changed,lock)
        for bad in [dict(info,name='other/Class'),dict(info,utf8=[literal,'org.robolectric.NewRunner']),dict(info,references=['org/robolectric/Robolectric'])]:
            with self.assertRaises(ValueError):m.audit_runner_references(bad,data,lock)
if __name__=='__main__':unittest.main()
