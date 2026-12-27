"""Exercise the pinned metadata dependency checkout using real local Git objects."""
from pathlib import Path
import subprocess
import tempfile
import unittest
from test_build_inputs import tool


class MetadataDependencyTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.base = Path(self.tmp.name)
        self.remote = self.base / 'dependency'
        self.mu = self.base / 'mu'
        for root in (self.remote, self.mu):
            self.git(root.parent, 'init', '-q', str(root))
            self.git(root, 'config', 'user.name', 'Fixture')
            self.git(root, 'config', 'user.email', 'fixture@example.invalid')
        (self.remote / 'include').mkdir()
        (self.remote / 'include/header.h').write_text('/* pinned header */\n')
        self.commit(self.remote)
        self.pin = self.git(self.remote, 'rev-parse', 'HEAD').strip()
        self.path = 'SecurityPkg/DeviceSecurity/SpdmLib/libspdm'
        self.git(self.mu, '-c', 'protocol.file.allow=always', 'submodule', 'add', '-q', str(self.remote), self.path)
        self.git(self.mu, '-c', 'protocol.file.allow=always', 'submodule', 'add', '-q', str(self.remote), 'UnrelatedDriver/source')
        self.commit(self.mu)
        self.mu_pin = self.git(self.mu, 'rev-parse', 'HEAD').strip()
        self.git(self.mu, 'submodule', 'deinit', '-f', '--all')
        (self.remote / 'include/header.h').write_text('/* newer branch must not float */\n')
        self.commit(self.remote)
        self.lock = {'sources': {'mu_gitlinks': {'Mu_Basecore': self.mu_pin}},
                     'mu_metadata_gitlinks': {self.path: {'commit': self.pin, 'url': str(self.remote), 'include': 'include'}}}

    def git(self, root, *args):
        return subprocess.check_output(['git', '-C', str(root), *args], stderr=subprocess.STDOUT, text=True)

    def commit(self, root):
        self.git(root, 'add', '.')
        self.git(root, 'commit', '-qm', 'Fixture')

    def test_checkout_materializes_pinned_include_without_unrelated_submodule(self):
        impl = tool('fetch_metadata_dependencies')
        # Local transport is permitted only for this synthetic fixture.
        impl.initialize(self.mu, self.lock, git_options=['-c', 'protocol.file.allow=always'])
        self.assertEqual(self.git(self.mu / self.path, 'rev-parse', 'HEAD').strip(), self.pin)
        self.assertEqual((self.mu / self.path / 'include/header.h').read_text(), '/* pinned header */\n')
        self.assertFalse((self.mu / 'UnrelatedDriver/source/include').exists())

    def test_gitlink_drift_rejects_before_checkout(self):
        self.lock['mu_metadata_gitlinks'][self.path]['commit'] = '0' * 40
        with self.assertRaisesRegex(ValueError, 'gitlink'):
            tool('fetch_metadata_dependencies').initialize(self.mu, self.lock)
        self.assertFalse((self.mu / self.path / 'include').exists())

    def test_source_url_drift_rejects_before_checkout(self):
        self.lock['mu_metadata_gitlinks'][self.path]['url'] = 'https://example.invalid/floating.git'
        with self.assertRaisesRegex(ValueError, 'URL'):
            tool('fetch_metadata_dependencies').initialize(self.mu, self.lock)
        self.assertFalse((self.mu / self.path / 'include').exists())


if __name__ == '__main__':
    unittest.main()
