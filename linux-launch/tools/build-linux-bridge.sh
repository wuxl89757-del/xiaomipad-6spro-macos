#!/usr/bin/env bash
# Isolated fixed-artifact EFI bridge; no Linux build. SPDX-License-Identifier: BSD-2-Clause-Patent
set -euo pipefail
REPO=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
TOOLS="$REPO/linux-launch/tools"
LOCK="$REPO/linux-launch/input-lock.json"
WORK=${BRIDGE_WORK:-$REPO/.build/linux-bridge}
CACHE=${BRIDGE_CACHE:-$REPO/.build/bridge-artifact-cache}
DIST="$REPO/dist/linux-bridge"
[[ ! -e "$WORK" ]] || { echo 'Use a fresh BRIDGE_WORK; no implicit recursive cleanup.' >&2; exit 2; }
mkdir -p "$WORK" "$DIST/logs"
WORK=$(cd "$WORK" && pwd)
[[ "$WORK" != *' '* ]] || { echo 'EDK II requires a workspace without spaces.' >&2; exit 2; }
export GIT_TERMINAL_PROMPT=0 GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=credential.helper GIT_CONFIG_VALUE_0=
export LC_ALL=C.UTF-8 TZ=UTC PYTHON_COMMAND=python3 PYTHONDONTWRITEBYTECODE=1 SOURCE_DATE_EPOCH=1798382619
export CLANG_BIN="$(llvm-config-18 --bindir)/"
export PATH="$CLANG_BIN:$PATH"
for name in clang lld-link llvm-lib llvm-rc llvm-objcopy; do [[ -x "$CLANG_BIN$name" ]] || { echo "Missing LLVM18 tool $name" >&2; exit 2; }; done
UEFI="$WORK/uefi-sheng"
CORE="$WORK/core"
DEVICE="$WORK/device"
SOC="$WORK/soc"
logged() { local name=$1; shift; "$@" 2>&1 | tee "$DIST/logs/$name.log"; }
fetch() {
  local url=$1 revision=$2 directory=$3 sparse=${4:-}
  git init -q "$directory"
  git -C "$directory" config core.autocrlf false
  git -C "$directory" remote add origin "$url"
  git -C "$directory" -c protocol.version=2 fetch --filter=blob:none --depth=1 origin "$revision"
  if [[ -n "$sparse" ]]; then
    git -C "$directory" sparse-checkout init --cone
    git -C "$directory" sparse-checkout set scripts/unixnu package/UniXNUPkg/Driver/UniXNURamDiskDxe
  fi
  git -C "$directory" checkout -q --detach FETCH_HEAD
  [[ $(git -C "$directory" rev-parse HEAD) == "$revision" ]]
}
fetch_inputs() {
  python3 - "$REPO/source-lock.json" "$LOCK" <<'PY'
import hashlib,json,sys
raw=open(sys.argv[1],'rb').read();lock=json.load(open(sys.argv[2]))
if hashlib.sha256(raw).hexdigest()!=lock['base_source_lock_sha256']:raise SystemExit('pinned base source-lock bytes differ; no implicit migration')
PY
  fetch https://github.com/UniXNU/uefi-sheng.git f8cd5789f33614fabee0901fbb512b050efbaa58 "$UEFI"
  fetch https://github.com/UniXNU/UniXNU.git 24d4779e28a6536f18d42bdcb1ea5ce8f5a09009 "$CORE" sparse
  fetch https://github.com/UniXNU/UniXNU-sheng.git 57c106525f340cb869d4f6f98501bc7a1fcbc054 "$DEVICE"
  fetch https://github.com/UniXNU/UniXNU-sm8550-common.git 507be685956d29a7e0f256f44547b732618c5375 "$SOC"
  git -C "$UEFI" submodule update --init --depth=1 -- Common/Mu Common/Mu_OEM_Sample Mu_Basecore Silicon/Silicium/OpensslPkg/Library/OpensslLib/openssl
  python3 - "$LOCK" "$UEFI" <<'PY'
import json,subprocess,sys
from pathlib import Path
lock=json.load(open(sys.argv[1]));root=Path(sys.argv[2]);pins=dict(lock['sources']['mu_gitlinks']);pins[lock['openssl_gitlink']['path']]=lock['openssl_gitlink']['commit']
for name,expected in pins.items():
 actual=subprocess.check_output(['git','-C',str(root/name),'rev-parse','HEAD'],text=True).strip()
 if actual!=expected:raise SystemExit('source gitlink differs: '+name)
PY
  git -C "$UEFI/Mu_Basecore" submodule update --init --depth=1 -- MdePkg/Library/BaseFdtLib/libfdt MdePkg/Library/MipiSysTLib/mipisyst BaseTools/Source/C/BrotliCompress/brotli MdeModulePkg/Library/BrotliCustomDecompressLib/brotli
  python3 "$TOOLS/fetch_metadata_dependencies.py" --mu "$UEFI/Mu_Basecore" --lock "$LOCK"
  git -C "$UEFI" submodule status
}
compile_dummy() {
  dtc -I dts -O dtb -i "$SOC/dts" -o "$WORK/outer.dtb" "$DEVICE/dts/sheng.dts"
  fdtput -p -t s "$WORK/outer.dtb" /reserved-memory/splash_region label cont_splash_region
  fdtput -p -t x "$WORK/outer.dtb" /reserved-memory/splash_region reg 0 b8000000 0 2b00000
  python3 - "$LOCK" "$WORK/outer.dtb" <<'PY'
import hashlib,json,sys
lock=json.load(open(sys.argv[1]));d=open(sys.argv[2],'rb').read();t=lock['transport']
if len(d)!=t['outer_dtb_bytes'] or hashlib.sha256(d).hexdigest()!=t['outer_dtb_sha256']:raise SystemExit('accepted outer dummy DTB bytes differ')
PY
}
logged build-tests python3 -m unittest discover -s "$REPO/linux-launch/tests" -p 'test_build_*.py' -v
logged runtime-models python3 "$REPO/linux-launch/tests/run_host_tests.py" --require-compiler
logged fetch fetch_inputs
export WORKSPACE="$UEFI"
export EDK_TOOLS_PATH="$UEFI/Mu_Basecore/BaseTools"
export CONF_PATH="$WORK/Conf"
export PACKAGES_PATH="$UEFI:$UEFI/Platforms/Xiaomi:$CORE/package:$UEFI/Mu_Basecore:$UEFI/Common/Mu:$UEFI/Common/Mu_OEM_Sample:$UEFI/Silicon/Qualcomm:$UEFI/Silicon/Silicium"
export PATH="$EDK_TOOLS_PATH/BinWrappers/PosixLike:$EDK_TOOLS_PATH/Source/C/bin:$PATH"
mkdir -p "$CONF_PATH"
for name in target tools_def build_rule; do cp "$EDK_TOOLS_PATH/Conf/$name.template" "$CONF_PATH/$name.txt"; done
logged basetools make -C "$EDK_TOOLS_PATH" -j4
logged payload python3 "$TOOLS/prepare_linux_payload.py" --lock "$LOCK" --cache "$CACHE" --work "$WORK/payload" --core "$CORE" --uefi "$UEFI"
logged runtime-dtb-models python3 "$REPO/linux-launch/tests/run_host_tests.py" --require-compiler --require-dtb --dtb "$WORK/payload/stage/boot/sheng.dtb"
logged staging python3 "$TOOLS/stage_linux_bridge.py" --uefi "$UEFI" --core "$CORE" --launcher "$REPO/linux-launch" --generated "$WORK/payload/generated/ShengLinuxArtifact.h" --lock "$LOCK" --report "$WORK/profile-audit.json"
logged gic-patch git -C "$UEFI/Mu_Basecore" apply --check "$UEFI/Resources/MuPatches/Gic-Spurious.patch"
git -C "$UEFI/Mu_Basecore" apply "$UEFI/Resources/MuPatches/Gic-Spurious.patch"
cd "$UEFI"
logged firmware build -p Platforms/Xiaomi/shengPkg/sheng.dsc -a AARCH64 -b DEBUG -t CLANGPDB -n 4 \
  -D FD_BASE=0xA7100000 -D FD_SIZE=0x300000 -D FD_BLOCKS=768 -D ENABLE_SECUREBOOT=1 -D DEVICE_MODEL=sheng \
  -D MEMORY_PROTECTION=TRUE -D SHIP_MODE=FALSE -D BUILDID_STRING=sheng-linux-bridge -D SHENG_RAM_GB=16 -D SHENG_BOOT_GUARD=0 \
  -y "$WORK/build-report.txt" -Y PCD -Y LIBRARY -Y DEPEX -Y FLASH
logged bootshim make -C "$UEFI/BootShim" REQUIRES_KERNEL_HEADER=1 FD_BASE=0xA7100000 FD_SIZE=0x300000
logged outer-dtb compile_dummy
cp "$UEFI/Build/shengPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd" "$DIST/SHENG_EFI.fd"
logged packaging python3 "$TOOLS/bootimg_bridge_v4.py" --shim "$UEFI/BootShim/BootShim.bin" --fd "$DIST/SHENG_EFI.fd" --outer-dtb "$WORK/outer.dtb" --packed "$WORK/payload/linux.packed" --lock "$LOCK" --output "$DIST/sheng-efi-linux-bridge-16gb.img" --report "$WORK/outer.json"
python3 "$TOOLS/export_build.py" --repo "$REPO" --work "$WORK" --dist "$DIST"
echo 'Fixed-artifact EFI bridge built and round-tripped. Linux entry/hardware remain unverified.'
