"""Exercise isolated staging against actual f8cd578 reference files."""
import importlib.util
import json
from pathlib import Path
import shutil
import re
import struct
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


def module(name):
    path = ROOT / 'scripts' / (name + '.py')
    if not path.is_file():
        raise AssertionError('required implementation is missing: ' + str(path))
    spec = importlib.util.spec_from_file_location(name, path)
    result = importlib.util.module_from_spec(spec)
    sys.modules[name] = result
    spec.loader.exec_module(result)
    return result


class StagingTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.tree = Path(self.tmp.name) / 'firmware'
        shutil.copytree(ROOT / 'tests/fixtures/upstream', self.tree)
        self.preview = Path(self.tmp.name) / 'preview'
        self.preview.mkdir()
        (self.preview / 'ShengPickerPreviewDxe.inf').write_text(
            '[Defines]\n MODULE_TYPE = DXE_DRIVER\n[Sources]\n Preview.c\n')
        (self.preview / 'Preview.c').write_text('void preview(void) {}\n')

    def test_staging_preserves_handoff_and_dispatches_preview_last(self):
        stage = module('stage_preview')
        memory = self.tree / 'Platforms/Xiaomi/shengPkg/Library/MemoryMapLib/MemoryMapLib.c'
        old_memory = memory.read_bytes()
        security = self.tree / 'Silicon/Silicium/SiliciumPkg/SiliciumPkg.dsc.inc'
        old_libraries = security.read_text().split('[Components]')[0]
        report = stage.stage(self.tree, self.preview, ROOT / 'upstream-anchors.json')
        self.assertEqual(memory.read_bytes(), old_memory)
        self.assertEqual(security.read_text().split('[Components]')[0], old_libraries)
        self.assertEqual(report['dxe_modules'][-1], 'shengPkg/ShengPickerPreview/ShengPickerPreviewDxe.inf')
        self.assertEqual(len(report['dxe_modules']), 11)
        board_dsc = (self.tree / 'Platforms/Xiaomi/shengPkg/sheng.dsc').read_text()
        self.assertNotIn('UniXNULib|', board_dsc)
        self.assertIn('FdtLib|MdePkg/Library/BaseFdtLib/BaseFdtLib.inf', board_dsc)
        fdf = (self.tree / 'Platforms/Xiaomi/shengPkg/sheng.fdf').read_text()
        apriori = fdf.split('APRIORI DXE {', 1)[1].split('}', 1)[0]
        self.assertTrue(apriori.strip().endswith('INF shengPkg/ShengPickerPreview/ShengPickerPreviewDxe.inf'))
        for dangerous in ['BdsDxe', 'VariableRuntime', 'RamDisk', 'PartitionDxe', 'Fat.inf', 'Usb', 'UFS', 'DarwinBoot']:
            self.assertNotIn(dangerous, fdf)

    def test_changed_anchor_is_rejected_before_mutation(self):
        stage = module('stage_preview')
        dsc = self.tree / 'Platforms/Xiaomi/shengPkg/sheng.dsc'
        dsc.write_text(dsc.read_text().replace('SHENG_VENDOR_HW                = 0', 'SHENG_VENDOR_HW                = 1'))
        before = dsc.read_bytes()
        with self.assertRaisesRegex(ValueError, 'anchor'):
            stage.stage(self.tree, self.preview, ROOT / 'upstream-anchors.json')
        self.assertEqual(dsc.read_bytes(), before)
        self.assertFalse((self.tree / 'Platforms/Xiaomi/shengPkg/ShengPickerPreview').exists())

    def test_final_audit_rejects_new_storage_module(self):
        stage = module('stage_preview')
        stage.stage(self.tree, self.preview, ROOT / 'upstream-anchors.json')
        dsc = self.tree / 'Silicon/Qualcomm/KailuaPkg/KailuaPkg.dsc.inc'
        dsc.write_text(dsc.read_text() + '\n[Components]\n FatPkg/EnhancedFatDxe/Fat.inf\n')
        with self.assertRaisesRegex(ValueError, 'component'):
            stage.audit(self.tree)

    def test_key_variant_keeps_protocol_timer_and_hardware_driver(self):
        stage = module('stage_preview')
        key_dir = self.tree / 'Platforms/Xiaomi/shengPkg/Drivers/ShengKeyInputDxe'
        hardware = (key_dir / 'ShengSpmiKeys.h').read_bytes()
        stage.stage(self.tree, self.preview, ROOT / 'upstream-anchors.json')
        self.assertEqual((key_dir / 'ShengSpmiKeys.h').read_bytes(), hardware)
        source = (key_dir / 'ShengKeyInputDxe.c').read_text()
        for essential in ['InstallMultipleProtocolInterfaces', 'SetTimer', 'sk_sample', 'SK_KEY_VOLUP', 'SK_KEY_VOLDOWN', 'SK_KEY_POWER']:
            self.assertIn(essential, source)
        for dangerous in ['SetVariable', 'GetVariable', 'AddToConIn', 'ConnectController', 'gRT']:
            self.assertNotIn(dangerous, source)
        inf = (key_dir / 'ShengKeyInputDxe.inf').read_text()
        self.assertNotIn('Variable', inf)
        self.assertNotIn('UefiRuntimeServicesTableLib', inf)
        self.assertIn('gEfiTimerArchProtocolGuid', inf)

    def test_preview_with_variable_write_is_rejected(self):
        stage = module('stage_preview')
        (self.preview / 'Preview.c').write_text('void p(void) { gRT->SetVariable(0); }')
        with self.assertRaisesRegex(ValueError, 'forbidden'):
            stage.stage(self.tree, self.preview, ROOT / 'upstream-anchors.json')

    def test_touch_source_requires_generated_header_before_mutating_checkout(self):
        stage = module('stage_preview')
        inf = self.preview / 'ShengPickerPreviewDxe.inf'
        inf.write_text(inf.read_text() + ' generated/ShengTouchFirmware.h\n')
        board = self.tree / 'Platforms/Xiaomi/shengPkg/sheng.dsc'
        before = board.read_bytes()
        with self.assertRaisesRegex(ValueError, 'touch.*header'):
            stage.stage(self.tree, self.preview, ROOT / 'upstream-anchors.json')
        self.assertEqual(board.read_bytes(), before)
        self.assertFalse((self.tree / 'Platforms/Xiaomi/shengPkg/ShengPickerPreview').exists())

    def test_retained_pcd_settings_have_reachable_declaration_packages(self):
        # Removing all consumers of a DEC must not orphan inherited PCD settings.
        # Facts come from actual pinned DEC/INF metadata, independently of staging.
        stage = module('stage_preview')
        stage.stage(self.tree, self.preview, ROOT / 'upstream-anchors.json')
        facts = json.loads((ROOT / 'tests/fixtures/pcd-metadata.json').read_text())
        retained = set(facts['included_pcds'])
        reachable = set()
        for name in stage.DSCS:
            text = (self.tree / name).read_text()
            retained.update(re.findall(r'^\s*(g\w+\.Pcd\w+)\s*\|', text, re.M))
            for part in re.split(r'(?m)^\s*\[', text)[1:]:
                title, _, body = part.partition(']')
                if title.strip().lower() == 'packages':
                    reachable.update(re.findall(r'^\s*(\S+\.dec)\s*$', body, re.M))
        for info in facts['existing_inf_packages'].values():
            reachable.update(info['packages'])
        self.assertTrue(retained, 'regression fixture must exercise retained PCDs')
        unknown = retained - facts['pcd_packages'].keys()
        self.assertFalse(unknown, 'PCD owner snapshot missing: ' + repr(sorted(unknown)))
        missing = {pcd: facts['pcd_packages'][pcd] for pcd in retained
                   if facts['pcd_packages'][pcd] not in reachable}
        self.assertFalse(missing, 'retained PCD declaration package is unreachable: ' + repr(missing))


class BootImageTests(unittest.TestCase):
    def inputs(self):
        shim = bytearray(128)
        struct.pack_into('<Q', shim, 8, 0xA7100000)
        struct.pack_into('<Q', shim, 16, 0x300000 + 128)
        shim[56:60] = b'ARM\x64'
        dtb = b'\xd0\x0d\xfe\xed' + struct.pack('>I', 40) + bytes(32)
        return bytes(shim), b'F' * 0x300000, dtb

    def test_v4_roundtrip_checks_all_inputs_and_no_ramdisk(self):
        packer = module('bootimg_v4')
        shim, fd, dtb = self.inputs()
        data = packer.pack(shim, fd, dtb)
        self.assertEqual(data[:8], b'ANDROID!')
        self.assertEqual(struct.unpack_from('<I', data, 40)[0], 4)
        self.assertEqual(struct.unpack_from('<I', data, 12)[0], 0)
        self.assertEqual(struct.unpack_from('<I', data, 20)[0], 1584)
        report = packer.verify(data, shim, fd, dtb)
        self.assertEqual(report['ramdisk_bytes'], 0)
        self.assertEqual(report['header_version'], 4)

    def test_tampering_header_payload_padding_and_trailer_is_rejected(self):
        packer = module('bootimg_v4')
        inputs = self.inputs()
        data = packer.pack(*inputs)
        for offset in [16, 44, 100, 1584, 4100, len(data) - 1]:
            bad = bytearray(data)
            bad[offset] ^= 1
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                packer.verify(bytes(bad), *inputs)
        with self.assertRaises(ValueError):
            packer.verify(data + b'x', *inputs)

    def test_bad_fd_dtb_and_shim_are_rejected(self):
        packer = module('bootimg_v4')
        shim, fd, dtb = self.inputs()
        for inputs in [(shim, fd[:-1], dtb), (shim, fd, dtb[:-1]), (b'bad', fd, dtb)]:
            with self.subTest(), self.assertRaises(ValueError):
                packer.pack(*inputs)


if __name__ == '__main__':
    unittest.main()
