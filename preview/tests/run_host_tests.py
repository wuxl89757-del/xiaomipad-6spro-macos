"""Run preview tests; CI must use --require-compiler so C checks cannot be skipped."""
from pathlib import Path
import argparse
import os
import shlex
import shutil
import subprocess
import sys
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--require-compiler", action="store_true")
    parser.add_argument("--firmware", type=Path)
    parser.add_argument("--require-firmware", action="store_true")
    args = parser.parse_args()
    here = Path(__file__).resolve().parent
    env = dict(os.environ, PYTHONDONTWRITEBYTECODE="1")
    subprocess.run([sys.executable, "-m", "unittest", "discover", "-s", str(here), "-p", "test_*.py", "-v"], check=True, env=env)
    if args.require_firmware and args.firmware is None:
        parser.error("--require-firmware needs --firmware from the pinned public source")
    if args.firmware is not None:
        import importlib.util
        spec = importlib.util.spec_from_file_location("touch_generator", here.parent / "tools/generate_touch_firmware.py")
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        module.verify_firmware(args.firmware)
    configured = os.environ.get("CC")
    compiler = shlex.split(configured) if configured else next(([p] for p in (shutil.which("cc"), shutil.which("clang"), shutil.which("gcc")) if p), None)
    if compiler is None:
        print("UNRUN: C picker/touch/GPIO/upstream checks and firmware compilation: no host C compiler is configured.", flush=True)
        return 2 if args.require_compiler else 0
    with tempfile.TemporaryDirectory(prefix="sheng-picker-tests-") as folder:
        exe = Path(folder) / ("test_picker.exe" if os.name == "nt" else "test_picker")
        command = compiler + ["-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic", str(here / "test_picker.c"), "-o", str(exe)]
        print("Compiling preview layout/navigation checks", flush=True)
        subprocess.run(command, check=True)
        subprocess.run([str(exe)], check=True)
        upstream = here.parent / "touch/upstream"
        # Canonical upstream has several one-line conditional statements. Keep its
        # bytes intact; compile it with its normal Wall/Wextra flags, without Werror.
        common = [str(upstream / "NvtProtocol.c"), str(upstream / "NvtTouchCore.c")]
        touch_exe = Path(folder) / ("test_touch.exe" if os.name == "nt" else "test_touch")
        subprocess.run(compiler + ["-std=c11", "-O2", "-Wall", "-Wextra", str(here / "test_touch.c"), *common, "-o", str(touch_exe)], check=True)
        subprocess.run([str(touch_exe)], check=True)
        dma_exe = Path(folder) / ("test_dma.exe" if os.name == "nt" else "test_dma")
        subprocess.run(compiler + ["-std=c11", "-O2", "-Wall", "-Wextra", str(here / "test_dma.c"), str(here.parent / "ShengTouchDma.c"), "-o", str(dma_exe)], check=True)
        subprocess.run([str(dma_exe)], check=True)
        for source, library in [("touch-core.c", "NvtTouchCore.c"), ("nvt-protocol.c", "NvtProtocol.c")]:
            test_exe = Path(folder) / (source.replace(".c", ".exe" if os.name == "nt" else ""))
            # Only the host model uses exp/lround; firmware core remains integer-only.
            link_flags = ["-lm"] if source == "touch-core.c" else []
            subprocess.run(compiler + ["-std=c11", "-O2", "-Wall", "-Wextra", str(upstream / "Test" / source), str(upstream / library), "-o", str(test_exe)] + link_flags, check=True)
            command = [str(test_exe)]
            if source == "nvt-protocol.c" and args.firmware is not None:
                command.append(str(args.firmware.resolve()))
            completed = subprocess.run(command, check=True, text=True, capture_output=True)
            print(completed.stdout, end="")
            if completed.stderr:
                print(completed.stderr, file=sys.stderr, end="")
            if args.require_firmware and source == "nvt-protocol.c" and "real-firmware parse and model download with CRC" not in completed.stdout:
                raise RuntimeError("real-firmware model test did not run")
    print("Host checks passed. Project Mu AArch64 build and physical-device test are separate required gates.", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
