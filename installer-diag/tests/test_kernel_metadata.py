# SPDX-License-Identifier: BSD-2-Clause-Patent
import importlib.util
from pathlib import Path
import struct
import unittest

HERE = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('metadata_builder', HERE / 'build.py')
builder = importlib.util.module_from_spec(spec)
spec.loader.exec_module(builder)


class KernelMetadataTests(unittest.TestCase):
    def test_records_distinct_actual_file_and_header_memory_sizes(self):
        image = bytearray(4096)
        image[56:60] = b'ARMd'
        struct.pack_into('<Q', image, 16, 12288)
        self.assertEqual(builder.kernel_image_sizes(bytes(image)),
                         {'kernel_image_file_bytes': 4096, 'kernel_image_memory_bytes': 12288})

    def test_missing_or_inconsistent_arm64_size_is_rejected(self):
        image = bytearray(4096)
        image[56:60] = b'ARMd'
        for size in (0, 2048):
            struct.pack_into('<Q', image, 16, size)
            with self.subTest(size=size), self.assertRaises(ValueError):
                builder.kernel_image_sizes(bytes(image))
        for data in (b'', b'ARMd', bytes(64)):
            with self.subTest(data=data), self.assertRaises(ValueError):
                builder.kernel_image_sizes(data)

    def test_installer_uses_the_separate_xz_ramdisk_and_has_no_ufs_driver(self):
        good = ('CONFIG_BLK_DEV_INITRD=y\nCONFIG_RD_XZ=y\nCONFIG_INITRAMFS_SOURCE=""\n'
                f'CONFIG_CMDLINE_FORCE=y\nCONFIG_CMDLINE="{builder.CMDLINE}"\n')
        builder.verify_installer_config(good)
        for changed in (good.replace('RD_XZ=y', 'RD_XZ=n'),
                        good.replace('CONFIG_INITRAMFS_SOURCE=""', 'CONFIG_INITRAMFS_SOURCE="/other/root"'),
                        good.replace('CMDLINE_FORCE=y', 'CMDLINE_FORCE=n'),
                        good + 'CONFIG_INITRAMFS_FORCE=y\n',
                        good + 'CONFIG_SCSI_UFSHCD=y\n',
                        good + 'CONFIG_SCSI_UFS_QCOM=m\n'):
            with self.subTest(changed=changed), self.assertRaises(ValueError):
                builder.verify_installer_config(changed)


if __name__ == '__main__':
    unittest.main()
