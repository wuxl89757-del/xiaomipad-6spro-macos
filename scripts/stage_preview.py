#!/usr/bin/env python3
"""Fail-closed staging of the sheng firmware-only picker profile.

Run only in a disposable pinned checkout. Library/security policy, CPU,
framebuffer and existing board regions are preserved. Add only four GCC
device pages, remove inherited components and add the explicit board profile.
SPDX-License-Identifier: BSD-2-Clause
"""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import re
import shutil
import subprocess
import tomllib

FIRMWARE_REVISION = 'f8cd5789f33614fabee0901fbb512b050efbaa58'
BOARD = 'Platforms/Xiaomi/shengPkg'
KEY = BOARD + '/Drivers/ShengKeyInputDxe'
PREVIEW = 'shengPkg/ShengPickerPreview/ShengPickerPreviewDxe.inf'
TOUCH_HEADER = 'generated/ShengTouchFirmware.h'
TOUCH_FIRMWARE_SHA256 = '750508bb4d75472d35ce5852ec8470d66afa6bf4a4274c136b3759034260ef59'
MEMORY_MAP = BOARD + '/Library/MemoryMapLib/MemoryMapLib.c'
MEMORY_LIMIT = 'Silicon/Silicium/SiliciumPkg/Include/Library/MemoryMapLib.h'
MEMORY_INIT = 'Silicon/Silicium/SiliciumPkg/Library/MemoryInitPeiLib/MemoryInitPei.c'
GCC_PAGES = (0x00100000, 0x00118000, 0x00123000, 0x00152000)
GCC_ROWS = ''.join(f'  {{"GCC touch {base:08x}", 0x{base:08X}, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO, NS_DEVICE}},\n'
                   for base in GCC_PAGES)
DSCS = [BOARD + '/sheng.dsc', 'Silicon/Qualcomm/KailuaPkg/KailuaPkg.dsc.inc',
        'Silicon/Qualcomm/QcomPkg/QcomPkg.dsc.inc',
        'Silicon/Silicium/SiliciumPkg/SiliciumPkg.dsc.inc']
SEC = 'SiliciumPkg/Sec/Sec.inf'
DXE = [
    'MdeModulePkg/Core/Dxe/DxeMain.inf',
    'MdeModulePkg/Universal/PCD/Dxe/Pcd.inf',
    'MdeModulePkg/Core/RuntimeDxe/RuntimeDxe.inf',
    'ArmPkg/Drivers/CpuDxe/CpuDxe.inf',
    'ArmPkg/Drivers/ArmGicDxe/ArmGicDxe.inf',
    'EmbeddedPkg/MetronomeDxe/MetronomeDxe.inf',
    'ArmPkg/Drivers/TimerDxe/TimerDxe.inf',
    'MdeModulePkg/Universal/DevicePathDxe/DevicePathDxe.inf',
    'SiliciumPkg/Drivers/SimpleFbDxe/SimpleFbDxe.inf',
    'shengPkg/Drivers/ShengKeyInputDxe/ShengKeyInputDxe.inf',
    PREVIEW,
]
FORBIDDEN = re.compile(
    r'\b(?:SetVariable|GetVariable|QueryVariableInfo|WriteBlocks|ReadBlocks|'
    r'OpenVolume|LoadImage|StartImage|ConnectController|UpdateCapsule|ResetSystem)\s*\('
    r'|\bgRT\s*->')


def checked_replace(text, old, new, label):
    if text.count(old) != 1:
        raise ValueError('unexpected staging anchor: ' + label)
    return text.replace(old, new)


def sections_without_components(text):
    """Remove complete Components sections, including their nested overrides."""
    result = []
    skip = False
    for line in text.splitlines(keepends=True):
        if line.lstrip().startswith('['):
            names = line.strip().lower()
            skip = names.startswith('[components')
        if not skip:
            result.append(line)
    return ''.join(result)


def component_paths(text):
    result = []
    active = False
    for line in text.splitlines():
        if line.lstrip().startswith('['):
            active = line.strip().lower().startswith('[components')
        if active:
            match = re.match(r'\s*([^#\s|{}]+\.inf)(?:\s*\{|\s*$)', line)
            if match:
                result.append(match[1])
    return result


def check_sources(directory):
    for path in directory.rglob('*'):
        if path.is_symlink():
            raise ValueError('forbidden symlink in active source: ' + str(path))
        if path.is_file() and path.suffix.lower() in ('.c', '.h', '.s', '.inf'):
            text = path.read_text(encoding='utf-8')
            # Strip comments so explicit safety documentation is not executable code.
            text = re.sub(r'/\*.*?\*/|//[^\n]*', '', text, flags=re.S)
            if FORBIDDEN.search(text):
                raise ValueError('forbidden API in active source: ' + str(path))


def memory_capacity(text, header, consumer, expected_count):
    """Reserve a zero ARM translation-table terminator and the dynamic-map guard."""
    capacity = re.search(r'^#define MAX_ARM_MEMORY_REGION_DESCRIPTOR_COUNT\s+(\d+)$', header, re.M)
    if capacity is None or int(capacity[1]) != 128:
        raise ValueError('unexpected memory descriptor capacity')
    body = text.split('gMemoryDescriptor[] = {\n', 1)[1].split('\n};', 1)[0]
    count = len(re.findall(r'^\s*\{"', body, re.M))
    if count != expected_count or count >= int(capacity[1]):
        raise ValueError('memory descriptor count leaves no checked terminator capacity')
    if consumer.count('MemoryTable[MAX_ARM_MEMORY_REGION_DESCRIPTOR_COUNT] = {0};') != 1:
        raise ValueError('ARM memory table zero terminator anchor differs')
    if text.count('if (*Count >= SHENG_RANGE_LIMIT - 1) { return FALSE; }') != 1:
        raise ValueError('dynamic memory map capacity guard differs')
    return {'static_descriptors': count, 'capacity': int(capacity[1]),
            'static_minimum_zero_slots': int(capacity[1]) - count,
            'dynamic_descriptor_limit': int(capacity[1]) - 1}


def add_gcc_pages(text, header, consumer):
    memory_capacity(text, header, consumer, 78)
    anchor = '  {"IPC_ROUTER_TOP", 0x00400000, 0x00100000, AddDev, MMAP_IO, UNCACHEABLE, MmIO, NS_DEVICE},\n'
    patched = checked_replace(text, anchor, GCC_ROWS + anchor, 'GCC device pages')
    memory_capacity(patched, header, consumer, 82)
    return patched


def audit_dma_sources(preview):
    """Verify canonical references and distinguish the compiled modified port."""
    origin = preview / 'touch/DMA_ORIGIN.toml'
    if not origin.is_file():
        return None
    metadata = tomllib.loads(origin.read_text(encoding='utf-8'))
    if metadata.get('geni_commit') != 'd73c35bae52f2404477c352239920ca5df8fba01' or metadata.get('target_commit') != '57c106525f340cb869d4f6f98501bc7a1fcbc054':
        raise ValueError('DMA canonical source pins differ')
    for path, expected_imports in ((preview / 'touch/ORIGIN.toml', 12), (origin, 4)):
        facts = tomllib.loads(path.read_text(encoding='utf-8'))
        if len(facts.get('file', [])) != expected_imports:
            raise ValueError('canonical touch/DMA import count differs')
        for entry in facts.get('file', []):
            source = preview / entry['path']
            if not source.resolve().is_relative_to(preview.resolve()) or hashlib.sha256(source.read_bytes()).hexdigest() != entry['sha256']:
                raise ValueError('canonical touch/DMA import hash differs: ' + entry['path'])
    inf = (preview / 'ShengPickerPreviewDxe.inf').read_text(encoding='utf-8')
    sources = inf.split('[Sources]', 1)[1].split('[', 1)[0]
    libs = inf.split('[LibraryClasses]', 1)[1].split('[', 1)[0]
    if 'touch/dma-source/GeniSpi.c' in sources or 'CacheMaintenanceLib' not in libs:
        raise ValueError('DMA profile must compile the modified port with CacheMaintenanceLib')
    compiled = {}
    for name in ('ShengTouchDma.c', 'ShengTouchDmaUefi.c'):
        if name not in sources or not (preview / name).is_file():
            raise ValueError('DMA compiled source is missing: ' + name)
        compiled[name] = hashlib.sha256((preview / name).read_bytes()).hexdigest()
    for name in ('ShengTouchDma.h', 'ShengTouchDmaUefi.h', 'ShengTouchResources.h'):
        if (preview / name).is_file():
            compiled[name] = hashlib.sha256((preview / name).read_bytes()).hexdigest()
    return {'geni_source_pin': metadata['geni_commit'], 'target_smmu_pin': metadata['target_commit'],
            'compiled_modified_source_sha256': compiled,
            'canonical_geni_source_is_reference_only': True,
            'cache_library': 'ArmPkg/Library/ArmCacheMaintenanceLib/ArmCacheMaintenanceLib.inf'}


def minimal_components():
    lines = ['\n[Components]\n', '  ' + SEC + ' {\n', '    <LibraryClasses>\n',
             '      NULL|MdeModulePkg/Library/LzmaCustomDecompressLib/LzmaCustomDecompressLib.inf\n', '  }\n']
    for path in DXE:
        if path == 'MdeModulePkg/Core/RuntimeDxe/RuntimeDxe.inf':
            lines += ['  ' + path + ' {\n', '    <LibraryClasses>\n',
                      '      DebugLib|MdePkg/Library/BaseDebugLibNull/BaseDebugLibNull.inf\n',
                      '      ReportStatusCodeLib|MdePkg/Library/BaseReportStatusCodeLibNull/BaseReportStatusCodeLibNull.inf\n', '  }\n']
        elif path == PREVIEW:
            lines += ['  ' + path + ' {\n', '    <BuildOptions>\n',
                      '      *_*_AARCH64_CC_FLAGS = -I$(WORKSPACE)/Platforms/Xiaomi/shengPkg/ShengPickerPreview/compat\n',
                      '  }\n']
        else:
            lines.append('  ' + path + '\n')
    return ''.join(lines)


def minimal_fdf():
    attributes = '''FvAlignment = 8
ERASE_POLARITY = 1
MEMORY_MAPPED = TRUE
STICKY_WRITE = TRUE
LOCK_CAP = TRUE
LOCK_STATUS = TRUE
WRITE_DISABLED_CAP = TRUE
WRITE_ENABLED_CAP = TRUE
WRITE_STATUS = TRUE
WRITE_LOCK_CAP = TRUE
WRITE_LOCK_STATUS = TRUE
READ_DISABLED_CAP = TRUE
READ_ENABLED_CAP = TRUE
READ_STATUS = TRUE
READ_LOCK_CAP = TRUE
READ_LOCK_STATUS = TRUE
'''
    infs = ''.join('  INF ' + item + '\n' for item in DXE)
    return '''# Isolated sheng picker preview. SPDX-License-Identifier: BSD-2-Clause
[FD.SILICIUM_UEFI]
BaseAddress = $(FD_BASE)|gArmTokenSpaceGuid.PcdFdBaseAddress
Size = $(FD_SIZE)|gArmTokenSpaceGuid.PcdFdSize
ErasePolarity = 1
BlockSize = 0x1000
NumBlocks = $(FD_BLOCKS)
0x00000000|$(FD_SIZE)
gArmTokenSpaceGuid.PcdFvBaseAddress|gArmTokenSpaceGuid.PcdFvSize
FV = FVMAIN_COMPACT

[FV.FvMain]
FvNameGuid = CD8D4C84-20AD-4073-8A28-3400FAE05941
BlockSize = 0x1000
NumBlocks = 0
''' + attributes + '\nAPRIORI DXE {\n' + infs + '}\n' + infs + '''
[FV.FVMAIN_COMPACT]
''' + attributes + '''
  INF SiliciumPkg/Sec/Sec.inf
  FILE FV_IMAGE = 9E21FD93-9C72-4c15-8C4B-E77F1DB2D792 {
    SECTION GUIDED EE4E5898-3914-4259-9D6E-DC7BD79403CF PROCESSING_REQUIRED = TRUE {
      SECTION FV_IMAGE = FVMAIN
    }
  }
!include SiliciumPkg/Common.fdf.inc
'''


def audit(root):
    components = []
    for name in DSCS:
        components.extend(component_paths((root / name).read_text(encoding='utf-8')))
    if components != [SEC, *DXE]:
        raise ValueError('unexpected active component list: ' + repr(components))
    fdf = (root / BOARD / 'sheng.fdf').read_text(encoding='utf-8')
    paths = re.findall(r'^\s*INF\s+(\S+)', fdf, flags=re.M)
    if paths != [*DXE, *DXE, SEC]:
        raise ValueError('unexpected FDF component list')
    if re.findall(r'^\s*!include\s+(\S+)', fdf, flags=re.M) != ['SiliciumPkg/Common.fdf.inc']:
        raise ValueError('unexpected FDF include')
    for name in (KEY, BOARD + '/ShengPickerPreview'):
        check_sources(root / name)
    preview = root / BOARD / 'ShengPickerPreview'
    if TOUCH_HEADER in (preview / 'ShengPickerPreviewDxe.inf').read_text(encoding='utf-8'):
        if not (preview / TOUCH_HEADER).is_file():
            raise ValueError('touch generated header missing from staged sources')
    memory = (root / MEMORY_MAP).read_text(encoding='utf-8')
    # Reversing exactly the four staged rows must recover the pinned original;
    # this catches changed qualifiers, extra MMIO regions and all source drift.
    if memory.count(GCC_ROWS) != 1:
        raise ValueError('staged GCC mapping rows differ')
    original = memory.replace(GCC_ROWS, '', 1)
    if hashlib.sha256(original.encode()).hexdigest() != '9bcab54a47cb95b964c59e0920853c2545de13fc1c8deedd5a0fb19355aee1fd':
        raise ValueError('staged memory map differs beyond the four GCC pages')
    memory_report = memory_capacity(memory, (root / MEMORY_LIMIT).read_text(encoding='utf-8'),
                                    (root / MEMORY_INIT).read_text(encoding='utf-8'), 82)
    memory_report['gcc_ns_device_pages'] = [hex(base) for base in GCC_PAGES]
    cache = (root / DSCS[-1]).read_text(encoding='utf-8')
    if cache.count('CacheMaintenanceLib|ArmPkg/Library/ArmCacheMaintenanceLib/ArmCacheMaintenanceLib.inf') != 1:
        raise ValueError('CacheMaintenanceLib mapping differs from the pinned ARM ABI')
    report = {'dxe_modules': DXE, 'sec_module': SEC, 'storage_modules': [], 'memory_map': memory_report,
            'variable_modules': [], 'os_launch': False, 'ram_gb': 16,
            'vendor_hw': 0, 'boot_guard': 0}
    dma = audit_dma_sources(preview)
    if dma is not None:
        report['touch_dma'] = dma
    return report


def verified_touch_header(preview, touch_header, touch_firmware):
    """Recreate the pinned firmware header before mutating any upstream file."""
    uses_touch = TOUCH_HEADER in (preview / 'ShengPickerPreviewDxe.inf').read_text(encoding='utf-8')
    if (preview / TOUCH_HEADER).exists():
        raise ValueError('touch generated header must remain outside public source')
    if not uses_touch and touch_header is None and touch_firmware is None:
        return None
    if not uses_touch or touch_header is None or touch_firmware is None:
        raise ValueError('touch generated header and firmware inputs are required together')
    touch_header, touch_firmware = Path(touch_header), Path(touch_firmware)
    data = touch_firmware.read_bytes()
    if len(data) != 245760 or hashlib.sha256(data).hexdigest() != TOUCH_FIRMWARE_SHA256:
        raise ValueError('touch firmware size or SHA256 differs from the pinned device input')
    generator_path = preview / 'tools/generate_touch_firmware.py'
    spec = importlib.util.spec_from_file_location('sheng_touch_staging_generator', generator_path)
    generator = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(generator)
    canonical = generator.render(generator.verify_firmware(touch_firmware)).encode('ascii')
    if touch_header.read_bytes() != canonical:
        raise ValueError('touch generated header does not match pinned firmware and generator')
    return canonical


def stage(root, preview, anchor_file, touch_header=None, touch_firmware=None):
    root, preview = Path(root), Path(preview)
    anchors = json.loads(Path(anchor_file).read_text(encoding='utf-8'))
    for name, digest in anchors.items():
        path = root / name
        if not path.is_file() or hashlib.sha256(path.read_text(encoding='utf-8').encode()).hexdigest() != digest:
            raise ValueError('upstream anchor differs: ' + name)
    if not (preview / 'ShengPickerPreviewDxe.inf').is_file():
        raise ValueError('preview INF missing')
    check_sources(preview)
    audit_dma_sources(preview)
    touch_bytes = verified_touch_header(preview, touch_header, touch_firmware)
    target = root / BOARD / 'ShengPickerPreview'
    if target.exists():
        raise ValueError('preview target already exists; use a fresh checkout')
    edits = {}
    edits[MEMORY_MAP] = add_gcc_pages((root / MEMORY_MAP).read_text(encoding='utf-8'),
                                     (root / MEMORY_LIMIT).read_text(encoding='utf-8'),
                                     (root / MEMORY_INIT).read_text(encoding='utf-8'))
    for name in DSCS:
        text = (root / name).read_text(encoding='utf-8')
        stripped = sections_without_components(text)
        if name == DSCS[0]:
            # Unused application-library mapping otherwise requires the full core
            # package path during DSC resolution. This profile has no application.
            stripped = checked_replace(stripped, '  UniXNULib|UniXNUPkg/Library/UniXNULib/UniXNULib.inf\n', '', 'unused UniXNULib')
            # Minimal runtime modules no longer consume these DEC packages, but
            # inherited SecureBoot-Keys and graphics PCD settings still do. Mu's
            # DSC [Packages] makes declarations visible without adding a driver
            # or changing any setting, library mapping or preview source.
            stripped += ('\n[Packages]\n'
                         '  MsCorePkg/MsCorePkg.dec\n'
                         '  MsGraphicsPkg/MsGraphicsPkg.dec\n')
        edits[name] = stripped + (minimal_components() if name == DSCS[0] else '')
    source = (root / KEY / 'ShengKeyInputDxe.c').read_text(encoding='utf-8')
    begin = source.index('// The console stack only splits')
    end = source.index('EFI_STATUS\nEFIAPI\nShengKeyInputDxeEntry', begin)
    source = source[:begin] + source[end:]
    begin = source.index('  if (!EFI_ERROR (Status)) {\n    EFI_STATUS  Listed = AddToConIn ();')
    end = source.index('\n  return Status;', begin)
    source = source[:begin] + source[end:]
    for name in ['BaseLib', 'BaseMemoryLib', 'MemoryAllocationLib', 'UefiRuntimeServicesTableLib', 'UefiLib']:
        source = checked_replace(source, '#include <Library/' + name + '.h>\n', '', name)
    source = checked_replace(source, '#include <Guid/GlobalVariable.h>\n', '', 'global variable header')
    source = checked_replace(source, 'EFI_TIMER_PERIOD_MILLISECONDS (POLL_MS)', '((UINT64)POLL_MS * 10000)', 'timer interval')
    edits[KEY + '/ShengKeyInputDxe.c'] = source
    inf = (root / KEY / 'ShengKeyInputDxe.inf').read_text(encoding='utf-8')
    for name in ['BaseLib', 'DevicePathLib', 'BaseMemoryLib', 'MemoryAllocationLib', 'UefiRuntimeServicesTableLib', 'UefiLib']:
        inf = checked_replace(inf, '  ' + name + '\n', '', 'key library ' + name)
    inf = checked_replace(inf, '  gEfiGlobalVariableGuid                        ## PRODUCES\n', '', 'key global GUID')
    inf = checked_replace(inf, 'gEfiTimerArchProtocolGuid AND gEfiVariableArchProtocolGuid AND gEfiVariableWriteArchProtocolGuid', 'gEfiTimerArchProtocolGuid', 'key depex')
    edits[KEY + '/ShengKeyInputDxe.inf'] = inf
    edits[BOARD + '/sheng.fdf'] = minimal_fdf()
    for name, text in edits.items():
        (root / name).write_text(text, encoding='utf-8', newline='\n')
    shutil.copytree(preview, target, ignore=shutil.ignore_patterns('__pycache__', '*.pyc'))
    if touch_bytes is not None:
        (target / TOUCH_HEADER).parent.mkdir(parents=True, exist_ok=True)
        (target / TOUCH_HEADER).write_bytes(touch_bytes)
    report = audit(root)
    if touch_bytes is not None:
        report['touch_firmware'] = {'bytes': 245760, 'sha256': TOUCH_FIRMWARE_SHA256,
                                    'header_sha256': hashlib.sha256(touch_bytes).hexdigest(),
                                    'generated_in_disposable_checkout': True}
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--uefi', required=True, type=Path)
    parser.add_argument('--preview', required=True, type=Path)
    parser.add_argument('--anchors', type=Path, default=Path(__file__).resolve().parents[1] / 'upstream-anchors.json')
    parser.add_argument('--report', required=True, type=Path)
    parser.add_argument('--touch-header', type=Path)
    parser.add_argument('--touch-firmware', type=Path)
    args = parser.parse_args()
    revision = subprocess.check_output(['git', '-C', str(args.uefi), 'rev-parse', 'HEAD'], text=True).strip()
    if revision != FIRMWARE_REVISION:
        raise SystemExit('unexpected firmware revision: ' + revision)
    report = stage(args.uefi, args.preview, args.anchors, args.touch_header, args.touch_firmware)
    report['firmware_revision'] = revision
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print('staged and audited', len(DXE), 'DXE modules; preview dispatches last')


if __name__ == '__main__':
    main()
