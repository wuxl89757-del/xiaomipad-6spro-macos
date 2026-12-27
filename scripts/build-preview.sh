#!/usr/bin/env bash
# Isolated Ubuntu 24.04 firmware-only preview. SPDX-License-Identifier: BSD-2-Clause
set -euo pipefail
ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
BUILD_ROOT=${BUILD_ROOT:-$ROOT/.build/preview}
DIST="$ROOT/dist"
LOG="$DIST/logs"
mkdir -p "$BUILD_ROOT" "$LOG"
BUILD_ROOT=$(cd "$BUILD_ROOT" && pwd)
[[ "$BUILD_ROOT" != *' '* ]] || { echo 'EDK II requires a build path without spaces' >&2; exit 2; }
export GIT_TERMINAL_PROMPT=0
export GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=credential.helper GIT_CONFIG_VALUE_0=
export LC_ALL=C.UTF-8 TZ=UTC PYTHON_COMMAND=python3 PYTHONDONTWRITEBYTECODE=1
export SOURCE_DATE_EPOCH=1798243200
export CLANG_BIN="$(llvm-config-18 --bindir)/"
export PATH="$CLANG_BIN:$PATH"
for tool in clang lld-link llvm-lib llvm-rc llvm-objcopy; do
  [[ -x "$CLANG_BIN$tool" ]] || { echo "Missing LLVM 18 tool: $CLANG_BIN$tool" >&2; exit 2; }
done
UEFI_DIR="$BUILD_ROOT/uefi-sheng"
DEVICE_DIR="$BUILD_ROOT/device"
SOC_DIR="$BUILD_ROOT/soc"
TOUCH_FIRMWARE="$DEVICE_DIR/firmware/novatek/novatek_nt36532_n81a_fw_csot.bin"
TOUCH_HEADER="$BUILD_ROOT/touch-generated/ShengTouchFirmware.h"
JOBS=${JOBS:-4}

run_logged() {
  local name=$1
  shift
  "$@" 2>&1 | tee "$LOG/$name.log"
}

fetch_source() {
  local name=$1 target=$2 url revision
  [[ ! -e "$target" ]] || { echo "Use a fresh BUILD_ROOT; target exists: $target" >&2; return 2; }
  url=$(python3 -c 'import json,sys;print(json.load(open(sys.argv[1]))[sys.argv[2]]["url"])' "$ROOT/source-lock.json" "$name")
  revision=$(python3 -c 'import json,sys;print(json.load(open(sys.argv[1]))[sys.argv[2]]["commit"])' "$ROOT/source-lock.json" "$name")
  git init -q "$target"
  git -C "$target" remote add origin "$url"
  git -C "$target" -c protocol.version=2 fetch --depth=1 origin "$revision"
  git -C "$target" checkout -q --detach FETCH_HEAD
  [[ $(git -C "$target" rev-parse HEAD) == "$revision" ]]
}

fetch_inputs() {
  fetch_source firmware "$UEFI_DIR"
  fetch_source device "$DEVICE_DIR"
  fetch_source soc "$SOC_DIR"
  # Only Project Mu source is needed. No Binaries, ACPI binaries, macOS, XNU
  # sources, payloads or donor firmware are fetched by this build.
  git -C "$UEFI_DIR" submodule update --init --depth=1 -- Common/Mu Common/Mu_OEM_Sample Mu_Basecore
  python3 - "$ROOT/source-lock.json" "$UEFI_DIR" <<'PY'
import json,subprocess,sys
from pathlib import Path
lock=json.load(open(sys.argv[1])); root=Path(sys.argv[2])
for name, revision in lock['mu_gitlinks'].items():
    actual=subprocess.check_output(['git','-C',str(root/name),'rev-parse','HEAD'],text=True).strip()
    if actual != revision: raise SystemExit('Mu gitlink mismatch: '+name)
PY
  # The compiler and libfdt use these exact nested gitlinks. Unrelated SPDM,
  # crypto and test submodules are not required by this profile.
  git -C "$UEFI_DIR/Mu_Basecore" submodule update --init --depth=1 -- \
    MdePkg/Library/BaseFdtLib/libfdt MdePkg/Library/MipiSysTLib/mipisyst \
    BaseTools/Source/C/BrotliCompress/brotli MdeModulePkg/Library/BrotliCustomDecompressLib/brotli
  git -C "$UEFI_DIR" submodule status
  git -C "$UEFI_DIR/Mu_Basecore" submodule status
}

compile_dtb() {
  local dtb="$BUILD_ROOT/sheng.dtb"
  dtc -I dts -O dtb -i "$SOC_DIR/dts" -o "$dtb" "$DEVICE_DIR/dts/sheng.dts"
  # The target's validated boot-image path adds this ABL-named node even when
  # the source already has the same reservation at framebuffer@b8000000.
  fdtput -p -t s "$dtb" /reserved-memory/splash_region label cont_splash_region
  fdtput -p -t x "$dtb" /reserved-memory/splash_region reg 0 b8000000 0 2b00000
  python3 - "$dtb" <<'PY'
import subprocess,sys
p=sys.argv[1]; node='/reserved-memory/splash_region'
def get(kind,key):
    return subprocess.check_output(['fdtget','-t',kind,p,node,key],text=True).strip()
if get('s','label') != 'cont_splash_region': raise SystemExit('ABL splash label mismatch')
if [int(x,16) for x in get('x','reg').split()] != [0,0xb8000000,0,0x2b00000]:
    raise SystemExit('ABL splash reservation mismatch')
print('verified ABL splash_region label/reg')
PY
}

run_logged safety-tests python3 -m unittest discover -s "$ROOT/tests" -v
run_logged picker-tests python3 "$ROOT/preview/tests/run_host_tests.py" --require-compiler
run_logged fetch fetch_inputs
# The real public controller firmware is available only after the pinned device
# checkout. Keep its protocol/compiler gate distinct from pre-fetch unit tests.
run_logged touch-firmware-tests python3 "$ROOT/preview/tests/run_host_tests.py" \
  --firmware "$TOUCH_FIRMWARE" --require-compiler --require-firmware
run_logged touch-staging-tests env SHENG_TOUCH_FIRMWARE="$TOUCH_FIRMWARE" \
  python3 -m unittest discover -s "$ROOT/tests" -p test_touch_staging.py -v
run_logged touch-generation python3 "$ROOT/preview/tools/generate_touch_firmware.py" \
  --firmware "$TOUCH_FIRMWARE" --output "$TOUCH_HEADER"
run_logged staging python3 "$ROOT/scripts/stage_preview.py" --uefi "$UEFI_DIR" \
  --preview "$ROOT/preview" --report "$BUILD_ROOT/staging.json" \
  --touch-header "$TOUCH_HEADER" --touch-firmware "$TOUCH_FIRMWARE"

# Environment and defines follow the target build-uefi-sheng.sh contract.
# BaseTools comes from the target Mu gitlink, without a UniXNU dependency.
export WORKSPACE="$UEFI_DIR"
export EDK_TOOLS_PATH="$UEFI_DIR/Mu_Basecore/BaseTools"
export CONF_PATH="$BUILD_ROOT/Conf"
export PACKAGES_PATH="$UEFI_DIR:$UEFI_DIR/Platforms/Xiaomi:$UEFI_DIR/Mu_Basecore:$UEFI_DIR/Common/Mu:$UEFI_DIR/Common/Mu_OEM_Sample:$UEFI_DIR/Silicon/Qualcomm:$UEFI_DIR/Silicon/Silicium"
export PATH="$EDK_TOOLS_PATH/BinWrappers/PosixLike:$EDK_TOOLS_PATH/Source/C/bin:$PATH"
mkdir -p "$CONF_PATH"
for name in target tools_def build_rule; do
  cp "$EDK_TOOLS_PATH/Conf/$name.template" "$CONF_PATH/$name.txt"
done
run_logged basetools make -C "$EDK_TOOLS_PATH" -j"$JOBS"
# Preserve the established sheng GIC fix. No image-verification or variable
# service patches are applied. The complete checkout is disposable.
run_logged gic-patch git -C "$UEFI_DIR/Mu_Basecore" apply --check "$UEFI_DIR/Resources/MuPatches/Gic-Spurious.patch"
git -C "$UEFI_DIR/Mu_Basecore" apply "$UEFI_DIR/Resources/MuPatches/Gic-Spurious.patch"
cd "$WORKSPACE"
run_logged firmware build -p Platforms/Xiaomi/shengPkg/sheng.dsc -a AARCH64 -b DEBUG \
  -t CLANGPDB -n "$JOBS" -D FD_BASE=0xA7100000 -D FD_SIZE=0x300000 \
  -D FD_BLOCKS=768 -D ENABLE_SECUREBOOT=1 -D DEVICE_MODEL=sheng \
  -D MEMORY_PROTECTION=TRUE -D SHIP_MODE=FALSE -D BUILDID_STRING=sheng-picker-preview \
  -D SHENG_RAM_GB=16 -D SHENG_BOOT_GUARD=0
run_logged bootshim make -C "$UEFI_DIR/BootShim" REQUIRES_KERNEL_HEADER=1 FD_BASE=0xA7100000 FD_SIZE=0x300000
run_logged dtb compile_dtb
cp "$UEFI_DIR/Build/shengPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd" "$DIST/SHENG_EFI.fd"
run_logged packaging python3 "$ROOT/scripts/bootimg_v4.py" --shim "$UEFI_DIR/BootShim/BootShim.bin" \
  --fd "$DIST/SHENG_EFI.fd" --dtb "$BUILD_ROOT/sheng.dtb" \
  --output "$DIST/sheng-picker-preview-16gb.img" --report "$BUILD_ROOT/boot.json"
python3 "$ROOT/scripts/write_manifest.py" --root "$ROOT" --build "$BUILD_ROOT"
echo 'Firmware-only preview packaged. No hardware test has been performed by this workflow.'
