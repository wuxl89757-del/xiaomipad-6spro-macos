# SPDX-License-Identifier: BSD-2-Clause-Patent
import importlib.util
from pathlib import Path
import struct
import tempfile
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

    def test_xz_choice_gate_preserves_both_decoder_capabilities(self):
        good = '\n'.join('CONFIG_' + key + '=y' for key in
                         ('INITRAMFS_COMPRESSION_XZ', 'RD_XZ', 'RD_GZIP', 'DECOMPRESS_XZ', 'XZ_DEC')) + '\n'
        builder.verify_initramfs_compression(good)
        for symbol in ('INITRAMFS_COMPRESSION_XZ', 'RD_XZ', 'RD_GZIP', 'DECOMPRESS_XZ', 'XZ_DEC'):
            with self.subTest(symbol=symbol), self.assertRaises(ValueError):
                builder.verify_initramfs_compression(good.replace('CONFIG_' + symbol + '=y', '# CONFIG_' + symbol + ' is not set'))
        for other in ('GZIP', 'BZIP2', 'LZMA', 'LZO', 'LZ4', 'ZSTD', 'NONE'):
            with self.subTest(other=other), self.assertRaises(ValueError):
                builder.verify_initramfs_compression(good + 'CONFIG_INITRAMFS_COMPRESSION_' + other + '=y\n')

    def test_module_and_final_configs_reject_driver_or_compression_changes(self):
        first = 'CONFIG_INITRAMFS_SOURCE="/ram/root"\nCONFIG_INITRAMFS_COMPRESSION_XZ=y\n# CONFIG_SCSI_UFSHCD is not set\n'
        builder.verify_same_kernel_config(first, first)
        builder.verify_same_kernel_config(first, first.replace('/ram/root', '/other/root'))
        for changed in (first.replace('XZ=y', 'XZ=n'), first + 'CONFIG_ATH12K=m\n',
                        first.replace('# CONFIG_SCSI_UFSHCD is not set', 'CONFIG_SCSI_UFSHCD=y')):
            with self.subTest(changed=changed), self.assertRaises(ValueError):
                builder.verify_same_kernel_config(first, changed)

    def test_final_rebuild_invalidates_both_generated_archives_only(self):
        with tempfile.TemporaryDirectory() as temporary:
            source = Path(temporary)
            usr = source / 'usr'
            usr.mkdir()
            for name in ('initramfs_data.cpio', 'initramfs_inc_data', '.initramfs_data.cpio.d',
                         'gen_init_cpio', 'Makefile'):
                (usr / name).write_bytes(b'keep unless generated archive')
            builder.refresh_initramfs(source)
            for name in ('initramfs_data.cpio', 'initramfs_inc_data'):
                self.assertFalse((usr / name).exists())
            for name in ('.initramfs_data.cpio.d', 'gen_init_cpio', 'Makefile'):
                self.assertEqual((usr / name).read_bytes(), b'keep unless generated archive')
            builder.refresh_initramfs(source)  # Fresh/absent generated files are supported.


if __name__ == '__main__':
    unittest.main()
