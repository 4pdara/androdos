import importlib.util,struct,tempfile,unittest,zipfile
from pathlib import Path
s=importlib.util.spec_from_file_location('abi',Path(__file__).with_name('apk-abi-audit.py'));m=importlib.util.module_from_spec(s);s.loader.exec_module(m)
def elf(abi):
    c,machine=m.ABIS[abi];data=bytearray(64 if c==2 else 52);data[:7]=b'\x7fELF'+bytes([c,1,1]);struct.pack_into('<HHI',data,16,3,machine,1);return bytes(data)
class AbiAudit(unittest.TestCase):
    def run_archive(self,members):
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp)/'test.apk'
            with zipfile.ZipFile(p,'w') as z:
                z.writestr('AndroidManifest.xml',b'fixture metadata only')
                for name,data in members:z.writestr(name,data)
            return m.audit(p)
    def test_managed_is_not_execution(self):
        r=self.run_archive([('classes.dex',b'fixture metadata only')]);self.assertEqual(r['assessment'],'no-packaged-native-libraries');self.assertFalse(r['apk_execution_proven']);self.assertFalse(r['android_apk_supported'])
    def test_arm64_only(self):
        r=self.run_archive([('lib/arm64-v8a/libguest.so',elf('arm64-v8a'))]);self.assertEqual(r['assessment'],'arm-only-packaged-native-code');self.assertTrue(r['requires_translation_to_execute_packaged_arm_code']);self.assertFalse(r['arm_to_x64_translation_available'])
    def test_arm32_only(self):
        r=self.run_archive([('lib/armeabi-v7a/libguest.so',elf('armeabi-v7a'))]);self.assertEqual(r['packaged_abis'],['armeabi-v7a']);self.assertTrue(r['requires_translation_to_execute_packaged_arm_code'])
    def test_x64_variant(self):
        r=self.run_archive([(f'lib/{abi}/libguest.so',elf(abi)) for abi in ['x86_64','arm64-v8a']]);self.assertEqual(r['library_names_without_x86_64_variant'],[]);self.assertFalse(r['native_execution_proven'])
    def test_optional_or_incomplete_native_set(self):
        r=self.run_archive([('lib/x86_64/liba.so',elf('x86_64')),('lib/arm64-v8a/libb.so',elf('arm64-v8a'))]);self.assertEqual(r['library_names_without_x86_64_variant'],['libb.so']);self.assertEqual(r['assessment'],'incomplete-x86_64-native-library-coverage')
    def test_non_arm_gap_is_not_arm_translation(self):
        r=self.run_archive([('lib/x86_64/liba.so',elf('x86_64')),('lib/arm64-v8a/liba.so',elf('arm64-v8a')),('lib/riscv64/libb.so',elf('riscv64'))]);self.assertFalse(r['requires_translation_to_execute_packaged_arm_code']);self.assertEqual(r['library_names_without_x86_64_variant'],['libb.so'])
    def test_wrong_machine(self):
        with self.assertRaises(ValueError):self.run_archive([('lib/x86_64/libguest.so',elf('arm64-v8a'))])
    def test_bad_elf(self):
        with self.assertRaises(ValueError):self.run_archive([('lib/x86_64/libguest.so',b'no elf')])
    def test_traversal(self):
        with self.assertRaises(ValueError):self.run_archive([('lib/../escape.so',elf('x86_64'))])
    def test_case_alias(self):
        r=self.run_archive([('res/raw/Readme',b'a'),('res/raw/readme',b'b')]);self.assertEqual(r['windows_filesystem_case_aliases'],[['res/raw/Readme','res/raw/readme']]);self.assertFalse(r['apk_execution_proven'])
    def test_exact_duplicate(self):
        import warnings
        with warnings.catch_warnings():
            warnings.simplefilter('ignore',UserWarning)
            with self.assertRaises(ValueError):self.run_archive([('classes.dex',b'a'),('classes.dex',b'b')])
    def test_nonstandard_native_payload(self):
        r=self.run_archive([('lib/unknown/libx.so',elf('arm64-v8a'))]);self.assertEqual(r['assessment'],'nonstandard-native-payload-needs-review')
if __name__=='__main__':unittest.main()
