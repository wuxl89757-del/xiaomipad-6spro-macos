#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Build the source-kernel sheng RAM installer; never executes a released target image.

Native Ubuntu 24.04 arm64: python3 installer-diag/build.py --work work/diag --out dist/installer-diag
The released v0 image, kernel config and DTB are cross-checked against the matching .deb.
The new UFS-disabled kernel embeds the installer and uses Android boot v4 for Fastboot.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import gzip
import hashlib
import io
import json
import os
from pathlib import Path
import platform
import re
import shutil
import stat
import struct
import subprocess
import tarfile
import time
import urllib.request
import zipfile
import zlib

HERE = Path(__file__).resolve().parent
LOCK = json.loads((HERE / 'source-lock.json').read_text())
FONT_NOTICES = {
    'Montserrat-OFL.txt': '41f82bb4d24b304f30f7136bc47abdd083782e4265c984160f5649d1e78ea49c',
    'FontAwesome5-LICENSE.txt': 'de784a808496d49f5f80dd9d1d6e9a51cff712cfbc339e7c25155631ae3cdb5d',
}
PAGE = 4096
V4_HEADER_SIZE = 1584
CMDLINE = 'rdinit=/init ro console=tty0 loglevel=4 udmabuf.size_limit_mb=256'


def sha(data):
    return hashlib.sha256(data).hexdigest()


def download(url, expected, destination):
    destination.parent.mkdir(parents=True, exist_ok=True)
    if not destination.exists() or sha(destination.read_bytes()) != expected:
        temporary = destination.with_suffix(destination.suffix + '.part')
        for attempt in range(4):
            try:
                with urllib.request.urlopen(url, timeout=120) as reply, temporary.open('wb') as out:
                    shutil.copyfileobj(reply, out)
                if sha(temporary.read_bytes()) != expected:
                    raise ValueError('input hash mismatch: ' + destination.name)
                temporary.replace(destination)
                break
            except Exception as exc:
                if attempt == 3:
                    raise RuntimeError('failed pinned input download: ' + destination.name) from exc
                time.sleep(2 * (attempt + 1))
    return destination


def command(args, cwd=None, env=None):
    print('+', ' '.join(str(x) for x in args), flush=True)
    subprocess.run([str(x) for x in args], cwd=cwd, env=env, check=True)


def ar_members(data):
    if data[:8] != b'!<arch>\n':
        raise ValueError('not a Debian ar archive')
    offset = 8
    result = {}
    while offset < len(data):
        header = data[offset:offset + 60]
        if len(header) != 60 or header[-2:] != b'`\n':
            raise ValueError('invalid ar member')
        name, size = header[:16].decode().strip().rstrip('/'), int(header[48:58])
        body = data[offset + 60:offset + 60 + size]
        if len(body) != size or name in result:
            raise ValueError('truncated or duplicate ar member')
        result[name] = body
        offset += 60 + size + size % 2
    return result


def deb_tar(path):
    members = ar_members(path.read_bytes())
    data = next(body for name, body in members.items() if name.startswith('data.tar.'))
    # Pinned packages use xz/zstd; Python's tarfile handles gzip/xz. zstd is build-host only.
    if data[:4] == b'\x28\xb5\x2f\xfd':
        data = subprocess.run(['zstd', '-d', '-c'], input=data, capture_output=True, check=True).stdout
    return tarfile.open(fileobj=io.BytesIO(data), mode='r:*')


def read_member(archive, name):
    return archive.extractfile('./' + name).read()


def parse_boot(data):
    if data[:8] != b'ANDROID!' or len(data) < PAGE:
        raise ValueError('not an Android boot image')
    fields = struct.unpack_from('<10I', data, 8)
    ks, ka, rs, ra, ss, sa, tags, page, version, osv = fields
    if page != PAGE or version != 0 or ss or sa or osv:
        raise ValueError('unexpected v0 transport fields')
    if any(data[48:64]) or any(data[608:1632]):
        raise ValueError('unexpected name/extra cmdline')
    kernel = data[page:page + ks]
    ro = page + ((ks + page - 1) // page) * page
    ramdisk = data[ro:ro + rs]
    if len(kernel) != ks or len(ramdisk) != rs:
        raise ValueError('truncated payload')
    if len(data) != ro + ((rs + page - 1) // page) * page:
        raise ValueError('unexpected trailer or boot image length')
    return dict(kernel=kernel, ramdisk=ramdisk, kernel_addr=ka, ramdisk_addr=ra,
                tags_addr=tags, page=page, header_version=version,
                cmdline=data[64:576].split(b'\0', 1)[0], os_version=osv)


def split_kernel(payload):
    inflater = zlib.decompressobj(31)
    image = inflater.decompress(payload)
    dtb = inflater.unused_data
    if not inflater.eof or image[56:60] != b'ARMd':
        raise ValueError('missing arm64 Image header/gzip EOF')
    if dtb[:4] != b'\xd0\x0d\xfe\xed' or int.from_bytes(dtb[4:8], 'big') != len(dtb):
        raise ValueError('expected one complete appended DTB')
    if b'xiaomi,sheng\0' not in dtb:
        raise ValueError('DTB lacks target compatible')
    return image, dtb


def kernel_image_sizes(image):
    # Exact source Documentation/arch/arm64/booting.rst: effective image_size
    # is the little-endian u64 at offset 16 and includes memory beyond the file.
    if len(image) < 64 or image[56:60] != b'ARMd':
        raise ValueError('missing arm64 Image header')
    memory_bytes = struct.unpack_from('<Q', image, 16)[0]
    if memory_bytes < len(image):
        raise ValueError('arm64 effective Image size is absent or smaller than file')
    return {'kernel_image_file_bytes': len(image), 'kernel_image_memory_bytes': memory_bytes}


def pack_boot(kernel):
    """Use the same v4 envelope as the proven sheng Fastboot builds."""
    header = bytearray(PAGE)
    header[:8] = b'ANDROID!'
    struct.pack_into('<4I', header, 8, len(kernel), 0, 0, V4_HEADER_SIZE)
    struct.pack_into('<I', header, 40, 4)
    return bytes(header) + kernel + bytes(-len(kernel) % PAGE)


def verify_boot(data, kernel):
    if not PAGE <= len(data) < LOCK['max_image_bytes'] or data[:8] != b'ANDROID!':
        raise ValueError('bad Android boot image size or magic')
    size, ramdisk, os_version, header_size = struct.unpack_from('<4I', data, 8)
    version = struct.unpack_from('<I', data, 40)[0]
    if (size, ramdisk, os_version, header_size, version) != (len(kernel), 0, 0, V4_HEADER_SIZE, 4):
        raise ValueError('unexpected Android v4 header')
    if any(data[24:40]) or any(data[44:PAGE]):
        raise ValueError('unexpected header fields or padding')
    if len(data) != PAGE + size + (-size % PAGE) or any(data[PAGE + size:]):
        raise ValueError('unexpected payload length or padding')
    if data[PAGE:PAGE + size] != kernel:
        raise ValueError('boot packing round trip failed')
    return {'header_version': version, 'header_size': header_size, 'page': PAGE,
            'external_ramdisk_bytes': ramdisk, 'kernel_bytes': size}


def module_closure(dep_text, roots):
    dependencies, names = {}, {}
    for line in dep_text.splitlines():
        path, colon, deps = line.partition(':')
        if not colon:
            raise ValueError('invalid modules.dep')
        dependencies[path] = deps.split()
        name = Path(path).name.removesuffix('.zst').removesuffix('.ko').replace('-', '_')
        if name in names:
            raise ValueError('duplicate module name')
        names[name] = path
    seen = set()
    def add(path):
        if path in seen:
            return
        if path not in dependencies:
            raise ValueError('missing module dependency: ' + path)
        seen.add(path)
        for dependency in dependencies[path]:
            add(dependency)
    for name in roots:
        add(names[name.replace('-', '_')])
    return sorted(seen)


def newc(root):
    """Reproducible newc archive; no host device nodes or privileged source metadata."""
    archive = bytearray()
    def record(name, mode, data, ino):
        nb = name.encode() + b'\0'
        fields = [ino, mode, 0, 0, 1, 0, len(data), 0, 0, 0, 0, len(nb), 0]
        header = b'070701' + b''.join(('%08x' % n).encode() for n in fields)
        archive.extend(header + nb + bytes(-(len(header) + len(nb)) % 4))
        archive.extend(data + bytes(-len(data) % 4))
    for ino, path in enumerate(sorted(root.rglob('*')), 1):
        mode = path.lstat().st_mode
        if not (stat.S_ISREG(mode) or stat.S_ISDIR(mode) or stat.S_ISLNK(mode)):
            raise ValueError('unexpected special file')
        data = os.readlink(path).encode() if path.is_symlink() else path.read_bytes() if path.is_file() else b''
        mode = stat.S_IFMT(mode) | (0o755 if path.is_dir() or mode & 0o111 else 0o644)
        if path.is_symlink():
            mode = stat.S_IFLNK | 0o777
        record(path.relative_to(root).as_posix(), mode, data, ino)
    record('TRAILER!!!', 0, b'', 0)
    return bytes(archive)


def fetch_inputs(cache):
    kernel = LOCK['kernel']
    release = kernel['repo'] + '/releases/download/' + kernel['tag'] + '/'
    jobs = [(release + 'boot_sheng_singleboot.img', kernel['boot_sha256'], cache / 'boot_sheng_singleboot.img'),
            (release + 'linux-xiaomi-sheng.deb', kernel['deb_sha256'], cache / 'linux-xiaomi-sheng.deb'),
            (release + 'sm8550.config', kernel['config_sha256'], cache / 'sm8550.config'),
            ('https://codeload.github.com/ianchb/sm8550-mainline/tar.gz/' + kernel['commit'],
             kernel['source_archive_sha256'], cache / 'kernel-source.tar.gz'),
            (LOCK['busybox']['url'], LOCK['busybox']['sha256'], cache / 'busybox.tar.bz2')]
    jobs += [(p['url'], p['sha256'], cache / p['filename']) for p in LOCK['packages'] + LOCK['ui_inputs']]
    with ThreadPoolExecutor(3) as executor:
        list(executor.map(lambda item: download(*item), jobs))
    fw = LOCK['firmware']
    fw_checkout = cache / 'firmware-source'
    if not fw_checkout.exists():
        command(['git', 'clone', '--no-checkout', '--depth=1', fw['repo'], fw_checkout])
    command(['git', '-C', fw_checkout, 'fetch', '--depth=1', 'origin', fw['commit']])
    for name, metadata in fw['files'].items():
        body = subprocess.check_output(['git', '-C', fw_checkout, 'show', fw['commit'] + ':' + name])
        if len(body) != metadata['size'] or sha(body) != metadata['sha256']:
            raise ValueError('firmware blob hash/size mismatch: ' + name)
        target = cache / 'firmware' / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(body)
    # kernel.org's HTTP plain endpoint can reject automated downloads. Git transport
    # is the upstream's supported public interface; every selected blob is hash checked.
    regdb = LOCK['regdb']
    checkout = cache / 'regdb-source'
    if not checkout.exists():
        command(['git', 'clone', '--no-checkout', '--filter=blob:none', regdb['repo'], checkout])
    command(['git', '-C', checkout, 'fetch', '--depth=1', 'origin', regdb['commit']])
    (cache / 'regdb').mkdir(exist_ok=True)
    for name, expected in regdb['files'].items():
        body = subprocess.check_output(['git', '-C', checkout, 'show', regdb['commit'] + ':' + name])
        if sha(body) != expected:
            raise ValueError('regdb blob hash mismatch')
        (cache / 'regdb' / name).write_bytes(body)


def verify_reference(cache):
    kernel = LOCK['kernel']
    ref = parse_boot((cache / 'boot_sheng_singleboot.img').read_bytes())
    if ref['ramdisk'] or ref['ramdisk_addr'] != 0:
        raise ValueError('unexpected reference ramdisk')
    archive = deb_tar(cache / 'linux-xiaomi-sheng.deb')
    payload = read_member(archive, 'boot/Image.gz-dtb_sheng')
    if payload != ref['kernel'] or sha(payload) != kernel['kernel_payload_sha256']:
        raise ValueError('release boot and .deb kernel differ')
    image, dtb = split_kernel(payload)
    config = read_member(archive, 'boot/config-' + kernel['release'])
    if sha(config) != kernel['config_sha256'] or config != (cache / 'sm8550.config').read_bytes():
        raise ValueError('release configs differ')
    if read_member(archive, 'boot/sm8550-xiaomi-sheng.dtb') != dtb or sha(dtb) != kernel['dtb_sha256']:
        raise ValueError('release DTBs differ')
    if (b'Linux version ' + kernel['release'].encode()) not in image:
        raise ValueError('kernel release mismatch')
    required = ['BLK_DEV_INITRD=y', 'DRM_MSM_KMS_FBDEV=y', 'DRM_PANEL_NOVATEK_NT36532E=y',
                'BACKLIGHT_KTZ8866=y', 'TOUCHSCREEN_NT36532E_SPI=m', 'SPI_QCOM_GENI=m',
                'ATH12K=m', 'QRTR_SMD=m', 'USB_CONFIGFS_ACM=y', 'UCSI_PMIC_GLINK=y']
    if any(('CONFIG_' + item + '\n').encode() not in config for item in required):
        raise ValueError('missing required reference kernel capability')
    dep = read_member(archive, 'lib/modules/' + kernel['release'] + '/modules.dep').decode()
    closure = module_closure(dep, LOCK['module_roots'])
    if closure != LOCK['reference_module_closure']:
        raise ValueError('reference module dependency closure changed')
    return closure


def unpack_source(archive_path, destination):
    if destination.exists():
        raise ValueError('use a fresh work directory; source worktree already exists')
    destination.parent.mkdir(parents=True, exist_ok=True)
    with tarfile.open(archive_path) as archive:
        prefix = archive.getmembers()[0].name.split('/')[0]
        archive.extractall(destination.parent, filter='data')
    (destination.parent / prefix).rename(destination)


def make_busybox(cache, work, root):
    source = work / 'busybox'
    unpack_source(cache / 'busybox.tar.bz2', source)
    command(['make', 'allnoconfig'], source)
    # Build a new minimal binary: there is no shell, dd, mount, fsck, mkfs, swap,
    # reboot, flash, partitioner or disk-writing applet hiding behind a multicall binary.
    yes = {'BUSYBOX', 'SH_IS_NONE', 'BASH_IS_NONE', 'STATIC', 'LONG_OPTS', 'FEATURE_DEVPTS', 'FEATURE_PIDFILE', 'IP', 'IPADDR', 'IPLINK',
           'IPROUTE', 'FEATURE_IP_ADDRESS', 'FEATURE_IP_LINK', 'FEATURE_IP_ROUTE',
           'MODPROBE', 'FEATURE_MODUTILS_ALIAS', 'FEATURE_MODUTILS_SYMBOLS', 'UDHCPC',
           'FEATURE_UDHCPC_ARPING', 'FEATURE_UDHCP_RFC3397', 'FEATURE_UDHCP_8021Q',
           'FEATURE_UDHCP_PORT', 'FEATURE_UDHCPC_SANITIZEOPT', 'FEATURE_SUID', 'FEATURE_PREFER_APPLETS'}
    config = (source / '.config').read_text()
    for symbol in yes:
        config, count = re.subn(r'^(?:# )?CONFIG_' + symbol + r'(?:=.*| is not set)$', 'CONFIG_' + symbol + '=y', config, flags=re.M)
        if not count:
            config += '\nCONFIG_' + symbol + '=y\n'
    # CONFIG_BUSYBOX is the help/--list dispatcher, not an extra operational
    # applet. Its newly visible default-y command surfaces remain explicitly off.
    # shell/Config.src choices default sh to ash and select hidden SHELL_ASH
    # independently of CONFIG_ASH. Select the NONE choices and remove every
    # alias/named/hidden implementation, not merely the visible ash/hush applets.
    no = {'FEATURE_INSTALLER', 'FEATURE_SHOW_SCRIPT', 'SH_IS_ASH', 'SH_IS_HUSH',
          'BASH_IS_ASH', 'BASH_IS_HUSH', 'ASH', 'HUSH', 'SHELL_ASH', 'SHELL_HUSH',
          'FEATURE_SH_STANDALONE', 'FEATURE_SH_NOFORK', 'FEATURE_SH_EMBEDDED_SCRIPTS'}
    for symbol in no:
        pattern = r'^(?:# )?CONFIG_' + symbol + r'(?:=.*| is not set)$'
        config, count = re.subn(pattern, '# CONFIG_' + symbol + ' is not set', config, flags=re.M)
        if not count:
            config += '\n# CONFIG_' + symbol + ' is not set\n'
    (source / '.config').write_text(config)
    subprocess.run(['make', 'oldconfig'], cwd=source, input='\n' * 10000, text=True, check=True)
    final_config = (source / '.config').read_text()
    required = {'BUSYBOX', 'SH_IS_NONE', 'BASH_IS_NONE'}
    if (any('CONFIG_' + symbol + '=y\n' not in final_config for symbol in required) or
            any('CONFIG_' + symbol + '=y\n' in final_config for symbol in no)):
        raise ValueError('BusyBox list dispatcher/no-shell choices missing or forbidden command surface enabled')
    command(['make', '-j4', 'busybox'], source)
    binary = source / 'busybox'
    applets = subprocess.check_output([binary, '--list'], text=True).split()
    if set(applets) != {'ip', 'ipaddr', 'iplink', 'iproute', 'modprobe', 'udhcpc'}:
        raise ValueError('unexpected BusyBox applets: ' + repr(applets))
    shutil.copy2(binary, root / 'bin/busybox')
    for name in applets:
        (root / 'bin' / name).symlink_to('busybox')
    shutil.copy2(source / 'LICENSE', root / 'usr/share/licenses/BusyBox-LICENSE')
    return applets


def stage_packages(cache, root):
    for pin in LOCK['packages']:
        archive = deb_tar(cache / pin['filename'])
        for member in archive.getmembers():
            name = member.name.removeprefix('./')
            # Only needed libraries, Python, supplicant, CAs, and copyright notices.
            allow = (name.startswith(('lib/', 'usr/lib/')) or name == 'usr/bin/python3.12' or
                     name in ('sbin/wpa_supplicant', 'usr/sbin/wpa_supplicant') or
                     name.startswith('usr/share/ca-certificates/') or name.endswith('/copyright'))
            if not allow or member.isdir():
                continue
            if '..' in Path(name).parts or name.startswith('/'):
                raise ValueError('unsafe package member')
            path = root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            if path.exists() or path.is_symlink():
                if path.is_dir():
                    continue
                path.unlink()
            if member.issym():
                # Absolute package links are converted to relative root-local links.
                target = member.linkname
                if target.startswith('/'):
                    target = os.path.relpath(root / target.lstrip('/'), path.parent)
                path.symlink_to(target)
            elif member.isfile():
                path.write_bytes(archive.extractfile(member).read())
                path.chmod(0o755 if member.mode & 0o111 else 0o644)
    # Noble's merged-/usr packages put the actual loader under /usr/lib, while
    # target ELF PT_INTERP is /lib/ld-linux-aarch64.so.1. /lib also owns our
    # firmware/modules, so retain it as a directory and add explicit loader links.
    (root / 'lib').mkdir(exist_ok=True)
    for name, target in [('aarch64-linux-gnu', '../usr/lib/aarch64-linux-gnu'),
                         ('ld-linux-aarch64.so.1', 'aarch64-linux-gnu/ld-linux-aarch64.so.1')]:
        path = root / 'lib' / name
        if not path.exists() and not path.is_symlink():
            path.symlink_to(target)
    # Target packages place the supplicant under /sbin on some Ubuntu layouts.
    if (root / 'sbin/wpa_supplicant').exists():
        (root / 'usr/sbin').mkdir(parents=True, exist_ok=True)
        (root / 'sbin/wpa_supplicant').replace(root / 'usr/sbin/wpa_supplicant')
    crt = root / 'etc/ssl/certs/ca-certificates.crt'
    crt.parent.mkdir(parents=True)
    crt.write_bytes(b'\n'.join(p.read_bytes() for p in sorted((root / 'usr/share/ca-certificates').rglob('*.crt'))))
    for path in sorted((root / 'usr/lib').rglob('*'), reverse=True):
        if path.is_dir() and path.name in ('test', 'tests', '__pycache__', 'ensurepip', 'idlelib', 'tkinter', 'turtledemo'):
            shutil.rmtree(path)
    for path in root.rglob('*.pyc'):
        path.unlink()


def build_ui(cache, work, root):
    source = work / 'ui-src'
    source.mkdir()
    pin = LOCK['ui_inputs'][0]
    with zipfile.ZipFile(cache / pin['filename']) as archive:
        for name in archive.namelist():
            if '..' in Path(name).parts or name.startswith('/'):
                raise ValueError('unsafe LVGL archive')
        archive.extractall(source)
    lvgl = next(source.glob('lvgl-*'))
    cjson = source / 'cjson'
    cjson.mkdir()
    for name in ('cJSON.c', 'cJSON.h'):
        shutil.copyfile(cache / name, cjson / name)
    sources = sorted((lvgl / 'src').rglob('*.c')) + [cjson / 'cJSON.c', HERE / 'ui/main.c', HERE / 'ui/ui.c']
    obj = work / 'ui-obj'
    obj.mkdir()
    flags = ['-std=gnu11', '-O2', '-ffunction-sections', '-fdata-sections', '-DLV_CONF_INCLUDE_SIMPLE',
             '-DERHAI_UI_DEVICE', '-I' + str(HERE / 'ui'), '-I' + str(lvgl), '-I' + str(cjson)]
    def compile_one(item):
        index, path = item
        target = obj / ('%04d.o' % index)
        subprocess.run(['cc', *flags, '-c', path, '-o', target], check=True)
        return target
    with ThreadPoolExecutor(4) as executor:
        objects = list(executor.map(compile_one, enumerate(sources)))
    command(['cc', '-static', '-Wl,--gc-sections', *objects, '-lm', '-lpthread', '-o', root / 'usr/bin/sheng-diag-ui'])
    share = root / 'usr/share/sheng-diag'
    share.mkdir()
    shutil.copyfile(cache / 'NotoSansCJKsc-Regular.otf', share / 'NotoSansCJKsc-Regular.otf')
    licenses = root / 'usr/share/licenses'
    for src, name in [(lvgl / 'LICENCE.txt', 'LVGL-LICENSE'), (cache / 'cJSON-LICENSE', 'cJSON-LICENSE'),
                      (cache / 'NotoSansCJK-LICENSE', 'NotoSansCJK-LICENSE'), (HERE / 'DONOR-LICENSE', 'DONOR-LICENSE')]:
        shutil.copyfile(src, licenses / name)
    # The lite LVGL archive omits these notices for its generated bundled fonts.
    # Retain the exact upstream files from the same pinned LVGL commit.
    for name, expected in FONT_NOTICES.items():
        body = (HERE / 'LICENSES' / name).read_bytes()
        if sha(body) != expected:
            raise ValueError('font notice hash mismatch: ' + name)
        (licenses / name).write_bytes(body)
    return share


def verify_userspace(root, helpers=False):
    # Native ARM CI executes only the user space we built/staged, never a released ramdisk.
    command([root / 'usr/bin/python3.12', '-c', 'import ctypes,socket,ssl,json,threading; print("python-runtime-ok")'],
            env={**os.environ, 'LD_LIBRARY_PATH': str(root / 'lib/aarch64-linux-gnu') + ':' + str(root / 'usr/lib/aarch64-linux-gnu'),
                 'PYTHONHOME': str(root / 'usr'), 'PYTHONDONTWRITEBYTECODE': '1'})
    if helpers:
        smoke = ('import sys; sys.path.insert(0, ' + repr(str(root / 'opt/sheng-diag')) + '); '
                 'import diag, probe, proxy_config; '
                 'assert proxy_config.normalize_proxy("") == ""; '
                 'assert proxy_config.normalize_proxy("proxy.example:80") == "http://proxy.example:80"; '
                 'print("diagnostic-helpers-import-ok")')
        command([root / 'usr/bin/python3.12', '-c', smoke],
                env={**os.environ, 'LD_LIBRARY_PATH': str(root / 'lib/aarch64-linux-gnu') + ':' + str(root / 'usr/lib/aarch64-linux-gnu'),
                     'PYTHONHOME': str(root / 'usr'), 'PYTHONDONTWRITEBYTECODE': '1'})
    # Ensure every target ELF's loader and DT_NEEDED entries are in the initramfs.
    for path in root.rglob('*'):
        if not path.is_file() or path.is_symlink() or path.suffix == '.ko':
            continue
        with path.open('rb') as f:
            magic = f.read(4)
        if magic != b'\x7fELF':
            continue
        result = subprocess.check_output(['readelf', '-ldW', path], text=True)
        for interp in re.findall(r'program interpreter: (\S+)\]', result):
            if not (root / interp.lstrip('/')).exists():
                raise ValueError('missing ELF loader: ' + interp)
        for needed in re.findall(r'\(NEEDED\)\s+Shared library: \[([^]]+)\]', result):
            directories = [root / d for d in ('lib/aarch64-linux-gnu', 'usr/lib/aarch64-linux-gnu')]
            # glibc gconv modules use DT_RUNPATH=$ORIGIN for their sibling
            # libGB/libJIS/etc. Honor only paths resolving inside the staged root.
            for runpath in re.findall(r'\((?:RPATH|RUNPATH)\).*?\[([^]]+)\]', result):
                for directory in runpath.split(':'):
                    if '$ORIGIN' in directory or '${ORIGIN}' in directory:
                        resolved = Path(directory.replace('${ORIGIN}', str(path.parent)).replace('$ORIGIN', str(path.parent))).resolve()
                    else:
                        resolved = (root / directory.lstrip('/')).resolve()
                    if not resolved.is_relative_to(root.resolve()):
                        raise ValueError('ELF runtime search path escapes staged root')
                    directories.append(resolved)
            if not any((directory / needed).exists() for directory in directories):
                raise ValueError('missing target shared library: ' + needed)


def verify_ui(root, out):
    # Headless input/render/protocol exercise of the actual native ARM UI.
    probe = subprocess.run([root / 'usr/bin/sheng-diag-ui', '--headless', '--lang', 'zh', '--font',
                            root / 'usr/share/sheng-diag/NotoSansCJKsc-Regular.otf'],
                           input='{"status":{"memory_kib":15000000,"cpus_online":8}}\n{"tap":"刷新状态 / Status"}\n',
                           text=True, capture_output=True, timeout=30, check=True)
    if '"op":"status"' not in probe.stdout:
        raise ValueError('headless UI failed to emit diagnostic status action')
    ui_log = probe.stdout
    # A new GUI process must advance from the transform persisted by the previous
    # one. This catches a static index that incorrectly resets to swap each restart.
    transforms = ['', 'swap', 'swap flipx', 'swap flipy', 'flipx', 'flipy', 'flipx flipy', 'swap flipx flipy']
    for index, current in enumerate(transforms):
        result = subprocess.run([root / 'usr/bin/sheng-diag-ui', '--headless', '--lang', 'zh', '--font',
                                 root / 'usr/share/sheng-diag/NotoSansCJKsc-Regular.otf'],
                                input='{"tap":"触摸方向 / Transform"}\n', text=True, capture_output=True,
                                timeout=30, check=True, env={**os.environ, 'ERHAI_UI_TOUCH': current})
        actions = [json.loads(line) for line in result.stdout.splitlines()]
        if {'op': 'transform', 'value': transforms[(index + 1) % 8]} not in actions:
            raise ValueError('headless UI transform did not survive process restart')
        ui_log += result.stdout
    (out / 'ui-protocol.log').write_text(ui_log)
    command(['python3', HERE / 'ui/check_inputs.py', root / 'usr/bin/sheng-diag-ui',
             root / 'usr/share/sheng-diag/NotoSansCJKsc-Regular.otf', out / 'ui-keyboard-protocol.log'])


def kernel_make(source, env, *targets):
    command(['make', '-j4', 'ARCH=arm64', 'LLVM=-18', *targets], source, env)


def kernel_config(source, root):
    args = [source / 'scripts/config', '--file', source / '.config',
            '--disable', 'LOCALVERSION_AUTO', '--set-str', 'LOCALVERSION', '-sheng-diag-87ac0f2347eb',
            '--disable', 'SCSI_UFSHCD', '--disable', 'SCSI_UFSHCD_PLATFORM', '--disable', 'SCSI_UFS_QCOM',
            '--disable', 'PHY_QCOM_QMP_UFS', '--disable', 'DEBUG_INFO', '--enable', 'DEBUG_INFO_NONE',
            '--disable', 'DEBUG_INFO_DWARF_TOOLCHAIN_DEFAULT', '--disable', 'DEBUG_INFO_DWARF4',
            '--disable', 'DEBUG_INFO_DWARF5', '--disable', 'DEBUG_INFO_BTF', '--disable', 'DEBUG_INFO_BTF_MODULES',
            '--set-str', 'CMDLINE', CMDLINE, '--enable', 'CMDLINE_FORCE', '--enable', 'INITRAMFS_FORCE',
            '--set-str', 'INITRAMFS_SOURCE', str(root),
            '--disable', 'INITRAMFS_COMPRESSION_GZIP', '--enable', 'INITRAMFS_COMPRESSION_XZ',
            '--disable', 'INITRAMFS_COMPRESSION_NONE']
    command(args)


def verify_initramfs_compression(config):
    required = ('INITRAMFS_COMPRESSION_XZ', 'RD_GZIP', 'RD_XZ', 'DECOMPRESS_XZ', 'XZ_DEC')
    selected = re.findall(r'^CONFIG_INITRAMFS_COMPRESSION_(\w+)=y$', config, re.M)
    if selected != ['XZ'] or any('CONFIG_' + key + '=y\n' not in config for key in required):
        raise ValueError('expected XZ initramfs choice and retained gzip/XZ decoder capabilities')


def verify_same_kernel_config(module_config, final_config):
    # Disabled/absent options both mean n. Every assigned driver, ABI, toolchain
    # and security option must agree; only the documented root path may differ.
    def options(config):
        return {key: value for key, value in re.findall(r'^CONFIG_(\w+)=(.*)$', config, re.M)
                if key != 'INITRAMFS_SOURCE' and value != 'n'}
    before, after = options(module_config), options(final_config)
    changed = sorted(key for key in before.keys() | after.keys() if before.get(key) != after.get(key))
    if changed:
        raise ValueError('module/final kernel config changed: ' + ', '.join(changed))


def refresh_initramfs(source):
    # Exact pinned usr/Makefile generated targets. Removing BOTH forces newc
    # generation from the completed root and then compression, not stale CPIO
    # recompression. No source, dependency list or root file is removed.
    for name in ('initramfs_data.cpio', 'initramfs_inc_data'):
        (source / 'usr' / name).unlink(missing_ok=True)


def build(work, out, cache):
    if platform.machine().lower() not in ('aarch64', 'arm64'):
        raise SystemExit('full build requires the pinned Ubuntu 24.04 arm64 CI runner; host tests run elsewhere')
    if work.exists():
        raise SystemExit('use a fresh --work directory (no implicit recursive cleanup)')
    work.mkdir(parents=True)
    out.mkdir(parents=True, exist_ok=True)
    fetch_inputs(cache)
    closure = verify_reference(cache)
    root = work / 'root'
    for name in ('bin', 'sbin', 'usr/bin', 'usr/sbin', 'usr/share/licenses', 'opt/sheng-diag', 'etc', 'dev', 'proc', 'sys', 'run', 'tmp'):
        (root / name).mkdir(parents=True, exist_ok=True)
    stage_packages(cache, root)
    applets = make_busybox(cache, work, root)
    build_ui(cache, work, root)
    # Fail native UI/keyboard/layout gates before spending time compiling the kernel.
    verify_userspace(root)
    verify_ui(root, out)
    for name in ('diag.py', 'dhcp.py', 'probe.py', 'proxy_config.py'):
        shutil.copyfile(HERE / 'runtime' / name, root / 'opt/sheng-diag' / name)
        (root / 'opt/sheng-diag' / name).chmod(0o644 if name == 'proxy_config.py' else 0o755)
    (root / 'init').symlink_to('opt/sheng-diag/diag.py')
    (root / 'etc/resolv.conf').symlink_to('/run/resolv.conf')
    # Source timestamp only, refreshed for every build; not an assertion of a live RTC.
    epoch = int(time.time())
    (root / 'etc/sheng-build-epoch').write_text(str(epoch) + '\n')
    (root / 'etc/TZ').write_text('CST-8\n')
    # TZif for Asia/Shanghai is fixed +08 for present diagnostic dates.
    zone = Path('/usr/share/zoneinfo/Asia/Shanghai')
    (root / 'usr/share/zoneinfo/Asia').mkdir(parents=True)
    shutil.copyfile(zone, root / 'usr/share/zoneinfo/Asia/Shanghai')
    for name, metadata in LOCK['firmware']['files'].items():
        source, target = cache / 'firmware' / name, root / 'lib/firmware' / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, target)
    for name in ('regulatory.db', 'regulatory.db.p7s'):
        shutil.copyfile(cache / 'regdb' / name, root / 'lib/firmware' / name)
    shutil.copyfile(cache / 'regdb/LICENSE', root / 'usr/share/licenses/wireless-regdb-LICENSE')
    shutil.copyfile(HERE / 'source-lock.json', root / 'usr/share/sheng-diag/source-lock.json')
    source = work / 'linux'
    unpack_source(cache / 'kernel-source.tar.gz', source)
    shutil.copyfile(cache / 'sm8550.config', source / '.config')
    env = dict(os.environ, KBUILD_BUILD_USER='sheng-diag', KBUILD_BUILD_HOST='github-actions',
               KBUILD_BUILD_TIMESTAMP=time.strftime('%Y-%m-%d %H:%M:%S +0000', time.gmtime(epoch)),
               KBUILD_BUILD_VERSION='1', SOURCE_DATE_EPOCH=str(epoch))
    # Keep the nonempty staged RAM root in the first pass so Kconfig's
    # INITRAMFS_SOURCE-dependent compression choice is really XZ for modules too.
    # This intermediate incomplete-root Image is never exported or booted.
    kernel_config(source, root)
    kernel_make(source, env, 'olddefconfig')
    module_config = (source / '.config').read_text()
    verify_initramfs_compression(module_config)
    kernel_make(source, env, 'Image.gz', 'qcom/sm8550-xiaomi-sheng.dtb')
    # Direct single-module targets are supported by this pinned kernel Makefile.
    targets = [p.removeprefix('kernel/').removesuffix('.zst') for p in closure]
    kernel_make(source, env, *targets)
    release = subprocess.check_output(['make', '-s', 'ARCH=arm64', 'LLVM=-18', 'kernelrelease'], cwd=source, env=env, text=True).strip()
    modules = root / 'lib/modules' / release
    modules.mkdir(parents=True)
    for target in targets:
        path = source / target
        metadata = subprocess.check_output(['modinfo', path], text=True)
        vermagic = re.search(r'^vermagic:\s*(.*)$', metadata, re.M)
        if not vermagic or not vermagic[1].startswith(release + ' '):
            raise ValueError('built module vermagic mismatch: ' + target)
        destination = modules / 'kernel' / target
        destination.parent.mkdir(parents=True, exist_ok=True)
        # Do not strip, patch, force-load or remove signatures from .ko files.
        shutil.copyfile(path, destination)
    for name in ('modules.builtin', 'modules.builtin.modinfo'):
        shutil.copyfile(source / name, modules / name)
    command(['depmod', '-b', root, release])
    rebuilt_closure = module_closure((modules / 'modules.dep').read_text(), LOCK['module_roots'])
    if set(rebuilt_closure) != {p.removesuffix('.zst') for p in closure}:
        raise ValueError('source build module closure differs from pinned reference')
    verify_userspace(root, helpers=True)
    # Preserve applicable source notices and exact config alongside the binary.
    shutil.copyfile(source / 'COPYING', root / 'usr/share/licenses/Linux-COPYING')
    shutil.copyfile(source / 'LICENSES/preferred/GPL-2.0', root / 'usr/share/licenses/Linux-GPL-2.0')
    initramfs = newc(root)
    (out / 'initramfs.cpio.gz').write_bytes(gzip.compress(initramfs, mtime=0))
    kernel_config(source, root)
    kernel_make(source, env, 'olddefconfig')
    final_config = (source / '.config').read_text()
    verify_same_kernel_config(module_config, final_config)
    verify_initramfs_compression(final_config)
    if re.search(r'^CONFIG_(?:SCSI_UFSHCD|SCSI_UFS_QCOM)=', final_config, re.M):
        raise ValueError('internal UFS host support must be disabled')
    if 'CONFIG_INITRAMFS_SOURCE="' + str(root) + '"' not in final_config:
        raise ValueError('embedded initramfs config missing')
    for option in ('CMDLINE_FORCE=y', 'INITRAMFS_FORCE=y', f'CMDLINE="{CMDLINE}"'):
        if 'CONFIG_' + option + '\n' not in final_config:
            raise ValueError('installer must use its own command line and built-in initramfs')
    refresh_initramfs(source)
    kernel_make(source, env, 'Image.gz', 'qcom/sm8550-xiaomi-sheng.dtb')
    image_gz = (source / 'arch/arm64/boot/Image.gz').read_bytes()
    dtb = (source / 'arch/arm64/boot/dts/qcom/sm8550-xiaomi-sheng.dtb').read_bytes()
    payload = image_gz + dtb
    raw_image, _ = split_kernel(payload)
    if raw_image != (source / 'arch/arm64/boot/Image').read_bytes():
        raise ValueError('Image.gz does not reproduce the actual built Image file')
    image_sizes = kernel_image_sizes(raw_image)
    candidate = pack_boot(payload)
    transport = verify_boot(candidate, payload)
    (out / 'sheng-install-update-16gb.img').write_bytes(candidate)
    (out / 'kernel.config').write_text(final_config)
    (out / 'modules.json').write_text(json.dumps({'release': release, 'modules': rebuilt_closure}, indent=2) + '\n')
    command(['dtc', '-I', 'dtb', '-O', 'dts', '-o', out / 'sheng.dts', source / 'arch/arm64/boot/dts/qcom/sm8550-xiaomi-sheng.dtb'])
    manifest = {'kind': 'personal RAM install and update candidate; HARDWARE UNVERIFIED', 'target': 'xiaomi,sheng 16 GB SKU',
                'kernel_source': LOCK['kernel']['commit'], 'kernel_release': release, 'build_epoch': epoch,
                'firmware_source': LOCK['firmware']['commit'], 'firmware_license': 'unspecified upstream; not covered by project license',
                'image_bytes': len(candidate), 'partition_limit_bytes': LOCK['max_image_bytes'],
                'kernel_image_gzip_bytes': len(image_gz), **image_sizes,
                'transport': transport, 'kernel_cmdline': CMDLINE,
                'initramfs': 'embedded in source-built kernel; ignores bootloader-provided initrd',
                'initramfs_compression': 'xz',
                'busybox_applets': applets, 'ufs_host': 'disabled in final config',
                'runtime_storage': 'never mounted; fallback BLKROSET guard; no disk-write operations',
                'modules': rebuilt_closure, 'runtime_verification': 'native ARM Python imports + UI status/8 transforms/touch keyboard + synthetic screenshots',
                'hardware_gates': ['ABL temporary boot', 'DRM fbdev/backlight', 'Novatek evdev/transform/four corners',
                                   'USB Type-C/UDC/host enumeration', 'WCN7850 QMI/BDF/radio association', 'DHCP/DNS/TLS',
                                   '16 GB SKU live MemTotal/CPU report'],
                'host_tools': {name: subprocess.check_output(args, text=True).splitlines()[0] for name, args in
                               {'clang': ['clang-18', '--version'], 'cc': ['cc', '--version'], 'make': ['make', '--version'],
                                'python': ['python3', '--version']}.items()}}
    (out / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
    shutil.copyfile(HERE / 'source-lock.json', out / 'source-lock.json')
    sums = ''.join(sha(p.read_bytes()) + '  ' + p.name + '\n' for p in sorted(out.iterdir())
                   if p.is_file() and p.name not in ('SHA256SUMS', 'build.log', 'initramfs.cpio.gz'))
    (out / 'SHA256SUMS').write_text(sums)
    print('Candidate built and inspected; no hardware success is asserted.', flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--work', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--cache', type=Path, default=Path('work/installer-diag-inputs'))
    parser.add_argument('--verify-inputs-only', action='store_true')
    args = parser.parse_args()
    if args.verify_inputs_only:
        fetch_inputs(args.cache.resolve())
        verify_reference(args.cache.resolve())
    else:
        build(args.work.resolve(), args.out.resolve(), args.cache.resolve())
