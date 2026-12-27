"""Exact inherited SecurityStub dependency and existing producer/order boundary."""
import copy
import unittest
from test_build_inputs import tool


PCD = 'MdeModulePkg/Universal/PCD/Dxe/Pcd.inf'
SECURITY = 'MdeModulePkg/Universal/SecurityStubDxe/SecurityStubDxe.inf'
EXPECTED = bytes.fromhex('02f6f0a3134a26f03ef2e0dec512342f3408')


class SecurityDependencyTests(unittest.TestCase):
    def setUp(self):
        self.profile = {
            'dxe_modules': ['MdeModulePkg/Core/Dxe/DxeMain.inf', PCD, SECURITY],
            'module_inventory': [
                {'path': 'SiliciumPkg/Sec/Sec.inf', 'guid': '00000000-0000-0000-0000-000000000000', 'module_type': 'SEC'},
                {'path': PCD, 'guid': '80CF7257-87AB-47F9-A3FE-D50B76D89541', 'module_type': 'DXE_DRIVER'},
                {'path': SECURITY, 'guid': 'F80697E9-7FD6-4665-8646-88E33EF71DFC', 'module_type': 'DXE_DRIVER'},
            ],
        }

    def check(self, raw=EXPECTED, profile=None):
        validate = getattr(tool('export_build'), 'validate_security_dependency', None)
        self.assertTrue(callable(validate), 'exporter must validate the inherited dependency and existing producer order')
        return validate(raw, self.profile if profile is None else profile)

    def test_exact_source_derived_expression_accepts_existing_producer_before_consumer(self):
        self.check()

    def test_malformed_or_different_expression_is_never_accepted(self):
        for raw in (b'', b'\x06\x08', b'\x07\x08', EXPECTED[:-1], EXPECTED + b'\x00',
                    b'\x02' + b'\x00' * 16 + b'\x08', EXPECTED[:-1] + EXPECTED[:-1] + b'\x03\x08'):
            with self.subTest(raw=raw.hex()), self.assertRaisesRegex(ValueError, 'DEPEX'):
                self.check(raw)

    def test_profile_missing_duplicate_or_reversed_producer_is_rejected(self):
        for names in ([SECURITY], [PCD], [PCD, PCD, SECURITY], [PCD, SECURITY, SECURITY], [SECURITY, PCD]):
            profile = copy.deepcopy(self.profile)
            profile['dxe_modules'] = names
            with self.subTest(names=names), self.assertRaisesRegex(ValueError, 'producer|order'):
                self.check(profile=profile)

    def test_inventory_missing_duplicate_or_reversed_producer_is_rejected(self):
        for mode in ('missing', 'duplicate', 'reversed'):
            profile = copy.deepcopy(self.profile)
            entries = profile['module_inventory']
            if mode == 'missing':
                entries.pop(1)
            elif mode == 'duplicate':
                entries.append(copy.deepcopy(entries[1]))
            else:
                entries[1], entries[2] = entries[2], entries[1]
            with self.subTest(mode=mode), self.assertRaisesRegex(ValueError, 'producer|order'):
                self.check(profile=profile)

    def test_wrong_producer_or_security_module_identity_is_rejected(self):
        for index in (1, 2):
            for field, value in (('guid', '00000000-0000-0000-0000-000000000000'), ('module_type', 'UEFI_DRIVER')):
                profile = copy.deepcopy(self.profile)
                profile['module_inventory'][index][field] = value
                with self.subTest(index=index, field=field), self.assertRaisesRegex(ValueError, 'identity'):
                    self.check(profile=profile)


if __name__ == '__main__':
    unittest.main()
