# SPDX-License-Identifier: BSD-2-Clause-Patent
import hashlib
import importlib.util
from pathlib import Path
import shutil
import tempfile
import unittest
from unittest.mock import patch
import zipfile

HERE = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('packaging_builder', HERE / 'build.py')
builder = importlib.util.module_from_spec(spec)
spec.loader.exec_module(builder)
FONT_HASHES = {
    'Montserrat-OFL.txt': '41f82bb4d24b304f30f7136bc47abdd083782e4265c984160f5649d1e78ea49c',
    'FontAwesome5-LICENSE.txt': 'de784a808496d49f5f80dd9d1d6e9a51cff712cfbc339e7c25155631ae3cdb5d',
}


class FontPackagingTests(unittest.TestCase):
    def fixture(self, base):
        cache, work, root = (base / n for n in ('cache', 'work', 'root'))
        cache.mkdir()
        work.mkdir()
        (root / 'usr/bin').mkdir(parents=True)
        (root / 'usr/share/licenses').mkdir(parents=True)
        with zipfile.ZipFile(cache / builder.LOCK['ui_inputs'][0]['filename'], 'w') as archive:
            archive.writestr('lvgl-fixture/LICENCE.txt', b'original LVGL notice\n')
            archive.writestr('lvgl-fixture/src/font/fixture.c', b'/* no compilation in host packaging test */')
        for name in ('cJSON.c', 'cJSON.h', 'cJSON-LICENSE', 'NotoSansCJK-LICENSE', 'NotoSansCJKsc-Regular.otf'):
            (cache / name).write_bytes(('original ' + name + '\n').encode())
        return cache, work, root

    def stage(self, cache, work, root):
        # C compilation is the native CI gate; actual filesystem packaging runs here.
        with patch.object(builder.subprocess, 'run'), patch.object(builder, 'command'):
            builder.build_ui(cache, work, root)

    def test_bundled_fonts_retain_exact_notices_and_existing_assets(self):
        with tempfile.TemporaryDirectory() as temporary:
            cache, work, root = self.fixture(Path(temporary))
            self.stage(cache, work, root)
            notices = root / 'usr/share/licenses'
            for name, digest in FONT_HASHES.items():
                destination = notices / name
                self.assertTrue(destination.is_file(), name + ' was not packaged')
                self.assertEqual(hashlib.sha256(destination.read_bytes()).hexdigest(), digest)
                self.assertEqual(destination.read_bytes(), (HERE / 'LICENSES' / name).read_bytes())
            self.assertEqual((notices / 'LVGL-LICENSE').read_bytes(), b'original LVGL notice\n')
            for name in ('cJSON-LICENSE', 'NotoSansCJK-LICENSE'):
                self.assertEqual((notices / name).read_bytes(), (cache / name).read_bytes())
            self.assertEqual((notices / 'DONOR-LICENSE').read_bytes(), (HERE / 'DONOR-LICENSE').read_bytes())
            self.assertEqual((root / 'usr/share/sheng-diag/NotoSansCJKsc-Regular.otf').read_bytes(),
                             (cache / 'NotoSansCJKsc-Regular.otf').read_bytes())

    def test_changed_notice_bytes_stop_packaging(self):
        with tempfile.TemporaryDirectory() as temporary:
            base = Path(temporary)
            cache, work, root = self.fixture(base)
            source = base / 'project'
            shutil.copytree(HERE / 'LICENSES', source / 'LICENSES')
            shutil.copyfile(HERE / 'DONOR-LICENSE', source / 'DONOR-LICENSE')
            (source / 'LICENSES/Montserrat-OFL.txt').write_bytes(b'altered notice\n')
            with patch.object(builder, 'HERE', source), self.assertRaisesRegex(ValueError, 'font notice hash mismatch'):
                self.stage(cache, work, root)


if __name__ == '__main__':
    unittest.main()
