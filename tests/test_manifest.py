"""Manifest assembly must carry every imported touch source's licence notice."""
import contextlib
import importlib.util
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]


class ManifestTests(unittest.TestCase):
    def test_binary_manifest_retains_target_and_dma_licences_verbatim(self):
        spec = importlib.util.spec_from_file_location('preview_manifest', ROOT / 'scripts/write_manifest.py')
        writer = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(writer)
        # Use the actual imported notice, not text duplicated by the implementation.
        target_notice = (ROOT / 'preview/touch/target/LICENSE').read_text(encoding='utf-8')
        dma_notice = (ROOT / 'preview/touch/dma-source/LICENSE').read_text(encoding='utf-8')
        with tempfile.TemporaryDirectory() as name:
            root = Path(name)
            build = root / '.build/preview'
            build.mkdir(parents=True)
            (root / 'dist').mkdir()
            (root / 'source-lock.json').write_text(json.dumps({'mu_gitlinks': {}}))
            (build / 'boot.json').write_text('{}')
            (build / 'staging.json').write_text('{}')
            for path, text in {
                'LICENSE': 'root notice\n',
                'preview/LICENSE': 'picker notice\n',
                'preview/touch/upstream/LICENSE': 'upstream Apache licence\n',
                'preview/touch/upstream/NOTICE': 'upstream attribution\n',
                'preview/touch/target/LICENSE': target_notice,
                'preview/touch/dma-source/LICENSE': dma_notice,
            }.items():
                output = root / path
                output.parent.mkdir(parents=True, exist_ok=True)
                output.write_text(text, encoding='utf-8', newline='\n')
            # Tool-version/git queries are external environment metadata; the
            # real assembly, licence reads and manifest/checksum writes run here.
            argv = ['write_manifest.py', '--root', str(root), '--build', str(build)]
            with patch.object(sys, 'argv', argv), patch.object(writer.subprocess, 'check_output', return_value='test-version\n'), contextlib.redirect_stdout(io.StringIO()):
                writer.main()
            manifest = json.loads((root / 'dist/manifest.json').read_text(encoding='utf-8'))
            self.assertIn('preview/touch/target/LICENSE', manifest['licenses'])
            self.assertEqual(manifest['licenses']['preview/touch/target/LICENSE'], target_notice)
            self.assertEqual(manifest['licenses'].get('preview/touch/dma-source/LICENSE'), dma_notice)
            self.assertIn('preview/touch/upstream/NOTICE', manifest['licenses'])


if __name__ == '__main__':
    unittest.main()
