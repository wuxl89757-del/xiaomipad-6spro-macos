#!/usr/bin/env python3
"""Export measured bridge provenance and raw profile/closure evidence.
SPDX-License-Identifier: BSD-2-Clause-Patent
"""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import tomllib
from prepare_linux_payload import require,file_sha
from stage_linux_bridge import BOARD,MEMORY,PLATFORM,SEC_SOURCE,INIT_SOURCE,DSCS


def validate_security_dependency(raw,profile):
    # Pinned DXE_DRIVER closure: module TRUE AND inherited DxePcdLib's PI PCD.
    require(raw==bytes.fromhex('02f6f0a3134a26f03ef2e0dec512342f3408'),
            'actual combined SecurityStub DEPEX differs from exact inherited PI PCD dependency')
    producer='MdeModulePkg/Universal/PCD/Dxe/Pcd.inf'
    security='MdeModulePkg/Universal/SecurityStubDxe/SecurityStubDxe.inf'
    modules=profile.get('dxe_modules',[])
    require(modules.count(producer)==1 and modules.count(security)==1,
            'profile PCD producer/SecurityStub missing or duplicated')
    require(modules.index(producer)<modules.index(security),'profile PCD producer order differs')
    inventory=profile.get('module_inventory',[])
    positions=[]
    for path,guid in ((producer,'80CF7257-87AB-47F9-A3FE-D50B76D89541'),
                      (security,'F80697E9-7FD6-4665-8646-88E33EF71DFC')):
        found=[(i,item) for i,item in enumerate(inventory) if item.get('path')==path]
        require(len(found)==1,'inventory PCD producer/SecurityStub missing or duplicated')
        index,item=found[0]
        require(item.get('guid')==guid and item.get('module_type')=='DXE_DRIVER',
                'inventory PCD producer/SecurityStub identity differs')
        positions.append(index)
    require(positions[0]<positions[1],'inventory PCD producer order differs')


def export(repo,work,dist,lock):
    uefi=work/'uefi-sheng';core=work/'core'
    payload=json.loads((work/'payload/payload.json').read_text())
    outer=json.loads((work/'outer.json').read_text())
    profile=json.loads((work/'profile-audit.json').read_text())
    require(payload['packed']==outer['packed'] and payload['fat']['bytes']==outer['packed']['logical_bytes'],'payload/header/outer encoded FAT measurements disagree')
    require((dist/'SHENG_EFI.fd').stat().st_size==outer['fd_bytes'] and file_sha(dist/'SHENG_EFI.fd')==outer['fd_sha256'],'exported FD identity differs')
    image=dist/'sheng-efi-linux-bridge-16gb.img'
    require(image.stat().st_size==outer['boot_image_bytes'] and file_sha(image)==outer['boot_image_sha256'],'exported outer image identity differs')
    raw_report=work/'build-report.txt';require(raw_report.is_file() and raw_report.stat().st_size<=16*1024**2,'actual build report missing/oversize')
    report=raw_report.read_text(errors='strict')
    for name in ('SecurityStubDxe','DxeImageVerificationLib.inf','OpensslLib','BaseCryptLib.inf'):
        require(name in report,'actual module/library build evidence missing: '+name)
    log=(dist/'logs/firmware.log').read_text()
    require('ENABLE_SECUREBOOT=1' in log and 'ENABLE_SECUREBOOT=0' not in log,'actual compiler security define evidence differs')
    depex=list((uefi/'Build/shengPkg/DEBUG_CLANGPDB').rglob('SecurityStubDxe.depex'))
    depex=[path for path in depex if 'OUTPUT' in path.parts]
    require(len(depex)==1,'actual combined SecurityStub DEPEX missing or duplicated')
    validate_security_dependency(depex[0].read_bytes(),profile)
    output=dist/'profile';output.mkdir(parents=True,exist_ok=True)
    files={'sheng.dsc':uefi/DSCS[0],'sheng.fdf':uefi/BOARD/'sheng.fdf','SiliciumPkg.dsc.inc':uefi/DSCS[-1],
           'MemoryMapLib.c':uefi/MEMORY/'MemoryMapLib.c','ShengMemoryMap.h':uefi/MEMORY/'ShengMemoryMap.h',
           'PlatformSec.c':uefi/PLATFORM/'PlatformSec.c','MemoryInitPei.c':uefi/INIT_SOURCE,'Sec.c':uefi/SEC_SOURCE,
           'ShengLinuxMemoryEvidence.h':uefi/MEMORY/'ShengLinuxMemoryEvidence.h',
           'ShengLinuxTypes.h':uefi/MEMORY/'ShengLinuxTypes.h',
           'ShengLinuxArtifact.h':repo/'linux-launch/ShengLinuxArtifact.h',
           'generated-ShengLinuxArtifact.h':work/'payload/generated/ShengLinuxArtifact.h',
           'build-report.txt':raw_report,'security-stub.depex':depex[0]}
    for name,path in files.items():shutil.copyfile(path,output/name)
    (output/'module-inventory.json').write_text(json.dumps(profile['module_inventory'],indent=2)+'\n',encoding='utf-8')
    profile['actual_build_evidence']={'report_sha256':file_sha(raw_report),'security_depex_hex':depex[0].read_bytes().hex(),
                                      'security_depex_sha256':file_sha(depex[0]),'compiler_secureboot_define':1,
                                      'raw_profile_files':sorted(files)}
    (dist/'profile-audit.json').write_text(json.dumps(profile,indent=2)+'\n',encoding='utf-8')
    input_lock=repo/'linux-launch/input-lock.json';shutil.copyfile(input_lock,dist/'input-lock.json')
    licenses={}
    for path in [repo/'LICENSE',*sorted((repo/'LICENSES').glob('*')),core/'LICENSE',
                 *sorted((repo/'linux-launch').glob('LICENSE*')),*sorted((repo/'linux-launch').glob('NOTICE*')),
                 *sorted((repo/'linux-launch/LICENSES').glob('*'))]:
        if path.is_file():
            label=path.relative_to(repo).as_posix() if path.is_relative_to(repo) else 'core24d/'+path.name
            licenses[label]=path.read_text(encoding='utf-8')
    for name in lock['sources']['mu_gitlinks']:
        path=uefi/name
        for notice in [*path.glob('License*'),*path.glob('LICENSE*')]:
            if notice.is_file():licenses['firmware/'+name+'/'+notice.name]=notice.read_text(encoding='utf-8')
    openssl=uefi/lock['openssl_gitlink']['path']
    openssl_notices=[*openssl.glob('LICENSE*'),*openssl.glob('NOTICE*')]
    require(any(path.is_file() and path.name.startswith('LICENSE') for path in openssl_notices),'pinned OpenSSL licence notice missing')
    for notice in openssl_notices:
        if notice.is_file():licenses['firmware/'+lock['openssl_gitlink']['path']+'/'+notice.name]=notice.read_text(encoding='utf-8')
    manifest={'schema':1,'profile':lock['profile'],
              'source_revision':subprocess.check_output(['git','-C',str(repo),'rev-parse','HEAD'],text=True).strip(),
              'input_lock_sha256':file_sha(input_lock),'input_artifact':payload['input_artifact'],
              'linux':payload['linux'],'fat':payload['fat'],'packed':payload['packed'],'outer':outer,
              'profile_audit':profile,'producer_manifest':payload['producer_manifest'],
              'source_pins':lock,'runtime_origin':tomllib.loads((repo/'linux-launch/ORIGIN.runtime.toml').read_text(encoding='utf-8')),
              'licenses':licenses,'tools':{},'hardware_tested':False,'linux_entry_confirmed':False}
    for name,command in {'python':['python3','--version'],'clang':['clang','--version'],'lld':['lld-link','--version'],
                         'dtc':['dtc','--version'],'mtools':['mcopy','-V']}.items():
        manifest['tools'][name]=subprocess.check_output(command,stderr=subprocess.STDOUT,text=True).strip()
    (dist/'manifest.json').write_text(json.dumps(manifest,indent=2)+'\n',encoding='utf-8')
    members=sorted(path for path in dist.rglob('*') if path.is_file() and path.name!='SHA256SUMS')
    (dist/'SHA256SUMS').write_text(''.join(file_sha(path)+'  '+path.relative_to(dist).as_posix()+'\n' for path in members),encoding='ascii')
    print('Measured bridge manifest, raw profile/library/depex evidence and checksums exported.')


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('repo','work','dist'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args();export(args.repo.resolve(),args.work.resolve(),args.dist.resolve(),json.loads((args.repo/'linux-launch/input-lock.json').read_text()))
