"""Run Linux launcher contracts and native production-policy models."""
from pathlib import Path
import argparse
import hashlib
import os
import shlex
import shutil
import subprocess
import sys
import tempfile

DTB_SHA = "d0e4d4b375abecdba77cbeddd549dc48196d86c7644b910c468b3d4796a3ce83"


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--require-compiler", action="store_true")
    parser.add_argument("--dtb", type=Path)
    parser.add_argument("--require-dtb", action="store_true")
    args = parser.parse_args(argv)
    here = Path(__file__).resolve().parent
    subprocess.run([sys.executable, "-m", "unittest", "discover", "-s", str(here),
                    "-p", "test_runtime_*.py", "-v"], check=True,
                   env=dict(os.environ, PYTHONDONTWRITEBYTECODE="1"))
    if args.require_dtb and args.dtb is None:
        parser.error("--require-dtb requires the exact extracted matching mainline DTB")
    if args.dtb is not None:
        raw = args.dtb.read_bytes()
        if len(raw) != 144735 or hashlib.sha256(raw).hexdigest() != DTB_SHA:
            parser.error("DTB identity differs from the frozen source5732bcc artifact")
    configured = os.environ.get("CC")
    compiler = shlex.split(configured) if configured else next(
        ([p] for p in (shutil.which("cc"), shutil.which("clang"), shutil.which("gcc")) if p), None)
    if compiler is None:
        print("UNRUN: native runtime/FDT/map/stream/table/handoff models: no host C compiler.", flush=True)
        return 2 if args.require_compiler else 0
    with tempfile.TemporaryDirectory(prefix="sheng-linux-runtime-") as temp:
        exe = Path(temp) / ("runtime.exe" if os.name == "nt" else "runtime")
        command = compiler + ["-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-pedantic",
                              "-DSHENG_LINUX_HOST_TEST", str(here / "test_runtime.c"),
                              str(here.parent / "ShengLinuxPolicy.c"),
                              str(here.parent / "ShengLinuxHandoff.c"), "-o", str(exe)]
        subprocess.run(command, check=True)
        completed = subprocess.run([str(exe)] + ([str(args.dtb.resolve())] if args.dtb else []),
                                   check=True, text=True, capture_output=True)
        print(completed.stdout, end="")
        if completed.stderr:
            print(completed.stderr, file=sys.stderr, end="")
        if args.require_dtb and "PASS actual matching mainline DTB production-parser gate" not in completed.stdout:
            raise RuntimeError("actual matching DTB parser gate did not execute")
    print("Native models passed; AArch64/profile/security and hardware gates remain separate.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
