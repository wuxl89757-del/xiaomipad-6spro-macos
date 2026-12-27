"""Post-fetch integration gate; requires the pinned public device firmware input."""
import importlib.util
import json
import os
from pathlib import Path
import shutil
import tempfile
import unittest
import tomllib

ROOT = Path(__file__).resolve().parents[1]
FIRMWARE = os.environ.get('SHENG_TOUCH_FIRMWARE')


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


class TouchSourceInterfaceTests(unittest.TestCase):
    def test_source_pin_generator_and_stager_agree_on_firmware_identity(self):
        # A pin-only update must not produce an image with stale firmware while
        # recording the new firmware's identity in its manifest.
        lock = json.loads((ROOT / 'source-lock.json').read_text())['touch_firmware']
        generator = load('touch_generator_interface', ROOT / lock['generator'])
        stage = load('touch_stager_interface', ROOT / 'scripts/stage_preview.py')
        self.assertEqual(generator.FIRMWARE_SIZE, lock['bytes'])
        self.assertEqual(generator.FIRMWARE_SHA256, lock['sha256'])
        self.assertEqual(stage.TOUCH_FIRMWARE_SHA256, lock['sha256'])
        self.assertEqual(stage.TOUCH_HEADER, lock['generated_header'])

    def test_dma_metadata_uses_actual_historical_gitlink_and_target_smmu(self):
        lock = json.loads((ROOT / 'source-lock.json').read_text())
        dma = lock['touch_dma']
        origin = tomllib.loads((ROOT / dma['import_manifest']).read_text())
        self.assertEqual(dma['commit'], 'd73c35bae52f2404477c352239920ca5df8fba01')
        self.assertEqual(origin['geni_commit'], dma['commit'])
        self.assertNotEqual(dma['commit'], dma['stale_catalog_commit_not_used'])
        self.assertEqual(dma['target_smmu_commit'], lock['device']['commit'])
        self.assertEqual(origin['target_commit'], lock['device']['commit'])


@unittest.skipUnless(FIRMWARE, 'post-fetch gate: set SHENG_TOUCH_FIRMWARE to the pinned public input')
class TouchStagingTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.scratch = Path(self.tmp.name)
        self.tree = self.scratch / 'firmware'
        shutil.copytree(ROOT / 'tests/fixtures/upstream', self.tree)
        self.stage = load('stage_touch_test', ROOT / 'scripts/stage_preview.py')
        self.generator = load('touch_generator_test', ROOT / 'preview/tools/generate_touch_firmware.py')
        self.header = self.scratch / 'generated/ShengTouchFirmware.h'
        self.generator.generate(Path(FIRMWARE), self.header)

    def test_pinned_firmware_header_stages_only_in_disposable_checkout(self):
        public_header = ROOT / 'preview/generated/ShengTouchFirmware.h'
        self.assertFalse(public_header.exists(), 'generated vendor firmware must stay outside public source')
        report = self.stage.stage(self.tree, ROOT / 'preview', ROOT / 'upstream-anchors.json',
                                  touch_header=self.header, touch_firmware=Path(FIRMWARE))
        staged = self.tree / 'Platforms/Xiaomi/shengPkg/ShengPickerPreview/generated/ShengTouchFirmware.h'
        self.assertEqual(staged.read_bytes(), self.header.read_bytes())
        self.assertEqual(report['touch_firmware']['bytes'], 245760)
        self.assertEqual(report['touch_firmware']['sha256'], '750508bb4d75472d35ce5852ec8470d66afa6bf4a4274c136b3759034260ef59')
        self.assertEqual(len(report['dxe_modules']), 11)
        self.assertFalse(public_header.exists())

    def test_tampered_header_is_rejected_before_staging_any_source(self):
        self.header.write_bytes(self.header.read_bytes() + b'\n/* changed bytes */\n')
        board = self.tree / 'Platforms/Xiaomi/shengPkg/sheng.dsc'
        before = board.read_bytes()
        with self.assertRaisesRegex(ValueError, 'header.*match'):
            self.stage.stage(self.tree, ROOT / 'preview', ROOT / 'upstream-anchors.json',
                             touch_header=self.header, touch_firmware=Path(FIRMWARE))
        self.assertEqual(board.read_bytes(), before)
        self.assertFalse((self.tree / 'Platforms/Xiaomi/shengPkg/ShengPickerPreview').exists())

    def test_wrong_firmware_is_rejected_even_with_a_valid_header(self):
        wrong = self.scratch / 'wrong.bin'
        wrong.write_bytes(b'wrong controller firmware')
        with self.assertRaises(ValueError):
            self.stage.stage(self.tree, ROOT / 'preview', ROOT / 'upstream-anchors.json',
                             touch_header=self.header, touch_firmware=wrong)
        self.assertFalse((self.tree / 'Platforms/Xiaomi/shengPkg/ShengPickerPreview').exists())


if __name__ == '__main__':
    unittest.main()
