#!/usr/bin/env python3
"""Prepare only the immutable, already-built Linux artifact. No kernel build.
SPDX-License-Identifier: BSD-2-Clause-Patent
"""
import argparse
import datetime
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import shutil
import stat
import struct
import subprocess
import tempfile
import urllib.error
import urllib.parse
import urllib.request
import zipfile
import zlib

ROOT = Path(__file__).resolve().parents[1]
MAX_ZIP_TOTAL = 384 * 1024**2


def sha(data):
    return hashlib.sha256(data).hexdigest()


def file_sha(path):
    h = hashlib.sha256()
    with Path(path).open('rb') as stream:
        for block in iter(lambda: stream.read(1024**2), b''): h.update(block)
    return h.hexdigest()


def require(ok, message):
    if not ok: raise ValueError(message)


def validate_metadata(metadata, lock, now=None):
    expected = lock['artifact']
    for key, value in [('id', expected['artifact_id']), ('name', expected['name']),
                       ('size_in_bytes', expected['zip_bytes']), ('digest', 'sha256:' + expected['zip_sha256'])]:
        require(metadata.get(key) == value, 'pinned artifact metadata differs: ' + key)
    run = metadata.get('workflow_run', {})
    require(run.get('id') == expected['run_id'] and run.get('head_sha') == expected['source'], 'pinned artifact producer differs')
    now = now or datetime.datetime.now(datetime.timezone.utc)
    try: expiry = datetime.datetime.fromisoformat(metadata['expires_at'].replace('Z', '+00:00'))
    except (KeyError, ValueError): raise ValueError('artifact expiry metadata is invalid') from None
    require(not metadata.get('expired', True) and expiry > now, 'pinned artifact expired; provide the same verified ZIP cache, never a floating replacement')


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        return None


def no_redirect_open(request):
    try:
        return urllib.request.build_opener(NoRedirect()).open(request, timeout=90)
    except urllib.error.HTTPError as error:
        if error.code in (301,302,303,307,308): return error
        raise ValueError('artifact HTTP request failed with status ' + str(error.code)) from None
    except (urllib.error.URLError, TimeoutError):
        raise ValueError('artifact HTTP transport failed') from None


def api_url(lock, suffix=''):
    a = lock['artifact']
    return f'https://api.github.com/repos/{a["repository"]}/actions/artifacts/{a["artifact_id"]}' + suffix


def open_artifact_stream(url, token, opener=no_redirect_open):
    parsed = urllib.parse.urlsplit(url)
    require(parsed.scheme == 'https' and parsed.netloc == 'api.github.com' and
            re.fullmatch(r'/repos/[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+/actions/artifacts/[0-9]+/zip', parsed.path) and
            not parsed.query and not parsed.fragment, 'artifact API origin/path is not fixed')
    request = urllib.request.Request(url, headers={'Accept':'application/vnd.github+json', 'X-GitHub-Api-Version':'2022-11-28'})
    if token: request.add_header('Authorization', 'Bearer ' + token)
    for attempt in range(4):
        response = opener(request)
        if response.status == 200: return response
        require(response.status in (301,302,303,307,308), 'unexpected artifact HTTP status')
        location = response.headers.get('Location', '')
        response.close()
        target = urllib.parse.urlsplit(location)
        require(target.scheme == 'https' and target.hostname and not target.username and not target.password and
                target.port in (None,443) and not target.fragment, 'artifact redirect must be HTTPS without credentials')
        require(target.hostname.endswith('.blob.core.windows.net') or target.hostname.endswith('.actions.githubusercontent.com'),
                'artifact redirect host is not an approved GitHub artifact host')
        # New request intentionally has no API authorization. Never persist or
        # print the signed Location; subsequent redirects remain unauthenticated.
        request = urllib.request.Request(location)
    raise ValueError('artifact redirect bound exceeded')


def verify_zip_identity(path, lock):
    a = lock['artifact']
    require(Path(path).stat().st_size == a['zip_bytes'] and file_sha(path) == a['zip_sha256'], 'pinned ZIP bytes/SHA256 differ')


def fetch_artifact(lock, cache, token=None):
    a = lock['artifact']; directory = Path(cache) / a['zip_sha256']; path = directory / 'artifact.zip'
    if path.is_file():
        verify_zip_identity(path, lock)
        return path
    require(bool(token), 'pinned ZIP cache missing; CI needs its built-in actions:read token')
    request = urllib.request.Request(api_url(lock), headers={'Accept':'application/vnd.github+json','Authorization':'Bearer ' + token})
    with no_redirect_open(request) as response:
        require(response.status == 200, 'artifact metadata endpoint redirected or failed')
        body = response.read(1024**2 + 1)
        require(len(body) <= 1024**2, 'artifact metadata exceeds bound')
    validate_metadata(json.loads(body), lock)
    directory.mkdir(parents=True, exist_ok=True)
    pending = directory / 'artifact.zip.pending'
    try:
        with open_artifact_stream(api_url(lock, '/zip'), token) as response, pending.open('wb') as output:
            count = 0
            while block := response.read(1024**2):
                count += len(block); require(count <= a['zip_bytes'], 'artifact ZIP exceeds pinned byte size')
                output.write(block)
        verify_zip_identity(pending, lock)
        pending.replace(path)
    finally:
        pending.unlink(missing_ok=True)
    return path


def extract_artifact(path, output, lock):
    path, output = Path(path), Path(output)
    verify_zip_identity(path, lock)
    require(not output.exists(), 'artifact extraction requires a fresh output directory')
    expected = set(lock['artifact']['members'])
    with zipfile.ZipFile(path) as archive:
        seen, total = set(), 0
        for entry in archive.infolist():
            name = entry.filename
            require(name and '/' not in name and '\\' not in name and ':' not in name and name not in ('.','..'), 'ZIP member is not a top-level file')
            require(name in expected and name.casefold() not in seen, 'ZIP member set/duplicate differs')
            seen.add(name.casefold())
            require(stat.S_IFMT(entry.external_attr >> 16) in (0,stat.S_IFREG) and not entry.is_dir() and not entry.flag_bits & 1, 'ZIP member type/encryption differs')
            bound = 201326592 if name == lock['artifact']['image_member'] else 32*1024**2
            require(0 <= entry.file_size <= bound, 'ZIP member exceeds bound')
            total += entry.file_size
        require(seen == {name.casefold() for name in expected} and total <= MAX_ZIP_TOTAL, 'ZIP complete member set/expansion differs')
        output.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='.artifact-', dir=output.parent) as scratch:
            stage = Path(scratch) / 'files'; stage.mkdir()
            for entry in archive.infolist():
                with archive.open(entry) as source, (stage / entry.filename).open('xb') as target:
                    count=0
                    while block := source.read(1024**2):
                        count += len(block); require(count <= entry.file_size, 'ZIP expansion differs')
                        target.write(block)
                    require(count == entry.file_size, 'ZIP member truncated')
            recorded = set()
            for line in (stage / 'SHA256SUMS').read_text(encoding='utf-8').splitlines():
                match = re.fullmatch(r'([0-9a-f]{64})  ([^/\\:]+)', line)
                require(match is not None, 'malformed input SHA256SUMS')
                digest, name = match.groups()
                require(name in expected - {'SHA256SUMS'} and name not in recorded, 'unexpected input checksum entry')
                require(file_sha(stage / name) == digest, 'input artifact checksum differs: ' + name)
                recorded.add(name)
            require(recorded == expected - {'SHA256SUMS'}, 'input artifact checksum set is incomplete')
            stage.replace(output)


def inspect_linux(image, dtb, lock):
    linux = lock['linux']
    require(len(image) == linux['image_bytes'] and sha(image) == linux['image_sha256'], 'raw EFI Image identity differs')
    require(len(dtb) == linux['dtb_bytes'] and sha(dtb) == linux['dtb_sha256'], 'matching Linux DTB identity differs')
    require(len(image) >= 64 and image[:2] == b'MZ' and image[56:60] == b'ARMd', 'raw Image lacks EFI/ARM64 headers')
    pe = struct.unpack_from('<I', image, 60)[0]
    require(pe <= len(image)-88 and image[pe:pe+4] == b'PE\0\0', 'PE header bound/signature differs')
    optional = pe+24
    require(struct.unpack_from('<H',image,pe+4)[0] == 0xaa64 and struct.unpack_from('<H',image,optional)[0] == 0x20b, 'PE is not AArch64 PE32+')
    require(struct.unpack_from('<H',image,optional+68)[0] == 10, 'PE is not an EFI application')
    effective = struct.unpack_from('<Q',image,16)[0]
    loaded = struct.unpack_from('<I',image,optional+56)[0]
    require(effective == loaded == linux['image_memory_bytes'] and effective >= len(image), 'PE/ARM64 loaded footprint differs')
    require(dtb[:4] == b'\xd0\x0d\xfe\xed' and struct.unpack_from('>I',dtb,4)[0] == len(dtb), 'Linux DTB geometry differs')
    return {'image_file_bytes':len(image),'image_sha256':sha(image),'image_memory_bytes':effective,
            'pe_size_of_image':loaded,'pe_machine':'0xaa64','pe_subsystem':10,
            'pe_section_alignment':struct.unpack_from('<I',image,optional+32)[0],
            'pe_file_alignment':struct.unpack_from('<I',image,optional+36)[0],
            'dtb_bytes':len(dtb),'dtb_sha256':sha(dtb)}


def split_input(directory, lock):
    a = lock['artifact']; directory=Path(directory)
    path=directory/a['image_member']
    require(path.stat().st_size == a['image_bytes'] and file_sha(path) == a['image_sha256'], 'input boot image identity differs')
    data=path.read_bytes(); require(data[:8] == b'ANDROID!', 'Android magic differs')
    ks,ka,rs,ra,ss,sa,tags,page,version,osv=struct.unpack_from('<10I',data,8)
    require((ka,rs,ra,ss,sa,tags,page,version,osv)==(32768,0,0,0,0,31457280,4096,0,0), 'input v0 metadata differs')
    require(len(data)==4096+((ks+4095)//4096)*4096 and not any(data[4096+ks:]), 'input boot length/padding differs')
    require(data[64:576].split(b'\0',1)[0].decode('ascii')==lock['linux']['command_line'], 'input fixed command line differs')
    z=zlib.decompressobj(31)
    try: image=z.decompress(data[4096:4096+ks],lock['linux']['image_bytes']+1)
    except zlib.error: raise ValueError('invalid input gzip') from None
    require(z.eof and not z.unconsumed_tail,'input gzip exceeds exact raw Image bound')
    dtb=z.unused_data; report=inspect_linux(image,dtb,lock)
    for name,key in [('kernel.config','config_sha256'),('source-lock.json','source_lock_sha256')]:
        require(file_sha(directory/name)==lock['linux'][key], 'producer configuration/source lock differs')
    report.update(input_boot_bytes=len(data),input_boot_sha256=sha(data),input_kernel_payload_bytes=ks,
                  input_image_gzip_bytes=ks-len(dtb),external_initrd_bytes=0)
    return image,dtb,report


def check_packed(data):
    require(len(data)>=24,'packed header truncated')
    magic,size,chunk,count=struct.unpack_from('<8sQII',data)
    require(magic==b'UNXNFAT1' and 0<size<=1024**3 and size%512==0 and chunk==1024**2 and count==(size+chunk-1)//chunk and count<=1024,'invalid UNXNFAT1 geometry')
    start=24+8*count; require(start<=len(data),'packed table truncated')
    expected=start
    last_end=start
    for index in range(count):
        offset,length=struct.unpack_from('<II',data,24+index*8)
        require(offset==expected and offset%8==0 and length>=8 and offset+length<=len(data),'packed chunk offset/length differs')
        compressed_bytes,decoded_bytes=struct.unpack_from('<II',data,offset)
        require(compressed_bytes==length-8 and decoded_bytes==min(chunk,size-index*chunk),'UEFI frame size exceeds its exact chunk geometry')
        last_end=offset+length;expected=(last_end+7)//8*8
        require(not any(data[last_end:expected]),'nonzero packed chunk padding')
    require(expected==len(data),'packed trailer differs')
    span=(last_end+4095)//4096*4096
    return {'logical_bytes':size,'chunk_bytes':chunk,'chunk_count':count,'table_bytes':start,
            'encoded_bytes':len(data),'last_chunk_end':last_end,'aligned_8_end':expected,
            'mailbox_span_bytes':span,'sha256':sha(data)}


def load_codec(core, lock):
    path=Path(core)/'scripts/unixnu/ramdisk.py'
    require(file_sha(path)==lock['core_anchors']['scripts/unixnu/ramdisk.py'],'pinned core codec source differs')
    spec=importlib.util.spec_from_file_location('bridge_pinned_codec',path)
    module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
    return module


def make_fat(stage, fat, lock):
    size=lock['transport']['fat_bytes']; require(0<size<=1024**3 and size%512==0,'FAT capacity invalid')
    env=dict(os.environ,TZ='UTC',MTOOLS_SKIP_CHECK='1')
    subprocess.run(['mformat','-C','-F','-T',str(size//512),'-v','SHNGLINUX','-N','53484e47','-i',str(fat),'::'],env=env,check=True)
    subprocess.run(['mcopy','-i',str(fat),'-s','-Q','-m',str(stage/'boot'),'::/'],env=env,check=True)
    listing=subprocess.check_output(['mdir','-b','-s','-i',str(fat),'::/'],env=env,text=True)
    entries={line.strip().replace('\\','/') for line in listing.splitlines() if line.strip()}
    require(entries=={'::/boot/','::/boot/Image','::/boot/sheng.dtb'},'FAT file set differs')
    with tempfile.TemporaryDirectory(prefix='fat-readback-',dir=fat.parent) as name:
        for filename in ('Image','sheng.dtb'):
            target=Path(name)/filename
            subprocess.run(['mcopy','-i',str(fat),'::/boot/'+filename,str(target)],env=env,check=True)
            require(file_sha(target)==file_sha(stage/'boot'/filename),'FAT file bytes differ')
    require(fat.stat().st_size==size,'logical FAT byte size differs')
    return {'bytes':size,'sha256':file_sha(fat),'files':['/boot/Image','/boot/sheng.dtb']}


def generate_header(path, lock, linux, fat, packed):
    def arr(data): return '{' + ','.join('0x%02x'%b for b in data) + '}'
    def utf16(text,bound):
        values=[ord(c) for c in text]+[0];require(len(values)<=bound,'immutable UTF16 field exceeds ABI bound')
        return '{'+','.join('0x%04x'%v for v in values)+'}'
    fields={'Revision':'1U','StructBytes':'sizeof (SHENG_LINUX_ARTIFACT)',
            'ImageBytes':str(linux['image_file_bytes'])+'ULL','DtbBytes':str(linux['dtb_bytes'])+'ULL',
            'FatBytes':str(fat['bytes'])+'ULL','PackedBytes':str(packed['encoded_bytes'])+'ULL',
            'PackedSpanBytes':str(packed['mailbox_span_bytes'])+'ULL',
            'ImageSha256':arr(bytes.fromhex(linux['image_sha256'])),'DtbSha256':arr(bytes.fromhex(linux['dtb_sha256'])),
            'FatSha256':arr(bytes.fromhex(fat['sha256'])),'PackedSha256':arr(bytes.fromhex(packed['sha256'])),
            'ImagePath':utf16(lock['linux']['image_path'],32),'DtbPath':utf16(lock['linux']['dtb_path'],32),
            'CommandLine':utf16(lock['linux']['command_line'],128),
            'CommandLineBytes':str(len(lock['linux']['command_line'].encode('utf-16le'))+2)+'U','Reserved':'0U'}
    text='/* Generated immutable artifact metadata; no payload bytes. */\n#include "../ShengLinuxArtifact.h"\nSTATIC CONST SHENG_LINUX_ARTIFACT mShengLinuxArtifact = {\n'
    text+=''.join('  .'+name+' = '+value+',\n' for name,value in fields.items())+'};\n'
    path.parent.mkdir(parents=True,exist_ok=True);path.write_text(text,encoding='ascii',newline='\n')


def prepare(args,lock):
    work=args.work;require(not work.exists(),'payload preparation requires a fresh work directory')
    zip_path=args.artifact_zip or fetch_artifact(lock,args.cache,os.environ.get('GH_TOKEN') or os.environ.get('GITHUB_TOKEN'))
    directory=work/'input';extract_artifact(zip_path,directory,lock)
    image,dtb,linux=split_input(directory,lock)
    stage=work/'stage/boot';stage.mkdir(parents=True)
    (stage/'Image').write_bytes(image);(stage/'sheng.dtb').write_bytes(dtb)
    fat_path=work/'linux.fat';fat=make_fat(stage.parent,fat_path,lock)
    codec=load_codec(args.core,lock);packed_path=work/'linux.packed'
    codec.encode(fat_path,packed_path,args.uefi/'Mu_Basecore')
    packed=check_packed(packed_path.read_bytes())
    require(packed['encoded_bytes']<=lock['transport']['packed_limit_bytes'] and packed['mailbox_span_bytes']<=lock['transport']['mailbox_limit_bytes'],'encoded FAT exceeds transport limit')
    decoded=work/'decoded.fat';codec.decode(packed_path,decoded,args.uefi/'Mu_Basecore')
    require(file_sha(decoded)==fat['sha256'] and decoded.stat().st_size==fat['bytes'],'UEFI codec did not round-trip every FAT byte')
    decoded.unlink()
    generate_header(work/'generated/ShengLinuxArtifact.h',lock,linux,fat,packed)
    report={'input_artifact':lock['artifact'],'linux':linux,'fat':fat,'packed':packed,
            'producer_manifest':json.loads((directory/'manifest.json').read_text()),'hardware_tested':False}
    (work/'payload.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
    print('Verified fixed Linux artifact, FAT readback and UEFI codec roundtrip; no Linux code executed.')


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--lock',type=Path,default=ROOT/'input-lock.json')
    parser.add_argument('--cache',type=Path,required=True)
    parser.add_argument('--work',type=Path,required=True)
    parser.add_argument('--core',type=Path,required=True)
    parser.add_argument('--uefi',type=Path,required=True)
    parser.add_argument('--artifact-zip',type=Path)
    args=parser.parse_args();prepare(args,json.loads(args.lock.read_text()))
