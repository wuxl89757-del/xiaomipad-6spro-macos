"""Exercise required-gate behavior and actual production-source command assembly."""
import contextlib
import importlib.util
import io
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

SPEC = importlib.util.spec_from_file_location("linux_runtime_runner", Path(__file__).with_name("run_host_tests.py"))
RUNNER = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(RUNNER)


class RuntimeRunner(unittest.TestCase):
    def test_required_native_gate_does_not_silently_skip(self):
        with patch.dict(os.environ, {}, clear=True), patch.object(RUNNER.shutil, "which", return_value=None), \
             patch.object(RUNNER.subprocess, "run"), contextlib.redirect_stdout(io.StringIO()) as output:
            self.assertEqual(RUNNER.main(["--require-compiler"]), 2)
            self.assertIn("UNRUN", output.getvalue())

    def test_compiles_the_production_policy_and_handoff(self):
        calls = []
        def run(command, **kwargs):
            calls.append(command)
            return subprocess.CompletedProcess(command, 0, "model fixture output\n", "")
        with patch.dict(os.environ, {"CC": "reviewed-cc"}), patch.object(RUNNER.subprocess, "run", side_effect=run), \
             contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(RUNNER.main(["--require-compiler"]), 0)
        compile_command = next(c for c in calls if c[0] == "reviewed-cc")
        for value in ("ShengLinuxPolicy.c", "ShengLinuxHandoff.c", "test_runtime.c"):
            self.assertTrue(any(x.endswith(value) for x in compile_command), value)
        self.assertIn("-DSHENG_LINUX_HOST_TEST", compile_command)
        self.assertIn("-Werror", compile_command)

    def test_wrong_dtb_stops_before_compiler(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "wrong.dtb"
            path.write_bytes(b"unrelated")
            with patch.object(RUNNER.subprocess, "run") as run, contextlib.redirect_stderr(io.StringIO()):
                with self.assertRaises(SystemExit) as result:
                    RUNNER.main(["--require-dtb", "--dtb", str(path), "--require-compiler"])
                self.assertEqual(result.exception.code, 2)
                self.assertEqual(run.call_count, 1)  # Python checks only, no compile or model run.


if __name__ == "__main__":
    unittest.main()
