"""Frozen cross-phase/generated interface checks; native policy tests are separate."""
import pathlib
import struct
import unittest
import re

ROOT = pathlib.Path(__file__).resolve().parents[1]


class RuntimeContract(unittest.TestCase):
    def test_frozen_evidence_contract_exists(self):
        text = (ROOT / "ShengLinuxMemoryEvidence.h").read_text()
        for value in ("0xf294fc92", "SHENG_MEMORY_HEADER_BYTES 80U",
                      "SHENG_MEMORY_REGION_BYTES 40U", "SHENG_MEMORY_MAX_REGIONS 127U",
                      "SHENG_MEMORY_REQUIRED_FLAGS 0x0fU", "PackedSpanBytes"):
            self.assertIn(value, text)
        self.assertEqual(struct.calcsize("<IHHIIQQQQQIIIIII"), 80)
        self.assertEqual(struct.calcsize("<QQQIIII"), 40)

    def test_artifact_has_fixed_paths_and_no_external_initrd(self):
        text = (ROOT / "ShengLinuxArtifact.h").read_text()
        for value in ("SHENG_LINUX_PATH_CHARS 32U", "SHENG_LINUX_CMDLINE_CHARS 128U",
                      "PackedBytes", "PackedSpanBytes", "FatSha256[32]",
                      "ImageSha256[32]", "DtbSha256[32]", "PackedSha256[32]"):
            self.assertIn(value, text)
        self.assertNotIn("Initrd", text)

    def test_source_closure_is_separate_and_generated_only_at_build(self):
        inf = (ROOT / "ShengLinuxLaunchDxe.inf").read_text()
        for source in ("ShengLinuxPolicy.c", "ShengLinuxHandoff.c", "ShengLinuxTables.c",
                       "ShengLinuxVolume.c", "ShengLinuxMemory.c", "generated/ShengLinuxArtifact.h"):
            self.assertIn(source, inf)
        for forbidden in ("ShengTouch", "Nvt", "UiPicker", "TimerLib", "UniXNULib"):
            self.assertNotIn(forbidden, inf)
        self.assertFalse((ROOT / "generated/ShengLinuxArtifact.h").exists())

    def test_only_normal_owned_file_image_loading_is_reachable(self):
        sources = "\n".join(p.read_text() for p in ROOT.glob("ShengLinux*.c"))
        for forbidden in (r"\bSetVariable\s*\(", r"\bWriteBlocks\s*\(", r"\bCreateEvent\s*\(",
                          r"\bSetTimer\s*\(", r"\bExitBootServices\s*\(", r"\bUniXNURun\s*\("):
            self.assertIsNone(re.search(forbidden, sources), forbidden)
        self.assertIn("gBS->LoadImage(FALSE,c->Parent,path,NULL,0", sources)
        self.assertIn("FileDevicePath(c->RamHandle", sources)
        self.assertNotIn("ShengGetPreparedMemoryEvidence", sources)
        self.assertIn("sheng_fixed_stream(&io", sources)
        self.assertIn("sheng_handoff(&io", sources)

    def test_genuine_console_precedes_memory_hard_stop(self):
        text = (ROOT / "ShengLinuxLaunch.c").read_text()
        self.assertLess(text.index("s=ShengLinuxConsole(c,gST)"), text.index("s=ShengLinuxMemoryStart(c)"))
        tables = (ROOT / "ShengLinuxTables.c").read_text()
        self.assertIn("gEfiSimpleTextOutProtocolGuid", tables)
        self.assertIn("t->ConsoleOutHandle=c->GopHandle;t->ConOut=out", re.sub(r"\s+", "", tables))
        self.assertIn("c->ConsoleReady", tables)
        self.assertIn("FrameBufferBase!=mode.FrameBufferBase", tables)
        self.assertIn("AllocateRuntimeCopyPool", tables)
        self.assertIn("ShengLinuxFallback", tables)


if __name__ == "__main__":
    unittest.main()
