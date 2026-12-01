"""Integrity regression tests for upstream APEX generation inputs; no network."""
from pathlib import Path
import hashlib
import importlib.util
import tempfile
import unittest
from unittest.mock import patch

spec = importlib.util.spec_from_file_location('art_generate_apex', Path(__file__).with_name('art-generate-apex.py'))
apex = importlib.util.module_from_spec(spec)
spec.loader.exec_module(apex)


class InputIntegrityTests(unittest.TestCase):
    def setUp(self):
        self.content = b'original source\n'
        self.lock = {'path': 'src/Main.java', 'bytes': len(self.content),
                     'sha256': hashlib.sha256(self.content).hexdigest(),
                     'git_blob_sha1': hashlib.sha1(b'blob ' + str(len(self.content)).encode() + b'\0' + self.content).hexdigest()}

    def test_original_git_object_is_accepted(self):
        apex.verify(self.content, self.lock)

    def test_same_length_change_is_rejected(self):
        with self.assertRaises(ValueError):
            apex.verify(b'changed! source\n', self.lock)

    def test_truncated_content_is_rejected(self):
        with self.assertRaises(ValueError):
            apex.verify(self.content[:-1], self.lock)

    def test_independent_sha256_mismatch_is_rejected(self):
        with self.assertRaises(ValueError):
            apex.verify(self.content, {**self.lock, 'sha256': '0' * 64})

    def test_raw_content_hash_without_git_header_is_rejected(self):
        with self.assertRaises(ValueError):
            apex.verify(self.content, {**self.lock, 'git_blob_sha1': hashlib.sha1(self.content).hexdigest()})

    def test_verified_cache_needs_no_network(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            target = root / 'source/project/src/Main.java'
            target.parent.mkdir(parents=True)
            target.write_bytes(self.content)
            group = {'destination': 'project', 'project': 'upstream', 'commit': 'pinned'}
            with patch.object(apex.urllib.request, 'urlopen', side_effect=AssertionError('network accessed')):
                result = apex.fetch((group, self.lock, root))
            self.assertEqual(result['sha256'], hashlib.sha256(self.content).hexdigest())
            target.write_bytes(b'changed! source\n')
            with self.assertRaises(ValueError):
                apex.fetch((group, self.lock, root))

    def test_parent_traversal_is_rejected_before_fetch(self):
        with tempfile.TemporaryDirectory() as folder:
            with patch.object(apex.urllib.request, 'urlopen', side_effect=AssertionError('network accessed')):
                with self.assertRaises(ValueError):
                    apex.fetch(({}, {**self.lock, 'path': '../escape.java'}, Path(folder)))


if __name__ == '__main__':
    unittest.main()
