import json
from pathlib import Path
import re
import shutil
import tempfile
import unittest
from test_build_inputs import ROOT,tool


class BridgeStagingTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory();self.addCleanup(self.tmp.cleanup)
        self.base=Path(self.tmp.name);self.uefi=self.base/'uefi';self.core=self.base/'core';self.launch=self.base/'launch'
        shutil.copytree(ROOT/'tests/build-fixtures/upstream',self.uefi)
        shutil.copytree(ROOT/'tests/build-fixtures/core',self.core)
        self.launch.mkdir()
        for name in ('ShengLinuxMemoryEvidence.h','ShengLinuxTypes.h','ShengLinuxArtifact.h'):
            shutil.copyfile(ROOT/name,self.launch/name)
        (self.launch/'ShengLinuxLaunchDxe.c').write_text('void entry(void) {}\n')
        (self.launch/'ShengLinuxLaunchDxe.inf').write_text('[Defines]\n BASE_NAME=ShengLinuxLaunchDxe\n FILE_GUID=68280cf4-2b8b-4e6a-b1b2-a30da0f5df2a\n[Sources]\n ShengLinuxLaunchDxe.c\n[LibraryClasses]\n BaseCryptLib\n')
        self.generated=self.base/'ShengLinuxArtifact.h';self.generated.write_text('/* immutable test metadata */\n')
        self.lock=json.loads((ROOT/'input-lock.json').read_text())

    def stage(self):
        return tool('stage_linux_bridge').stage(self.uefi,self.core,self.launch,self.generated,self.lock)

    def test_same_sec_state_is_exported_only_after_real_memory_consumption(self):
        report=self.stage()
        board=self.uefi/'Platforms/Xiaomi/shengPkg'
        self.assertEqual((board/'Library/MemoryMapLib/ShengLinuxMemoryEvidence.h').read_bytes(),(self.launch/'ShengLinuxMemoryEvidence.h').read_bytes())
        self.assertEqual((board/'Library/MemoryMapLib/ShengLinuxTypes.h').read_bytes(),(self.launch/'ShengLinuxTypes.h').read_bytes())
        sec=(self.uefi/'Silicon/Silicium/SiliciumPkg/Sec/Sec.c').read_text()
        self.assertLess(sec.index('Status = InitializeMemory ();'),sec.index('ShengPublishLiveMemoryEvidence ();'))
        init=(self.uefi/'Silicon/Silicium/SiliciumPkg/Library/MemoryInitPeiLib/MemoryInitPei.c').read_text()
        self.assertLess(init.index('Status = ArmConfigureMmu'),init.index('ShengMarkPreparedMemoryConsumed (MemoryDescriptor, MemoryDescriptorCount);'))
        self.assertLess(sec.index('HobConstructor'),sec.index('ShengPublishLiveMemoryEvidence ();'))
        memory=(board/'Library/MemoryMapLib/MemoryMapLib.c').read_text()
        self.assertIn('Descriptors == mPrepared',memory)
        self.assertIn('!mShengConsumed',memory)
        self.assertIn('Inputs[0].End - Inputs[0].Base',memory)
        self.assertEqual(len(report['dxe_modules']),17)
        self.assertEqual(report['dxe_modules'][-1],'shengPkg/ShengLinuxLaunch/ShengLinuxLaunchDxe.inf')
        dsc=(board/'sheng.dsc').read_text()
        self.assertIn('NULL|SecurityPkg/Library/DxeImageVerificationLib/DxeImageVerificationLib.inf',dsc)
        self.assertIn('!if $(ENABLE_SECUREBOOT) == 1',dsc)
        for name in ('ShengPickerPreview','ShengTouch','ShengKeyInputDxe','PartitionDxe','BdsDxe','VariableRuntimeDxe','DarwinBoot'):
            self.assertNotIn(name,(board/'sheng.fdf').read_text())

    def test_fd_handoff_is_reserved_with_existing_mmu_mapping(self):
        self.stage()
        memory=(self.uefi/'Platforms/Xiaomi/shengPkg/Library/MemoryMapLib/MemoryMapLib.c').read_text()
        names=('{"FD Reserved",','{"UEFI FD",','{"UEFI FD Reserved",')
        rows=[line.strip() for line in memory.splitlines() if line.lstrip().startswith(names)]
        self.assertEqual(rows,[
            '{"FD Reserved", 0xA7000000, 0x00100000, AddMem, MEM_RES, SYS_MEM_CAP, Reserv, WRITE_BACK},',
            '{"UEFI FD", 0xA7100000, 0x00300000, AddMem, MEM_RES, SYS_MEM_CAP, Reserv, WRITE_BACK},',
            '{"UEFI FD Reserved", 0xA7400000, 0x00200000, AddMem, SYS_MEM, SYS_MEM_CAP, BsData, WRITE_BACK},',
        ])

    def test_rmtfs_is_preserved_when_mpss_is_disabled(self):
        self.stage()
        memory=(self.uefi/'Platforms/Xiaomi/shengPkg/Library/MemoryMapLib/MemoryMapLib.c').read_text()
        self.assertIn('{"rmtfs-region@ccd00000", 0xCCD00000, 0x00280000, AddMem, MEM_RES, UNCACHEABLE, Reserv, UNCACHED_UNBUFFERED_XN}',memory)
        reclaim=memory.split('BOOLEAN Reclaim = ',1)[1].split(';',1)[0]
        self.assertNotIn('rmtfs-region@ccd00000',reclaim)
        self.assertIn('MpssDisabled && AsciiStrCmp (D.Name, "PIL Reserved gap0")',reclaim)

    def test_source_drift_rejects_before_any_checkout_mutation(self):
        path=self.uefi/'Silicon/Silicium/SiliciumPkg/Sec/Sec.c';path.write_text(path.read_text()+'\n// drift\n')
        board=self.uefi/'Platforms/Xiaomi/shengPkg/sheng.dsc';before=board.read_bytes()
        with self.assertRaisesRegex(ValueError,'anchor'):self.stage()
        self.assertEqual(board.read_bytes(),before)
        self.assertFalse((self.uefi/'Platforms/Xiaomi/shengPkg/ShengLinuxLaunch').exists())

    def test_frozen_shared_abi_drift_rejects_before_any_checkout_mutation(self):
        header=self.launch/'ShengLinuxMemoryEvidence.h';header.write_text(header.read_text()+'\n/* ABI drift */\n')
        board=self.uefi/'Platforms/Xiaomi/shengPkg/sheng.dsc';before=board.read_bytes()
        with self.assertRaisesRegex(ValueError,'shared ABI'):self.stage()
        self.assertEqual(board.read_bytes(),before)


if __name__=='__main__':unittest.main()
