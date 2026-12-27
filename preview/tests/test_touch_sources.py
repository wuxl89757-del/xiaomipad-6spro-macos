"""Fail-closed checks for pinned touch imports, firmware generation and TPL boundaries."""
from pathlib import Path
import hashlib
import importlib.util
import contextlib
import io
import os
import sys
import tempfile
import re
import tomllib
from types import SimpleNamespace
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]

CANONICAL_TOUCH_IMPORTS = {
    "touch/target/LICENSE": "5b1d3d911103cb0f41641ec0964c5ac1f7e229f57aa072b6ac38bae913a1307b",
    "touch/upstream/NvtProtocol.c": "0a96972cdf94b37b784ce2aee0d620aef591f49a2bbdd6b385ffb73ddc636f20",
    "touch/upstream/NvtProtocol.h": "67866d0eae703cb7a2c095a9b1fddc03078f1addf1c5f088990694805f381208",
    "touch/upstream/NvtTouchCore.c": "5f8dc1cb7aa358862565649f91c35ae2f4b640d04301663bac7e9e907853ddfd",
    "touch/upstream/NvtTouchCore.h": "2b1eba8429b15ef9a3b7e29365ff3be94720193dde151f3fa2b4a08c7448b169",
    "touch/upstream/LICENSE": "cfc7749b96f63bd31c3c42b5c471bf756814053e847c10f3eb003417bc523d30",
    "touch/upstream/NOTICE": "1641d4ebb472defcd272fdf91c1a75695a1d3e86be0d7e6aeccf733eb8b8b18e",
    "touch/upstream/Test/nvt-protocol.c": "1e52a820c707af1664ee8d698680efbe75c9be492d8924de7277d589a37b609b",
    "touch/upstream/Test/touch-core.c": "dba060731c6f235d9949dbcdd1624d2346a39284912eb1cad9ff7bce3e750069",
    "touch/donor/TouchSpiTiming.h": "f79cd0b70fcdb93643de9d378c3b999b7bab4b7f0ecd50098591d64b07183f31",
    "touch/donor/TouchSpiTlmm.h": "f1103b3565709812b401ef1c0d41ceafaa1f166f77483ad53f0668cb0e5c4a50",
    "touch/target/TouchBoard.h": "279096ba9f2e38b2d804e882d8070e6c91bee35078d0861908d6bb20128428ca",
}


class TouchSources(unittest.TestCase):
    def test_canonical_imports(self):
        manifest = tomllib.loads((ROOT / "touch/ORIGIN.toml").read_text())
        self.assertEqual(manifest["upstream"]["commit"], "3a7a0be1334fbebaea5081400e2d5481de4a26b4")
        self.assertEqual(len(manifest["file"]), len(CANONICAL_TOUCH_IMPORTS))
        self.assertEqual({item["path"]: item["sha256"] for item in manifest["file"]}, CANONICAL_TOUCH_IMPORTS)
        for item in manifest["file"]:
            self.assertEqual(hashlib.sha256((ROOT / item["path"]).read_bytes()).hexdigest(), item["sha256"], item["path"])

    def test_generator_rejects_unverified_firmware_without_output(self):
        spec = importlib.util.spec_from_file_location("touch_generator", ROOT / "tools/generate_touch_firmware.py")
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        with tempfile.TemporaryDirectory() as name:
            path = Path(name)
            (path / "bad.bin").write_bytes(b"\0" * module.FIRMWARE_SIZE)
            with self.assertRaises(ValueError):
                module.generate(path / "bad.bin", path / "out.h")
            self.assertFalse((path / "out.h").exists())

    def test_timer_is_waitable_and_spi_has_no_event_callback(self):
        main = (ROOT / "ShengPickerPreviewDxe.c").read_text()
        adapter = (ROOT / "ShengTouch.c").read_text()
        self.assertIn("CreateEvent (EVT_TIMER, TPL_APPLICATION, NULL", main)
        self.assertNotIn("EVT_NOTIFY_WAIT", adapter)
        self.assertNotIn("EVT_NOTIFY_SIGNAL", adapter)
        self.assertNotIn("133", adapter)
        self.assertNotIn("pace_queued", (ROOT / "ShengTouchGpio.h").read_text())

    def test_touch_status_has_real_glyphs_and_fits_the_band(self):
        assets = (ROOT / "generated/PickerAssets.h").read_text()
        body = re.search(r"gPickerGlyphs\[[^;=]*?=\s*\{(.*?)\n\};", assets, re.S).group(1)
        glyphs = {}
        for row in re.findall(r"\{([^{}]+)\}", body):
            values = [int(n, 0) for n in re.findall(r"-?0x[\dA-Fa-f]+|-?\b\d+\b", row)]
            glyphs[values[0]] = values[1]
        for source in [ROOT / "ShengTouch.c"]:
            for text in re.findall(r'L"([^"\\]*)"', source.read_text()):
                # 60s startup cap, 16-bit frame counter and bounded frame read time.
                rendered = text.replace("%u", "60000").replace("%d", "-110")
                self.assertTrue(all(ord(c) in glyphs for c in rendered), rendered)
                self.assertLessEqual(sum(glyphs[ord(c)] for c in rendered), 1600, rendered)

    def test_snapshot_guard_is_the_only_full_frame_admission(self):
        logic = (ROOT / "ShengTouchLogic.h").read_text()
        adapter = (ROOT / "ShengTouch.c").read_text()
        self.assertNotRegex(logic, r"\bsheng_touch_frame\s*\(")
        self.assertIn("sheng_touch_snapshot", logic)
        self.assertIn("const uint8_t *before", logic)
        self.assertIn("const uint8_t *after", logic)
        self.assertIn("nvt_peek_frame_header(&mTouch->chip,mTouch->peek_after)", adapter)
        self.assertIn("sheng_touch_snapshot(&mTouch->filter", adapter)
        self.assertNotIn("sheng_touch_frame(", adapter)
        self.assertNotIn("nvt_touch_process(", adapter)
        read = adapter.index("nvt_read_frame(&mTouch->chip,mTouch->frame)")
        after = adapter.index("nvt_peek_frame_header(&mTouch->chip,mTouch->peek_after)")
        admit = adapter.index("sheng_touch_snapshot(&mTouch->filter")
        self.assertLess(read, after)
        self.assertLess(after, admit)

    def test_only_upstream_host_core_model_links_math_after_sources(self):
        spec = importlib.util.spec_from_file_location("host_test_runner", ROOT / "tests/run_host_tests.py")
        runner = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(runner)
        commands = []

        def record(command, **kwargs):
            commands.append(command)
            return SimpleNamespace(stdout="host command assembly only\n", stderr="")

        with mock.patch.dict(os.environ, {"CC": "assembly-only-cc"}), \
             mock.patch.object(sys, "argv", ["run_host_tests.py"]), \
             mock.patch.object(runner.subprocess, "run", side_effect=record), \
             contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(runner.main(), 0)
        compiled = [command for command in commands if command[0] == "assembly-only-cc"]
        self.assertEqual(len(compiled), 5)
        core = next(command for command in compiled if str(ROOT / "touch/upstream/Test/touch-core.c") in command)
        self.assertEqual(core[-1], "-lm")
        self.assertLess(core.index(str(ROOT / "touch/upstream/NvtTouchCore.c")), core.index("-lm"))
        self.assertTrue(all("-lm" not in command for command in compiled if command is not core))
        self.assertNotIn("-lm", (ROOT / "ShengPickerPreviewDxe.inf").read_text())


if __name__ == "__main__":
    unittest.main()
