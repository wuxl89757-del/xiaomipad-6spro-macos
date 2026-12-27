"""Adversarial tests for the immutable bridge artifact input boundary."""
import copy
import datetime
import hashlib
import importlib.util
import io
import json
from pathlib import Path
import tempfile
import sys
import unittest
import zipfile
import stat

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tools'))


def tool(name):
    path = ROOT / 'tools' / (name + '.py')
    if not path.exists():
        raise AssertionError('required build implementation missing: ' + name)
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


class InputTests(unittest.TestCase):
    def setUp(self):
        self.lock = json.loads((ROOT / 'input-lock.json').read_text())
        a = self.lock['artifact']
        self.metadata = dict(id=a['artifact_id'], name=a['name'], size_in_bytes=a['zip_bytes'],
                             digest='sha256:' + a['zip_sha256'], expired=False,
                             expires_at='2027-01-03T15:10:44Z',
                             workflow_run=dict(id=a['run_id'], head_sha=a['source']))
        self.now = datetime.datetime(2026, 12, 27, tzinfo=datetime.timezone.utc)

    def test_pinned_identity_accepts_only_exact_producer_and_digest(self):
        impl = tool('prepare_linux_payload')
        impl.validate_metadata(self.metadata, self.lock, self.now)
        for field, value in [('id', 1), ('name', 'latest'), ('size_in_bytes', 4), ('digest', 'sha256:' + '0'*64), ('expired', True), ('expires_at', '2020-01-01T00:00:00Z')]:
            bad = copy.deepcopy(self.metadata); bad[field] = value
            with self.subTest(field=field), self.assertRaises(ValueError):
                impl.validate_metadata(bad, self.lock, self.now)
        for field, value in [('id', 2), ('head_sha', '0'*40)]:
            bad = copy.deepcopy(self.metadata); bad['workflow_run'][field] = value
            with self.subTest(field=field), self.assertRaises(ValueError):
                impl.validate_metadata(bad, self.lock, self.now)

    def zip_fixture(self, names=None):
        members = {'Image.bin': b'fixed image'} if names is None else names
        sums = ''.join(hashlib.sha256(v).hexdigest() + '  ' + k + '\n' for k,v in members.items())
        blob = io.BytesIO()
        with zipfile.ZipFile(blob, 'w') as z:
            for k,v in members.items(): z.writestr(k,v)
            z.writestr('SHA256SUMS', sums)
        raw = blob.getvalue()
        lock = copy.deepcopy(self.lock)
        lock['artifact'].update(zip_bytes=len(raw), zip_sha256=hashlib.sha256(raw).hexdigest(), members=[*members, 'SHA256SUMS'])
        return raw, lock

    def test_zip_checks_bytes_and_members_before_publication(self):
        impl = tool('prepare_linux_payload')
        raw, lock = self.zip_fixture()
        with tempfile.TemporaryDirectory() as name:
            base=Path(name); p=base/'a.zip'; p.write_bytes(raw)
            impl.extract_artifact(p,base/'ok',lock)
            self.assertEqual((base/'ok/Image.bin').read_bytes(),b'fixed image')
            p.write_bytes(raw+b'wrong trailer')
            with self.assertRaises(ValueError): impl.extract_artifact(p,base/'bad',lock)
            self.assertFalse((base/'bad').exists())
        for members in ({'../escape':b'x'}, {'/absolute':b'x'}, {'folder/file':b'x'}, {'A':b'a','a':b'b'}):
            raw, lock=self.zip_fixture(members)
            with tempfile.TemporaryDirectory() as name:
                p=Path(name)/'a.zip';p.write_bytes(raw)
                with self.assertRaises(ValueError): impl.extract_artifact(p,Path(name)/'bad',lock)
                self.assertFalse((Path(name)/'bad').exists())

    def test_redirect_does_not_forward_api_authorization(self):
        impl = tool('prepare_linux_payload')
        requests=[]
        class Response(io.BytesIO):
            def __init__(self,status,headers,body=b''):
                super().__init__(body);self.status=status;self.headers=headers
        def opener(request):
            requests.append(request)
            if len(requests)==1: return Response(302,{'Location':'https://example.blob.core.windows.net/signed?secret=not-logged'})
            return Response(200,{},b'zip bytes')
        target='https://api.github.com/repos/wuxl89757-del/xiaomipad-6spro-macos/actions/artifacts/17983087764/zip'
        with impl.open_artifact_stream(target,'test-token',opener) as response:
            self.assertEqual(response.read(),b'zip bytes')
        self.assertEqual(requests[0].get_header('Authorization'),'Bearer test-token')
        self.assertIsNone(requests[1].get_header('Authorization'))
        with self.assertRaises(ValueError): impl.open_artifact_stream('https://untrusted.invalid/zip','test-token',opener)

    def test_verified_cache_requires_no_network_or_token(self):
        impl=tool('prepare_linux_payload');raw,lock=self.zip_fixture()
        with tempfile.TemporaryDirectory() as name:
            cache=Path(name);target=cache/lock['artifact']['zip_sha256']/'artifact.zip';target.parent.mkdir();target.write_bytes(raw)
            self.assertEqual(impl.fetch_artifact(lock,cache,None),target)
            target.write_bytes(raw+b'tampered')
            with self.assertRaises(ValueError):impl.fetch_artifact(lock,cache,None)

    def test_zip_symlink_and_checksum_tampering_never_publish(self):
        impl=tool('prepare_linux_payload')
        for symbolic in (True,False):
            blob=io.BytesIO()
            with zipfile.ZipFile(blob,'w') as z:
                entry=zipfile.ZipInfo('Image.bin')
                if symbolic:entry.external_attr=(stat.S_IFLNK|0o777)<<16
                z.writestr(entry,b'fixed image');z.writestr('SHA256SUMS','0'*64+'  Image.bin\n')
            raw=blob.getvalue();lock=copy.deepcopy(self.lock);lock['artifact'].update(zip_bytes=len(raw),zip_sha256=hashlib.sha256(raw).hexdigest(),members=['Image.bin','SHA256SUMS'])
            with tempfile.TemporaryDirectory() as name:
                path=Path(name)/'a.zip';path.write_bytes(raw)
                with self.assertRaises(ValueError):impl.extract_artifact(path,Path(name)/'bad',lock)
                self.assertFalse((Path(name)/'bad').exists())

    def test_wrong_raw_pe_or_dtb_is_not_accepted(self):
        impl=tool('prepare_linux_payload')
        with self.assertRaises(ValueError): impl.inspect_linux(b'bad PE',b'bad DTB',self.lock)


if __name__=='__main__': unittest.main()
