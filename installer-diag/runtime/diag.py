#!/usr/bin/python3.12
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""RAM-only sheng diagnostics. No shell, installer, storage mount or transaction API."""
import ctypes
import fcntl
import glob
import json
import os
from pathlib import Path
import re
import select
import socket
import subprocess
import sys
import threading
import time

from proxy_config import MAX_PROXY_TEXT, normalize_proxy

RUN = Path('/run/sheng-diag')
SYS = Path('/sys')
BLKROSET, BLKROGET = 0x125d, 0x125e
STATE = {'mode': 'RAM install and update', 'storage': 'waiting', 'usb': 'waiting for UDC',
         'touch': 'unverified', 'network': 'idle', 'clock': 'unset', 'corners': []}
LOCK = threading.RLock()
OP_LOCK = threading.Lock()
WPA = None
BUILD_EPOCH = 0
PROBE_PROGRAM = ['/usr/bin/python3.12', '/opt/sheng-diag/probe.py']
PROBE_TIMEOUT = 12
SESSION_PROXY = ''
SESSION_PROXY_DRAFT = ''


class NetworkFailure(RuntimeError):
    """An operation stage that is safe to show on screen and export over USB."""


def run(argv, timeout=20, input_text=None):
    """All callers supply a fixed executable and argument schema. Output stays in RAM."""
    return subprocess.run(argv, input=input_text, capture_output=True, text=True, timeout=timeout, check=True).stdout


def event(code):
    # Only constant event identifiers; never raw kernel, supplicant or subprocess output.
    with LOCK:
        log = RUN / 'events.jsonl'
        if log.exists() and log.stat().st_size > 65536:
            tail = log.read_bytes()[-32768:]
            log.write_bytes(tail.partition(b'\n')[2])
        with (RUN / 'events.jsonl').open('a') as f:
            f.write(json.dumps({'uptime': round(time.monotonic(), 1), 'event': code}) + '\n')


def summary():
    with LOCK:
        state = dict(STATE)
    mem = Path('/proc/meminfo').read_text()
    state['memory_kib'] = int(re.search(r'^MemTotal:\s+(\d+)', mem, re.M)[1])
    state['cpus_online'] = os.cpu_count()
    state['kernel'] = os.uname().release
    state['timezone'] = 'Asia/Shanghai'
    state.update(session_proxy_status())
    return state


def session_proxy_status():
    with LOCK:
        return {'proxy_enabled': bool(SESSION_PROXY), 'proxy_type': 'http' if SESSION_PROXY else 'direct'}


def gui_private_state():
    # Only sent to the local GUI stdin, never to USB status/log export.
    with LOCK:
        return {'proxy_text': SESSION_PROXY_DRAFT}


def configure_proxy(value):
    global SESSION_PROXY, SESSION_PROXY_DRAFT
    normalized = normalize_proxy(value)
    with LOCK:
        SESSION_PROXY, SESSION_PROXY_DRAFT = normalized, value
    return session_proxy_status()


def protect_storage(sys=SYS, dev=Path('/dev'), ioctl=fcntl.ioctl):
    """Set every non-RAM block object read-only, including partitions. Never clear RO."""
    checked = 0
    for node in sorted((sys / 'class/block').glob('*')):
        if node.name.startswith(('ram', 'loop', 'zram')):
            continue
        # Open read-only; BLKROSET changes the kernel flag, not disk contents.
        fd = os.open(dev / node.name, os.O_RDONLY | getattr(os, 'O_CLOEXEC', 0))
        try:
            ioctl(fd, BLKROSET, (1).to_bytes(4, sys_byteorder()))
            value = bytearray(4)
            ioctl(fd, BLKROGET, value, True)
            if int.from_bytes(value, sys_byteorder()) != 1:
                raise RuntimeError('storage-ro-failed')
        finally:
            os.close(fd)
        checked += 1
    return checked


def sys_byteorder():
    return sys.byteorder


def storage_guard():
    while True:
        try:
            count = protect_storage()
            with LOCK:
                STATE['storage'] = 'read-only (%d block objects)' % count if count else 'no disks enumerated'
        except (OSError, RuntimeError):
            with LOCK:
                STATE['storage'] = 'FAILED; optional diagnostics paused'
            event('storage-ro-failed')
        time.sleep(0.2)


def storage_ok():
    protect_storage()  # Gate each optional action and each GUI startup on current kernel state.
    if str(STATE['storage']).startswith('FAILED'):
        raise RuntimeError('storage-ro-failed')


def unescape(text):
    raw = re.sub(rb'\\(x[0-9a-fA-F]{2}|.)',
                 lambda m: bytes([int(m[1][1:], 16)]) if m[1][:1] == b'x' else
                 {b'n': b'\n', b'r': b'\r', b't': b'\t', b'e': b'\x1b'}.get(m[1], m[1]), text.encode())
    return raw.decode('utf-8', errors='replace')


def parse_scan(reply):
    best = {}
    for line in reply.splitlines()[1:]:
        fields = line.split('\t', 4)
        if len(fields) != 5 or not fields[4]:
            continue
        try:
            signal = int(fields[2])
        except ValueError:
            continue
        ssid = unescape(fields[4])
        if not 1 <= len(ssid.encode()) <= 32 or any(ord(c) < 32 for c in ssid):
            continue
        if ssid not in best or signal > best[ssid]['signal']:
            best[ssid] = {'ssid': ssid, 'signal': signal,
                          'secure': any(x in fields[3] for x in ('WPA', 'RSN', 'SAE', 'WEP'))}
    return sorted(best.values(), key=lambda x: -x['signal'])[:40]


class Supplicant:
    """Adapted from the pinned donor's boot/installer/erhai-net control-socket architecture."""
    def __init__(self):
        interfaces = [p.name for p in Path('/sys/class/net').glob('*')
                      if (p / 'wireless').exists() or (p / 'phy80211').exists()]
        if not interfaces:
            raise NetworkFailure('wifi-interface-missing')
        self.ifname = sorted(interfaces)[0]
        conf = RUN / 'wpa.conf'
        conf.write_text('ctrl_interface=/run/wpa_supplicant\nupdate_config=0\n')
        conf.chmod(0o600)
        run(['/bin/ip', 'link', 'set', self.ifname, 'up'])
        # No SSID, BSSID or secret is written to the configuration or log.
        self.process = subprocess.Popen(['/usr/sbin/wpa_supplicant', '-i', self.ifname, '-c', str(conf)],
                                        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            path = '/run/wpa_supplicant/' + self.ifname
            for _ in range(100):
                if Path(path).exists():
                    break
                time.sleep(.1)
            self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
            self.sock.bind('\0sheng-diag-%s' % os.getpid())
            self.sock.connect(path)
            self.sock.settimeout(3)
        except Exception:
            if self.process.poll() is None:
                self.process.terminate()
            try:
                self.process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait()
            raise

    def request(self, command):
        if self.process.poll() is not None:
            raise RuntimeError('supplicant-exited')
        self.sock.send(command.encode())
        while True:
            reply = self.sock.recv(65536).decode(errors='replace')
            if not reply.startswith('<'):
                return reply.strip()

    def status(self):
        return dict(line.split('=', 1) for line in self.request('STATUS').splitlines() if '=' in line)

    def scan(self):
        if self.request('SCAN') not in ('OK', 'FAIL-BUSY'):
            raise NetworkFailure('wifi-scan-failed')
        time.sleep(4)
        return parse_scan(self.request('SCAN_RESULTS'))

    def join(self, ssid, password):
        if not isinstance(ssid, str) or not 1 <= len(ssid.encode()) <= 32:
            raise ValueError('invalid-ssid')
        if not isinstance(password, str) or (password and not 8 <= len(password.encode()) <= 63):
            raise ValueError('invalid-password-length')
        self.request('REMOVE_NETWORK all')
        net = self.request('ADD_NETWORK')
        if not net.isdigit():
            raise RuntimeError('wifi-add-failed')
        settings = [('ssid', ssid.encode().hex()), ('scan_ssid', '1')]
        if password:
            settings += [('key_mgmt', 'WPA-PSK WPA-PSK-SHA256 SAE'), ('ieee80211w', '1'),
                         ('psk', json.dumps(password, ensure_ascii=False)),
                         ('sae_password', json.dumps(password, ensure_ascii=False))]
        else:
            settings += [('key_mgmt', 'NONE')]
        for key, value in settings:
            if self.request('SET_NETWORK %s %s %s' % (net, key, value)) != 'OK':
                raise RuntimeError('wifi-auth-settings-failed')
        if self.request('SELECT_NETWORK ' + net) != 'OK':
            raise RuntimeError('wifi-select-failed')
        for _ in range(45):
            if self.status().get('wpa_state') == 'COMPLETED':
                break
            time.sleep(1)
        else:
            raise NetworkFailure('wifi-association-timeout')
        try:
            run(['/bin/udhcpc', '-i', self.ifname, '-n', '-q', '-f', '-t', '5', '-T', '3',
                 '-s', '/opt/sheng-diag/dhcp.py'], timeout=25)
        except (OSError, subprocess.SubprocessError):
            raise NetworkFailure('wifi-dhcp-failed') from None


def wpa():
    global WPA
    if WPA is None:
        WPA = Supplicant()
    return WPA


def network_status():
    status = wpa().status()
    # Local UI receives IP. Logs/USB status only expose booleans, never identifiers.
    return {'associated': status.get('wpa_state') == 'COMPLETED',
            'ip': status.get('ip_address', ''), 'dns_configured': 'nameserver ' in
            (Path('/etc/resolv.conf').read_text() if Path('/etc/resolv.conf').exists() else '')}


def https_probe():
    # Build timestamp is a sourced lower-bound fallback, not proof of current time.
    # Do not change the clock from an unauthenticated HTTP response or disable TLS.
    if time.time() < BUILD_EPOCH:
        time.clock_settime(time.CLOCK_REALTIME, BUILD_EPOCH)
        STATE['clock'] = 'fresh build epoch fallback (certificate validation enabled)'
    # subprocess.run kills and waits for this owned child on timeout. DNS, TLS,
    # redirects and body reads are all inside that single total process deadline.
    with LOCK:
        proxy = SESSION_PROXY
    control = json.dumps({'proxy': proxy}, ensure_ascii=True)
    if len(control.encode()) > 512:
        raise RuntimeError('invalid-probe-control')
    try:
        result = json.loads(run(PROBE_PROGRAM, timeout=PROBE_TIMEOUT, input_text=control))
    except (OSError, subprocess.CalledProcessError, ValueError):
        raise NetworkFailure('update-source-failed') from None
    if (not isinstance(result, dict) or
            set(result) != {'https_status', 'bytes', 'tls_verified', 'proxy_enabled', 'dns_scope', 'release_tag'} or
            result['https_status'] != 200 or result['tls_verified'] is not True or
            not isinstance(result['bytes'], int) or not 0 <= result['bytes'] <= 65536 or
            result['proxy_enabled'] is not bool(proxy) or
            not isinstance(result['release_tag'], str) or len(result['release_tag']) > 128 or
            result['dns_scope'] != ('proxy-mediated' if proxy else 'local-origin')):
        raise RuntimeError('invalid-probe-result')
    return result


def dispatch(message, local=False):
    """Fixed diagnostic protocol. No paths, executable names or shell strings accepted."""
    if not isinstance(message, dict) or not isinstance(message.get('op'), str):
        raise ValueError('invalid-request')
    op = message['op']
    keys = {'status': {'op'}, 'logs': {'op'}, 'scan': {'op'}, 'join': {'op', 'ssid', 'password'},
            'probe': {'op'}, 'proxy': {'op', 'value'}, 'ui_proxy': {'op', 'value'},
            'corner': {'op', 'corner'}, 'transform': {'op', 'value'}}
    allowed = op in keys and (set(message) == keys[op] or
                              (op in ('join', 'probe') and set(message) == keys[op] | {'proxy'}))
    if not allowed or (op == 'ui_proxy' and not local):
        raise ValueError('unsupported-operation-or-fields')
    if op == 'status':
        return summary()
    if op == 'logs':
        return {'events': (RUN / 'events.jsonl').read_text()[-32768:]}
    storage_ok()
    if op == 'ui_proxy':
        # An unfinished value is only a RAM draft. It never configures networking.
        # This preserves text through GUI restarts without accepting an invalid proxy.
        global SESSION_PROXY_DRAFT
        value = message['value']
        if (not isinstance(value, str) or len(value) > MAX_PROXY_TEXT or
                any(ord(c) < 32 or ord(c) == 127 for c in value)):
            raise ValueError('invalid-proxy-draft')
        with LOCK:
            SESSION_PROXY_DRAFT = value
        return session_proxy_status()
    if op == 'corner':
        if message['corner'] not in ('top-left', 'top-right', 'bottom-left', 'bottom-right'):
            raise ValueError('invalid-corner')
        if message['corner'] not in STATE['corners']:
            STATE['corners'].append(message['corner'])
        STATE['touch'] = 'four corners acknowledged' if len(STATE['corners']) == 4 else 'corner test in progress'
        return summary()
    if op == 'transform':
        if message['value'] not in ('', 'swap', 'flipx', 'flipy', 'swap flipx', 'swap flipy', 'flipx flipy', 'swap flipx flipy'):
            raise ValueError('invalid-transform')
        # Calibration takes effect on the next touch attach / GUI restart, RAM only.
        (RUN / 'touch-transform').write_text(message['value'])
        return {'transform': message['value'], 'requires_gui_restart': True}
    with OP_LOCK:
        if op == 'proxy':
            return configure_proxy(message['value'])
        if op in ('join', 'probe') and 'proxy' in message:
            configure_proxy(message['proxy'])
        if op == 'scan':
            results = wpa().scan()
            STATE['network'] = f'{len(results)} network(s) found'
            event('wifi-scan-completed')
            # Network names are for this RAM UI/USB response only; never log or upload them.
            return {'networks': results}
        if op == 'join':
            STATE['network'] = 'joining'
            wpa().join(message['ssid'], message['password'])
            result = network_status()
            if not result['associated'] or not result.get('ip'):
                raise NetworkFailure('wifi-dhcp-failed')
            STATE['network'] = 'associated; IP acquired'
            event('wifi-joined-dhcp')
            return result if local else {k: bool(v) for k, v in result.items()}
        try:
            result = https_probe()
        except subprocess.TimeoutExpired:
            raise NetworkFailure('update-source-timeout') from None
        STATE['network'] = ('Release feed HTTPS verified via proxy' if result['proxy_enabled']
                            else 'Release feed HTTPS verified directly')
        event('update-source-verified')
        return result


def safe_reply(message, local=False):
    try:
        return {'ok': True, 'result': dispatch(message, local)}
    except NetworkFailure as exc:
        STATE['network'] = str(exc)
        event(str(exc))
        return {'ok': False, 'error': str(exc)}
    except Exception as exc:
        # Never emit exception messages: they can contain SSIDs, addresses or credentials.
        code = type(exc).__name__
        event('operation-failed-' + code)
        return {'ok': False, 'error': code}


def usb_worker():
    """Start before optional touch/Wi-Fi modules. Retry when Type-C/UDC arrives."""
    g = Path('/sys/kernel/config/usb_gadget/sheng_diag')
    configured = False
    while True:
        try:
            udcs = list(Path('/sys/class/udc').glob('*'))
            if not udcs:
                STATE['usb'] = 'UDC missing; waiting (not enumerated)'
                time.sleep(1)
                continue
            if not configured:
                g.mkdir(parents=True, exist_ok=True)
                # Linux Foundation composite gadget identity, fixed non-device serial.
                for name, value in {'idVendor': '0x1d6b', 'idProduct': '0x0104'}.items():
                    (g / name).write_text(value)
                for name in ('strings/0x409', 'configs/c.1/strings/0x409', 'functions/acm.GS0'):
                    (g / name).mkdir(parents=True, exist_ok=True)
                (g / 'strings/0x409/serialnumber').write_text('sheng-ram-diag')
                (g / 'strings/0x409/product').write_text('sheng RAM diagnostic')
                (g / 'strings/0x409/manufacturer').write_text('Linux RAM diagnostics')
                (g / 'configs/c.1/strings/0x409/configuration').write_text('CDC ACM diagnostic')
                (g / 'configs/c.1/MaxPower').write_text('100')
                (g / 'configs/c.1/acm.GS0').symlink_to(g / 'functions/acm.GS0')
                # Give UCSI orientation/role setup up to 15 seconds before binding.
                for _ in range(15):
                    if Path('/sys/class/typec/port0-partner').exists():
                        break
                    time.sleep(1)
                (g / 'UDC').write_text(udcs[0].name)
                configured = True
            STATE['usb'] = 'gadget bound; host enumeration unverified'
            import termios
            with open('/dev/ttyGS0', 'r+b', buffering=0) as channel:
                attrs = termios.tcgetattr(channel)
                attrs[0] = attrs[1] = attrs[3] = 0
                attrs[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
                attrs[6][termios.VMIN], attrs[6][termios.VTIME] = 1, 0
                termios.tcsetattr(channel, termios.TCSANOW, attrs)
                buf = bytearray()
                while True:
                    c = channel.read(1)
                    if not c:
                        break
                    if c == b'\n':
                        try:
                            message = json.loads(buf)
                        except (ValueError, UnicodeError):
                            message = None
                        buf.clear()
                        channel.write(json.dumps(safe_reply(message), ensure_ascii=True).encode() + b'\n')
                    elif len(buf) < 4096:
                        buf += c
                    else:
                        buf.clear()
        except Exception:
            STATE['usb'] = 'USB setup/channel failure; retrying'
            time.sleep(2)


def gui_worker():
    while not Path('/dev/fb0').exists():
        time.sleep(1)
    storage_ok()
    env = dict(os.environ)
    env['ERHAI_UI_TOUCH'] = (RUN / 'touch-transform').read_text() if (RUN / 'touch-transform').exists() else ''
    while True:
        env['ERHAI_UI_TOUCH'] = (RUN / 'touch-transform').read_text() if (RUN / 'touch-transform').exists() else ''
        restart = False
        with open(RUN / 'ui.log', 'w') as err:
            ui = subprocess.Popen(['/usr/bin/sheng-diag-ui', '--lang', 'zh', '--font', '/usr/share/sheng-diag/NotoSansCJKsc-Regular.otf'],
                                  stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=err, text=True, env=env)
            def update(value):
                ui.stdin.write(json.dumps(value, ensure_ascii=False) + '\n')
                ui.stdin.flush()
            try:
                update({'status': summary(), 'ui': gui_private_state()})
                for line in ui.stdout:
                    if len(line) > 4096:
                        continue
                    try:
                        msg = json.loads(line)
                        reply = safe_reply(msg, True)
                        # Draft acknowledgements must not echo stale text over a
                        # user who has already typed the next character.
                        update({'status': summary(), **reply})
                        if msg.get('op') == 'transform' and reply['ok']:
                            restart = True
                            break
                    except (ValueError, BrokenPipeError):
                        continue
            finally:
                if ui.poll() is None:
                    ui.terminate()
                try:
                    ui.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    ui.kill()
                    ui.wait()
        if not restart:
            return


def reap_owned():
    # Never waitpid(-1): subprocess.run/Popen owners must retain their own statuses.
    if WPA is not None:
        WPA.process.poll()


def mount_virtuals():
    libc = ctypes.CDLL(None, use_errno=True)
    for source, target, kind, options in [
        ('proc', '/proc', 'proc', ''), ('sysfs', '/sys', 'sysfs', ''),
        ('devtmpfs', '/dev', 'devtmpfs', 'mode=0755'),
        ('tmpfs', '/run', 'tmpfs', 'mode=0755,size=96m'),
        ('tmpfs', '/tmp', 'tmpfs', 'mode=1777,size=16m'),
        ('configfs', '/sys/kernel/config', 'configfs', '')]:
        Path(target).mkdir(parents=True, exist_ok=True)
        if libc.mount(source.encode(), target.encode(), kind.encode(), 0, options.encode()) != 0:
            raise OSError(ctypes.get_errno(), 'virtual filesystem mount failed')


def main():
    global BUILD_EPOCH
    os.umask(0o077)
    os.environ.update(PATH='/bin:/usr/bin:/usr/sbin', HOME='/run', TZ='Asia/Shanghai',
                      PYTHONDONTWRITEBYTECODE='1', LC_ALL='C.UTF-8')
    time.tzset()
    mount_virtuals()
    RUN.mkdir()
    (RUN / 'events.jsonl').touch()
    BUILD_EPOCH = int(Path('/etc/sheng-build-epoch').read_text())
    if time.time() < BUILD_EPOCH:
        time.clock_settime(time.CLOCK_REALTIME, BUILD_EPOCH)
    STATE['clock'] = 'fresh build epoch fallback; TLS verification enabled'
    threading.Thread(target=storage_guard, daemon=True).start()
    # Control listener starts first, independent of optional display/radio startup.
    threading.Thread(target=usb_worker, daemon=True).start()
    event('usb-worker-started')
    for name in ('qrtr', 'qrtr-smd', 'qcom_pd_mapper', 'qcom_q6v5_pas', 'spi-geni-qcom', 'nt36532e_ts', 'pwrseq-qcom-wcn',
                 'pci-pwrctrl-pwrseq', 'qrtr', 'qrtr-mhi', 'ath12k', 'ath12k_wifi7'):
        try:
            run(['/bin/modprobe', name], timeout=20)
            event('module-loaded-' + name)
        except (subprocess.SubprocessError, OSError):
            event('module-failed-' + name)
    # Preserve read-only state through asynchronous internal UFS discovery.
    for _ in range(30):
        protect_storage()
        time.sleep(1)
    threading.Thread(target=gui_worker, daemon=True).start()
    event('optional-gui-started')
    while True:
        # Foreground children have explicit owners; no shell/getty/daemonized helpers.
        reap_owned()
        time.sleep(1)


if __name__ == '__main__':
    main()
