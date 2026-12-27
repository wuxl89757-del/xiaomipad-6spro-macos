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
    args = parser.parse_args()
    here = Path(__file__).resolve().parent
    env = dict(os.environ, PYTHONDONTWRITEBYTECODE="1")
    subprocess.run([sys.executable, "-m", "unittest", "discover", "-s", str(here), "-p", "test_assets.py", "-v"], check=True, env=env)
    configured = os.environ.get("CC")
    compiler = shlex.split(configured) if configured else next(([p] for p in (shutil.which("cc"), shutil.which("clang"), shutil.which("gcc")) if p), None)
    if compiler is None:
        print("UNRUN: C layout/navigation checks and firmware compilation: no host C compiler is configured.", flush=True)
        return 2 if args.require_compiler else 0
    with tempfile.TemporaryDirectory(prefix="sheng-picker-tests-") as folder:
        exe = Path(folder) / ("test_picker.exe" if os.name == "nt" else "test_picker")
        command = compiler + ["-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic", str(here / "test_picker.c"), "-o", str(exe)]
        print("Compiling preview layout/navigation checks", flush=True)
        subprocess.run(command, check=True)
        subprocess.run([str(exe)], check=True)
    print("Host checks passed. Project Mu AArch64 build and physical-device test are separate required gates.", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
