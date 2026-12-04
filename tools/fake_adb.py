#!/usr/bin/env python3
"""A pretend Android phone for the ADB app (apps/adb): ADB over TCP and fastboot
over TCP, to try the app without a real phone.

    tools/fake_adb.py [--port 5555] [--fb-port 5554] [--root DIR]
                      [--accept-after 3] [--no-auth] [--keys FILE]

ADB (the protocol adbd speaks on port 5555 after `adb tcpip`):
  - CNXN and AUTH as a real phone: a token, the host's signature checked
    against the keys it accepted before (RSA, PKCS#1 v1.5 over the token
    as a SHA-1 digest), and when it does not know the key, the public key
    in Android's RSAPublicKey layout (its n0inv and R^2 checked too), "the
    user" accepting it after --accept-after seconds (-1: never). The
    accepted keys go to --keys, so the second connection is silent, as on
    a phone that ticked "Always allow".
  - shell:<command>, a small shell of its own (getprop, dumpsys battery,
    df, ip, wm, uptime, pm, ls, cat, rm, mkdir, echo, screencap, logcat)
    with ; and && between commands; shell: with no command is an
    interactive one that echoes what is typed, as a pty does.
  - shell:logcat -v threadtime ...: a backlog and then a line every few
    tenths of a second, of every level.
  - exec:screencap -p: a PNG of a made-up home screen.
  - sync: STAT, LIST, RECV, SEND and QUIT over --root (a temporary folder
    with a phone's usual folders and a few files if not given).
  - reboot:, reboot:recovery, reboot:bootloader (the connection drops; the
    bootloader one makes the fastboot side answer) and tcpip:5555.
  Flow control as adbd: one WRTE per stream until its OKAY.

fastboot over TCP (port 5554, `fastboot -s tcp:host`): "FB01" both ways,
then every packet with its length in 8 bytes big-endian. getvar (all and
one by one), download, flash, erase, flashing unlock/lock (2 s "on the
phone"), oem unlock/lock, reboot, reboot-bootloader, reboot-recovery.

Everything is made up: the phone is a "Lince 5" by "Fabrica Austral".
"""
import argparse
import base64
import hashlib
import os
import random
import socket
import struct
import tempfile
import threading
import time
import zlib

A_SYNC, A_CNXN, A_OPEN, A_OKAY = 0x434e5953, 0x4e584e43, 0x4e45504f, 0x59414b4f
A_CLSE, A_WRTE, A_AUTH = 0x45534c43, 0x45545257, 0x48545541
NAMES = {A_CNXN: 'CNXN', A_OPEN: 'OPEN', A_OKAY: 'OKAY', A_CLSE: 'CLSE', A_WRTE: 'WRTE', A_AUTH: 'AUTH'}
MAXDATA = 256 * 1024

PROPS = {
    'ro.product.manufacturer': 'Fabrica Austral',
    'ro.product.brand': 'austral',
    'ro.product.model': 'Lince 5',
    'ro.product.device': 'lince',
    'ro.product.name': 'lince_ar',
    'ro.build.version.release': '14',
    'ro.build.version.sdk': '34',
    'ro.build.version.security_patch': '2026-10-05',
    'ro.build.display.id': 'LNC5.261005.001',
    'ro.serialno': 'LNC5A0000042',
    'ro.boot.serialno': 'LNC5A0000042',
    'ro.product.cpu.abi': 'arm64-v8a',
    'ro.hardware': 'lince',
    'ro.debuggable': '0',
    'persist.sys.locale': 'es-AR',
    'persist.sys.timezone': 'America/Argentina/Buenos_Aires',
    'sys.boot_completed': '1',
}
USER_PKGS = ['ar.austral.notas', 'ar.austral.clima', 'org.ejemplo.linterna', 'org.ejemplo.metronomo',
             'com.ejemplo.colectivos', 'com.ejemplo.lector', 'net.ejemplo.podcasts']
SYS_PKGS = ['android', 'com.android.settings', 'com.android.systemui', 'com.android.phone', 'com.android.shell',
            'com.android.providers.media', 'ar.austral.launcher', 'ar.austral.camara', 'ar.austral.galeria']
TAGS = ['ActivityManager', 'WifiService', 'BatteryService', 'chatty', 'AudioFlinger', 'PackageManager',
        'NotasApp', 'ClimaSync', 'SurfaceFlinger', 'ConnectivityService', 'Linterna', 'GnssLocation']
MSGS = {
    'V': ['scheduling frame {n}', 'touch at {x},{y}', 'heartbeat {n}'],
    'D': ['sync finished in {ms} ms', 'cache hit for key {n}', 'refresh rate 120 Hz', 'binder call took {ms} ms'],
    'I': ['Start proc {n}:ar.austral.notas/u0a{x} for activity', 'Wi-Fi RSSI -{x} dBm', 'level {x}%, plugged USB',
          'Displayed ar.austral.clima/.Principal: +{ms}ms', 'GC freed {n}KB, 40% free'],
    'W': ['Slow operation: {ms}ms so far', 'Request rate limited, retry in {x} s', 'No network for {x} s'],
    'E': ['Failed to open /data/misc/notas/{n}.db: No such file', 'Connection refused by 10.20.30.{x}:443',
          'FATAL EXCEPTION: main (simulated)'],
    'F': ['assertion failed: frame {n} (simulated)'],
}


def log(*a):
    print(time.strftime('%H:%M:%S'), *a, flush=True)


# ---------------------------------------------------------------- RSA

SHA1_INFO = bytes.fromhex('3021300906052b0e03021a05000414')


def parse_pubkey(text):
    b64 = text.split(b'\0')[0].split(b' ')[0]
    name = text.split(b'\0')[0][len(b64) + 1:].decode(errors='replace')
    blob = base64.b64decode(b64)
    words, n0inv = struct.unpack('<II', blob[:8])
    n = int.from_bytes(blob[8:8 + 4 * words], 'little')
    rr = int.from_bytes(blob[8 + 4 * words:8 + 8 * words], 'little')
    e = struct.unpack('<I', blob[8 + 8 * words:12 + 8 * words])[0]
    problems = []
    if (n0inv * n) % 2 ** 32 != 2 ** 32 - 1:
        problems.append('n0inv is wrong')
    if rr != pow(2, 64 * words, n):
        problems.append('R^2 mod n is wrong')
    if n.bit_length() != 32 * words:
        problems.append('n has %d bits' % n.bit_length())
    fp = ':'.join('%02X' % c for c in hashlib.md5(blob).digest())
    return {'n': n, 'e': e, 'name': name, 'fp': fp, 'problems': problems, 'b64': b64.decode()}


def verify(key, token, sig):
    k = (key['n'].bit_length() + 7) // 8
    if len(sig) != k:
        return False
    em = pow(int.from_bytes(sig, 'big'), key['e'], key['n']).to_bytes(k, 'big')
    want = b'\x00\x01' + b'\xff' * (k - 3 - len(SHA1_INFO) - len(token)) + b'\x00' + SHA1_INFO + token
    return em == want


# ---------------------------------------------------------------- a PNG

def png(w, h, rows):
    raw = b''.join(b'\x00' + r for r in rows)

    def chunk(t, d):
        return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress(raw, 6)) + chunk(b'IEND', b''))


def home_screen(w=540, h=1200):
    """A made-up home screen: a wallpaper, the time in seven segments, rows
    of rounded icons and a dock."""
    t = time.localtime()
    rnd = random.Random(7)
    px = bytearray(w * h * 3)
    for y in range(h):
        g = 40 + y * 80 // h
        line = bytearray()
        for x in range(0, w, 4):
            c = (20 + x * 40 // w, g, 90 + (x + y) * 60 // (w + h))
            line += bytes(c) * 4
        px[y * w * 3:(y + 1) * w * 3] = line[:w * 3]

    def rect(x0, y0, rw, rh, col, r=0):
        for y in range(max(0, y0), min(h, y0 + rh)):
            dy = min(y - y0, y0 + rh - 1 - y)
            inset = max(0, r - dy) if dy < r else 0
            xa, xb = max(0, x0 + inset), min(w, x0 + rw - inset)
            if xb > xa:
                px[(y * w + xa) * 3:(y * w + xb) * 3] = bytes(col) * (xb - xa)
    rect(0, 0, w, 36, (0, 0, 0))
    colors = [(66, 133, 244), (52, 168, 83), (251, 188, 5), (234, 67, 53), (171, 71, 188), (0, 172, 193),
              (255, 112, 67), (124, 179, 66), (92, 107, 192), (236, 64, 122)]
    for r in range(5):
        for c in range(4):
            rect(60 + c * 120, 300 + r * 150, 84, 84, colors[rnd.randrange(len(colors))], 18)
    rect(30, h - 180, w - 60, 130, (255, 255, 255), 30)
    for c in range(4):
        rect(60 + c * 120, h - 157, 84, 84, colors[(c * 3) % len(colors)], 18)
    seg = {'0': 'abcdef', '1': 'bc', '2': 'abdeg', '3': 'abcdg', '4': 'bcfg', '5': 'acdfg', '6': 'acdefg',
           '7': 'abc', '8': 'abcdefg', '9': 'abcdfg'}
    white = (255, 255, 255)
    for i, d in enumerate('%02d%02d' % (t.tm_hour, t.tm_min)):
        ox, oy = 120 + i * 80 + (30 if i >= 2 else 0), 110
        on = seg[d]
        if 'a' in on: rect(ox, oy, 56, 10, white)
        if 'g' in on: rect(ox, oy + 55, 56, 10, white)
        if 'd' in on: rect(ox, oy + 110, 56, 10, white)
        if 'f' in on: rect(ox, oy, 10, 65, white)
        if 'b' in on: rect(ox + 46, oy, 10, 65, white)
        if 'e' in on: rect(ox, oy + 55, 10, 65, white)
        if 'c' in on: rect(ox + 46, oy + 55, 10, 65, white)
    rect(265, 140, 10, 10, white)
    rect(265, 190, 10, 10, white)
    rect(w - 70, 12, 44, 14, white, 3)
    return png(w, h, [bytes(px[y * w * 3:(y + 1) * w * 3]) for y in range(h)])


# ---------------------------------------------------------------- the phone's files

def make_root(root):
    def put(path, data):
        p = os.path.join(root, path.lstrip('/'))
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, 'wb') as f:
            f.write(data)
    em = '/storage/emulated/0'
    for d in ['DCIM/Camera', 'Download', 'Music', 'Pictures/Screenshots', 'Documents', 'Android/data', 'Movies',
              'Alarms', 'Notifications', 'Ringtones']:
        os.makedirs(os.path.join(root, em.lstrip('/'), d), exist_ok=True)
    for d in ['data/local/tmp', 'system/app', 'system/bin', 'vendor', 'proc', 'dev', 'etc']:
        os.makedirs(os.path.join(root, d), exist_ok=True)
    rnd = random.Random(3)
    for i in range(1, 7):
        put(em + '/DCIM/Camera/IMG_2026110%d_1%02d212.jpg' % (i % 9, i), bytes(rnd.randrange(256) for _ in range(30000 + i * 7000)))
    put(em + '/Download/lista-del-super.txt', 'yerba\nleche\npan\nfideos\ntomates\n'.encode())
    put(em + '/Download/manual-termotanque.pdf', b'%PDF-1.4\n' + bytes(rnd.randrange(256) for _ in range(90000)))
    put(em + '/Documents/notas.txt', 'Llamar al plomero el martes.\nComprar pilas AA.\n'.encode())
    put(em + '/Music/grabacion-ensayo.m4a', bytes(rnd.randrange(256) for _ in range(250000)))
    put('/system/build.prop', ''.join('%s=%s\n' % kv for kv in PROPS.items()).encode())
    put('/etc/hosts', b'127.0.0.1 localhost\n::1 ip6-localhost\n')
    if not os.path.lexists(os.path.join(root, 'sdcard')):
        os.symlink('storage/emulated/0', os.path.join(root, 'sdcard'))


class Phone:
    def __init__(self, args):
        self.args = args
        self.root = args.root
        self.user_pkgs = list(USER_PKGS)
        self.unlocked = False
        self.bootloader = False         # after reboot:bootloader
        self.partitions = {}
        self.keys = []
        if args.keys and os.path.exists(args.keys):
            for line in open(args.keys, 'rb'):
                if line.strip():
                    self.keys.append(parse_pubkey(line.strip()))

    def path(self, p):
        """a phone path into the root, following links inside it"""
        p = '/' + p.strip('/')
        real = os.path.realpath(os.path.join(self.root, p.lstrip('/')))
        rootr = os.path.realpath(self.root)
        if not (real == rootr or real.startswith(rootr + os.sep)):
            return None
        return real


# ---------------------------------------------------------------- the shell

def shell_split(line):
    """words with '' and "" quotes, enough for what the app sends"""
    out, cur, q, i, has = [], '', None, 0, False
    while i < len(line):
        c = line[i]
        if q:
            if c == q:
                q = None
            elif c == '\\' and q == '"' and i + 1 < len(line):
                i += 1
                cur += line[i]
            else:
                cur += c
        elif c in '\'"':
            q, has = c, True
        elif c == '\\' and i + 1 < len(line):
            i += 1
            cur += line[i]
            has = True
        elif c in ' \t':
            if cur or has:
                out.append(cur)
            cur, has = '', False
        else:
            cur += c
        i += 1
    if cur or has:
        out.append(cur)
    return out


def split_cmds(line):
    """; and && outside quotes: [(op, text)]"""
    parts, cur, q, i = [], '', None, 0
    op = ';'
    while i < len(line):
        c = line[i]
        if q:
            cur += c
            if c == q:
                q = None
        elif c in '\'"':
            q = c
            cur += c
        elif c == ';':
            parts.append((op, cur))
            cur, op = '', ';'
        elif line.startswith('&&', i):
            parts.append((op, cur))
            cur, op = '', '&&'
            i += 1
        elif line.startswith('||', i):
            parts.append((op, cur))
            cur, op = '', '||'
            i += 1
        else:
            cur += c
        i += 1
    parts.append((op, cur))
    return [(o, t.strip()) for o, t in parts if t.strip()]


class Shell:
    def __init__(self, phone):
        self.phone = phone
        self.cwd = '/'

    def run_line(self, line):
        """(output, ok) of a whole line"""
        out, ok = '', True
        for op, cmd in split_cmds(line):
            if op == '&&' and not ok:
                continue
            if op == '||' and ok:
                continue
            o, ok = self.run(cmd)
            out += o
        return out, ok

    def run(self, cmd):
        quiet = False
        for r in ('2>/dev/null', '2>&1', '>/dev/null'):
            if r in cmd:
                quiet = quiet or r == '>/dev/null'
                cmd = cmd.replace(r, '')
        w = shell_split(cmd)
        if not w:
            return '', True
        out, ok = self.cmd(w[0], w[1:])
        return ('' if quiet else out), ok

    def resolve(self, p):
        return p if p.startswith('/') else os.path.normpath(os.path.join(self.cwd, p))

    def cmd(self, c, a):
        ph = self.phone
        if c == 'getprop':
            if a:
                return PROPS.get(a[0], '') + '\n', True
            return ''.join('[%s]: [%s]\n' % kv for kv in sorted(PROPS.items())), True
        if c == 'echo':
            return ' '.join(a) + '\n', True
        if c == 'dumpsys' and a[:1] == ['battery']:
            lvl = 60 + int(time.time() / 60) % 40
            return ('Current Battery Service state:\n  AC powered: false\n  USB powered: true\n'
                    '  Wireless powered: false\n  Max charging current: 500000\n  status: 2\n  health: 2\n'
                    '  present: true\n  level: %d\n  scale: 100\n  voltage: %d\n  temperature: %d\n'
                    '  technology: Li-ion\n' % (lvl, 3900 + lvl * 3, 284 + lvl % 7)), True
        if c == 'df':
            return ('Filesystem       1K-blocks     Used Available Use%% Mounted on\n'
                    '/dev/block/dm-48 %d %d %d  %d%% /data\n' % (115658880, 48230112, 67297344, 42)), True
        if c == 'ip':
            return ('1: lo    inet 127.0.0.1/8 scope host lo\\       valid_lft forever preferred_lft forever\n'
                    '30: wlan0    inet 10.20.30.57/24 brd 10.20.30.255 scope global wlan0\\       valid_lft 85000sec\n'), True
        if c == 'wm':
            if a[:1] == ['size']:
                return 'Physical size: 1080x2400\n', True
            if a[:1] == ['density']:
                return 'Physical density: 420\n', True
        if c == 'uptime':
            return ' 14:02:11 up 3 days,  4:17,  0 users,  load average: 1.12, 0.98, 0.87\n', True
        if c == 'id':
            return 'uid=2000(shell) gid=2000(shell) groups=2000(shell),1004(input),1007(log),3003(inet)\n', True
        if c == 'whoami':
            return 'shell\n', True
        if c == 'pwd':
            return self.cwd + '\n', True
        if c == 'cd':
            p = self.resolve(a[0] if a else '/sdcard')
            real = ph.path(p)
            if real and os.path.isdir(real):
                self.cwd = p
                return '', True
            return '/system/bin/sh: cd: %s: No such file or directory\n' % p, False
        if c == 'ls':
            flags = [x for x in a if x.startswith('-')]
            paths = [x for x in a if not x.startswith('-')] or [self.cwd]
            out = ''
            for p in paths:
                real = ph.path(self.resolve(p))
                if not real or not os.path.exists(real):
                    out += 'ls: %s: No such file or directory\n' % p
                    continue
                names = sorted(os.listdir(real)) if os.path.isdir(real) else [os.path.basename(real)]
                if '-l' in flags or '-la' in flags or '-al' in flags:
                    for n in names:
                        st = os.lstat(os.path.join(real, n)) if os.path.isdir(real) else os.lstat(real)
                        kind = 'd' if os.path.isdir(os.path.join(real, n)) else '-'
                        out += '%srwxrwx--x 2 root sdcard_rw %8d 2026-11-30 12:00 %s\n' % (kind, st.st_size, n)
                else:
                    out += '\n'.join(names) + ('\n' if names else '')
            return out, True
        if c == 'cat':
            out = ''
            for p in a:
                real = ph.path(self.resolve(p))
                if real and os.path.isfile(real):
                    out += open(real, 'rb').read().decode(errors='replace')
                else:
                    return out + 'cat: %s: No such file or directory\n' % p, False
            return out, True
        if c == 'rm':
            ok = True
            for p in [x for x in a if not x.startswith('-')]:
                real = ph.path(self.resolve(p))
                if not real or not os.path.lexists(real):
                    if '-f' not in a and '-rf' not in a:
                        return 'rm: %s: No such file or directory\n' % p, False
                    continue
                if os.path.isdir(real) and not os.path.islink(real):
                    if '-r' not in a and '-rf' not in a:
                        return 'rm: %s: is a directory\n' % p, False
                    import shutil
                    shutil.rmtree(real)
                else:
                    os.remove(real)
            return '', ok
        if c == 'mkdir':
            for p in [x for x in a if not x.startswith('-')]:
                real = ph.path(self.resolve(p))
                if real:
                    os.makedirs(real, exist_ok=True)
            return '', True
        if c == 'screencap':
            p = [x for x in a if not x.startswith('-')]
            if p:
                real = ph.path(self.resolve(p[0]))
                with open(real, 'wb') as f:
                    f.write(home_screen())
                return '', True
            return '(binary on stdout: use exec:)\n', True
        if c == 'pm':
            return self.pm(a)
        if c == 'input':
            log('input', ' '.join(a))
            return '', True
        if c == 'am' and a[:1] == ['force-stop']:
            log('force-stop', a[1:])
            return '', True
        if c == 'monkey':
            p = a[a.index('-p') + 1] if '-p' in a else ''
            if p not in ph.user_pkgs and p not in SYS_PKGS:
                return '** No activities found to run, monkey aborted.\n', False
            log('launching', p)
            return 'Events injected: 1\n## Network stats: elapsed time=12ms\n', True
        if c in ('true', ':'):
            return '', True
        if c == 'false':
            return '', False
        if c == 'date':
            return time.strftime('%a %b %d %H:%M:%S %Z %Y') + '\n', True
        if c == 'exit':
            return '', True
        return '/system/bin/sh: %s: inaccessible or not found\n' % c, False

    def pm(self, a):
        ph = self.phone
        if a[:2] == ['list', 'packages']:
            if '-3' in a:
                pk = ph.user_pkgs
            elif '-s' in a:
                pk = SYS_PKGS
            else:
                pk = SYS_PKGS + ph.user_pkgs
            return ''.join('package:%s\n' % p for p in sorted(pk)), True
        if a[:1] == ['uninstall'] and len(a) > 1:
            if a[-1] in ph.user_pkgs:
                ph.user_pkgs.remove(a[-1])
                return 'Success\n', True
            if a[-1] in SYS_PKGS:
                return 'Failure [DELETE_FAILED_INTERNAL_ERROR]\n', False
            return 'Failure [DELETE_FAILED_INTERNAL_ERROR]\n', False
        if a[:1] == ['install']:
            p = [x for x in a[1:] if not x.startswith('-')]
            real = ph.path(p[-1]) if p else None
            if not real or not os.path.isfile(real):
                return 'Failure [INSTALL_FAILED_INVALID_URI]\n', False
            data = open(real, 'rb').read(4)
            if data != b'PK\x03\x04':
                return 'Failure [INSTALL_PARSE_FAILED_NOT_APK: Failed to parse /data/app/vmdl.tmp/base.apk]\n', False
            time.sleep(1.5)
            name = 'org.ejemplo.' + ''.join(ch for ch in os.path.basename(real).split('.')[0].lower() if ch.isalnum())
            if name.endswith("p4osadb"):
                name = 'org.ejemplo.instalada'
            if name not in ph.user_pkgs:
                ph.user_pkgs.append(name)
            return 'Performing Streamed Install\nSuccess\n', True
        return 'Unknown command: %s\n' % (a[0] if a else ''), False


# ---------------------------------------------------------------- ADB

class Stream:
    def __init__(self, conn, local, remote):
        self.conn, self.local, self.remote = conn, local, remote
        self.out = bytearray()
        self.acked = True
        self.closed = False

    def send(self, data):
        with self.conn.lock:
            self.out += data
        self.conn.kick()

    def close(self):
        self.closed = True
        self.conn.kick()

    def on_data(self, data):
        pass

    def on_close(self):
        pass


class ShellStream(Stream):
    def __init__(self, conn, local, remote, cmd):
        super().__init__(conn, local, remote)
        self.sh = Shell(conn.phone)
        self.line = ''
        self.interactive = not cmd.strip()
        self.stop = False
        w = shell_split(cmd)
        if w[:1] == ['logcat']:
            threading.Thread(target=self.logcat, args=(w[1:],), daemon=True).start()
        elif self.interactive:
            self.send(b'lince:/ $ ')
        else:
            out, _ = self.sh.run_line(cmd)
            self.send(out.encode())
            self.close()

    def prompt(self):
        return ('lince:%s $ ' % (self.sh.cwd if self.sh.cwd != '/storage/emulated/0' else '/sdcard')).encode()

    def on_data(self, data):
        if not self.interactive:
            return
        for ch in data.decode(errors='replace'):
            if ch == '\x03':
                self.line = ''
                self.send(b'^C\r\n' + self.prompt())
            elif ch in '\r\n':
                self.send(b'\r\n')
                line, self.line = self.line, ''
                if line.strip() == 'exit':
                    self.close()
                    return
                if line.strip().startswith('logcat'):
                    self.send(b'(the fake shell has no logcat here: use the Logcat tab)\r\n')
                else:
                    out, _ = self.sh.run_line(line)
                    self.send(out.replace('\n', '\r\n').encode())
                self.send(self.prompt())
            elif ch in '\x7f\b':
                if self.line:
                    self.line = self.line[:-1]
                    self.send(b'\b \b')
            elif ch == '\t':
                pass
            else:
                self.line += ch
                self.send(ch.encode())

    def logcat(self, args):
        rnd = random.Random()
        n = 0
        backlog = 300
        if '-T' in args:
            try:
                backlog = int(args[args.index('-T') + 1])
            except (ValueError, IndexError):
                pass
        if '-d' in args:
            backlog = 200

        def line():
            nonlocal n
            n += 1
            lvl = rnd.choices('VDIWEF', [10, 30, 40, 12, 7, 1])[0]
            tag = rnd.choice(TAGS)
            msg = rnd.choice(MSGS[lvl]).format(n=n, x=rnd.randrange(1, 99), y=rnd.randrange(1, 2400),
                                               ms=rnd.randrange(2, 900))
            t = time.time()
            stamp = time.strftime('%m-%d %H:%M:%S', time.localtime(t)) + '.%03d' % int((t % 1) * 1000)
            pid = 1000 + hash(tag) % 9000
            return '%s %5d %5d %s %-8s: %s\n' % (stamp, pid, pid + rnd.randrange(0, 30), lvl, tag, msg)
        self.send(b'--------- beginning of main\n' + ''.join(line() for _ in range(backlog)).encode())
        if '-d' in args:
            self.close()
            return
        while not self.stop and not self.closed and self.conn.alive:
            time.sleep(rnd.choice([0.05, 0.1, 0.2, 0.4, 0.8]))
            burst = rnd.choice([1, 1, 1, 2, 3, 6])
            self.send(''.join(line() for _ in range(burst)).encode())

    def on_close(self):
        self.stop = True


class ExecStream(Stream):
    def __init__(self, conn, local, remote, cmd):
        super().__init__(conn, local, remote)
        w = shell_split(cmd)
        if w[:1] == ['screencap']:
            data = home_screen()
            log('screencap: %d bytes' % len(data))
            self.send(data)
        else:
            out, _ = Shell(conn.phone).run_line(cmd)
            self.send(out.encode())
        self.close()


class SyncStream(Stream):
    def __init__(self, conn, local, remote):
        super().__init__(conn, local, remote)
        self.buf = bytearray()
        self.recv_to = None       # an open SEND: [file, path, mode]

    def on_data(self, data):
        self.buf += data
        while True:
            if self.recv_to:
                if len(self.buf) < 8:
                    return
                tag, n = bytes(self.buf[:4]), struct.unpack('<I', self.buf[4:8])[0]
                if tag == b'DATA':
                    if len(self.buf) < 8 + n:
                        return
                    self.recv_to[0].write(self.buf[8:8 + n])
                    del self.buf[:8 + n]
                elif tag == b'DONE':
                    del self.buf[:8]
                    f, path, _ = self.recv_to
                    f.close()
                    self.recv_to = None
                    log('sync: received %s (%d bytes)' % (path, os.path.getsize(self.conn.phone.path(path))))
                    self.send(b'OKAY' + struct.pack('<I', 0))
                else:
                    self.fail('bad SEND data')
                    return
                continue
            if len(self.buf) < 8:
                return
            tag, n = bytes(self.buf[:4]), struct.unpack('<I', self.buf[4:8])[0]
            if len(self.buf) < 8 + n:
                return
            arg = bytes(self.buf[8:8 + n]).decode(errors='replace')
            del self.buf[:8 + n]
            self.request(tag, arg)

    def fail(self, msg):
        self.send(b'FAIL' + struct.pack('<I', len(msg)) + msg.encode())

    def request(self, tag, arg):
        ph = self.conn.phone
        if tag == b'STAT':
            real = ph.path(arg)
            if real and os.path.exists(real):
                st = os.stat(real)
                mode = (0o40771 if os.path.isdir(real) else 0o100660)
                if os.path.islink(os.path.join(ph.root, arg.strip('/'))):
                    mode = 0o120777
                self.send(b'STAT' + struct.pack('<III', mode, st.st_size, int(st.st_mtime)))
            else:
                self.send(b'STAT' + struct.pack('<III', 0, 0, 0))
        elif tag == b'LIST':
            real = ph.path(arg)
            out = bytearray()
            if real and os.path.isdir(real):
                for name in ['.', '..'] + sorted(os.listdir(real)):
                    p = os.path.join(real, name)
                    st = os.lstat(p)
                    mode = 0o120777 if os.path.islink(p) else 0o40771 if os.path.isdir(p) else 0o100660
                    nb = name.encode()
                    out += b'DENT' + struct.pack('<IIII', mode, st.st_size, int(st.st_mtime), len(nb)) + nb
            out += b'DONE' + struct.pack('<IIII', 0, 0, 0, 0)
            self.send(bytes(out))
        elif tag == b'RECV':
            real = ph.path(arg)
            if not real or not os.path.isfile(real):
                self.fail('open failed: No such file or directory')
                return
            data = open(real, 'rb').read()
            log('sync: sending %s (%d bytes)' % (arg, len(data)))
            out = bytearray()
            for i in range(0, len(data), 64 * 1024):
                piece = data[i:i + 64 * 1024]
                out += b'DATA' + struct.pack('<I', len(piece)) + piece
            out += b'DONE' + struct.pack('<I', 0)
            self.send(bytes(out))
        elif tag == b'SEND':
            path, _, mode = arg.rpartition(',')
            real = ph.path(path)
            if not real or not os.path.isdir(os.path.dirname(real)):
                self.fail('secure_mkdirs failed: No such file or directory')
                return
            self.recv_to = [open(real, 'wb'), path, mode]
        elif tag == b'QUIT':
            self.close()
        else:
            self.fail('unknown request')


class Conn:
    def __init__(self, phone, sock, addr):
        self.phone, self.sock, self.addr = phone, sock, addr
        self.lock = threading.RLock()
        self.wake = threading.Event()
        self.streams = {}
        self.next_id = 1
        self.alive = True
        self.online = False
        self.token = None
        self.maxdata = 4096

    def send_msg(self, cmd, a0, a1, data=b''):
        hdr = struct.pack('<6I', cmd, a0, a1, len(data), sum(data) & 0xffffffff, cmd ^ 0xffffffff)
        with self.lock:
            self.sock.sendall(hdr + data)

    def kick(self):
        self.wake.set()

    def pump(self):
        """sends what the streams have, one WRTE each until its OKAY"""
        while self.alive:
            self.wake.wait(0.2)
            self.wake.clear()
            try:
                with self.lock:
                    for s in list(self.streams.values()):
                        if s.out and s.acked:
                            piece = bytes(s.out[:self.maxdata])
                            del s.out[:len(piece)]
                            s.acked = False
                            self.send_msg(A_WRTE, s.local, s.remote, piece)
                        if s.closed and not s.out and s.acked:
                            self.send_msg(A_CLSE, s.local, s.remote)
                            del self.streams[s.local]
                            s.on_close()
            except OSError:
                self.alive = False

    def new_token(self):
        self.token = os.urandom(20)
        self.send_msg(A_AUTH, 1, 0, self.token)

    def connect_ok(self):
        self.online = True
        banner = ('device::' + ';'.join('%s=%s' % (k, PROPS[k]) for k in
                  ('ro.product.name', 'ro.product.model', 'ro.product.device')) + ';features=cmd,stat_v2,ls_v2')
        self.send_msg(A_CNXN, 0x01000001, MAXDATA, banner.encode())
        log('online with', self.addr)

    def run(self):
        threading.Thread(target=self.pump, daemon=True).start()
        buf = b''
        try:
            while self.alive:
                d = self.sock.recv(65536)
                if not d:
                    break
                buf += d
                while len(buf) >= 24:
                    cmd, a0, a1, n, _, magic = struct.unpack('<6I', buf[:24])
                    if magic != cmd ^ 0xffffffff:
                        log('garbled header, closing')
                        return
                    if len(buf) < 24 + n:
                        break
                    data, buf = buf[24:24 + n], buf[24 + n:]
                    self.handle(cmd, a0, a1, data)
        except OSError:
            pass
        finally:
            self.alive = False
            self.sock.close()
            log('gone:', self.addr)

    def handle(self, cmd, a0, a1, data):
        ph = self.phone
        if self.phone.args.verbose:
            log('<', NAMES.get(cmd, hex(cmd)), a0, a1, len(data), data[:60])
        if cmd == A_CNXN:
            self.maxdata = min(a1, MAXDATA)
            log('CNXN from %s: version %08x, %d bytes a message, %r' % (self.addr, a0, a1, data[:40]))
            if self.phone.args.no_auth:
                self.connect_ok()
            else:
                self.new_token()
        elif cmd == A_AUTH and a0 == 2:
            for k in ph.keys:
                if verify(k, self.token, data):
                    log('signature checks with the key of', k['name'], k['fp'])
                    self.connect_ok()
                    return
            log('signature by a key the phone does not know')
            self.new_token()
        elif cmd == A_AUTH and a0 == 3:
            k = parse_pubkey(data)
            log('the host offers its key: %s, fingerprint %s' % (k['name'], k['fp']))
            for p in k['problems']:
                log('  PROBLEM:', p)
            delay = self.phone.args.accept_after
            if delay < 0:
                log('  "the user" never answers')
                return

            def accept():
                time.sleep(delay)
                if not self.alive:
                    return
                log('  "the user" taps Allow')
                ph.keys.append(k)
                if ph.args.keys:
                    with open(ph.args.keys, 'a') as f:
                        f.write(k['b64'] + ' ' + k['name'] + '\n')
                self.connect_ok()
            threading.Thread(target=accept, daemon=True).start()
        elif not self.online:
            log('message before the connection:', NAMES.get(cmd, hex(cmd)))
        elif cmd == A_OPEN:
            svc = data.rstrip(b'\0').decode(errors='replace')
            local = self.next_id
            self.next_id += 1
            log('OPEN', repr(svc))
            s = None
            with self.lock:
                if svc.startswith('shell:') or svc.startswith('shell,'):
                    self.send_msg(A_OKAY, local, a0)
                    self.streams[local] = ShellStream(self, local, a0, svc.split(':', 1)[1])
                elif svc.startswith('exec:'):
                    self.send_msg(A_OKAY, local, a0)
                    self.streams[local] = ExecStream(self, local, a0, svc[5:])
                elif svc == 'sync:':
                    self.send_msg(A_OKAY, local, a0)
                    self.streams[local] = SyncStream(self, local, a0)
                elif svc.startswith('reboot:'):
                    self.send_msg(A_OKAY, local, a0)
                    log('rebooting', svc[7:] or 'normally')
                    threading.Thread(target=self.reboot, args=(svc[7:],), daemon=True).start()
                elif svc.startswith('tcpip:'):
                    self.send_msg(A_OKAY, local, a0)
                    st = Stream(self, local, a0)
                    self.streams[local] = st
                    st.send(('restarting in TCP mode port: %s\n' % svc[6:]).encode())
                    st.close()
                else:
                    self.send_msg(A_CLSE, 0, a0)
                    log('  refused')
            self.kick()
        elif cmd == A_OKAY:
            s = self.streams.get(a1)
            if s:
                s.acked = True
                self.kick()
        elif cmd == A_WRTE:
            s = self.streams.get(a1)
            if s:
                self.send_msg(A_OKAY, a1, a0)
                s.on_data(data)
        elif cmd == A_CLSE:
            with self.lock:
                s = self.streams.pop(a1, None)
            if s:
                s.on_close()

    def reboot(self, to):
        time.sleep(0.3)
        self.alive = False
        try:
            self.sock.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        if to == 'bootloader':
            self.phone.bootloader = True
            log('now in the bootloader: fastboot answers on port', self.phone.args.fb_port)


def adb_server(phone, port):
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(('0.0.0.0', port))
    srv.listen(4)
    log('ADB on port', port)
    while True:
        s, addr = srv.accept()
        s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        log('connection from', addr)
        threading.Thread(target=Conn(phone, s, '%s:%d' % addr).run, daemon=True).start()


# ---------------------------------------------------------------- fastboot

def fb_client(phone, s, addr):
    def recv_full(n):
        b = b''
        while len(b) < n:
            d = s.recv(n - len(b))
            if not d:
                raise OSError('closed')
            b += d
        return b

    def send(t):
        if isinstance(t, str):
            t = t.encode()
        s.sendall(struct.pack('>Q', len(t)) + t)

    def recv_pkt():
        n = struct.unpack('>Q', recv_full(8))[0]
        return recv_full(n)

    try:
        hs = recv_full(4)
        if hs[:2] != b'FB':
            log('fastboot: not a handshake', hs)
            return
        s.sendall(b'FB01')
        dl = b''
        while True:
            cmd = recv_pkt().decode(errors='replace')
            log('fastboot <', cmd)
            vars_ = {
                'version': '0.4', 'product': 'lince', 'serialno': PROPS['ro.serialno'],
                'version-bootloader': 'lince-1.0-10233', 'version-baseband': 'g5300-00042-261005',
                'secure': 'yes', 'unlocked': 'yes' if phone.unlocked else 'no', 'current-slot': 'a',
                'slot-count': '2', 'max-download-size': '0x10000000', 'is-userspace': 'no',
                'battery-voltage': '4123', 'battery-soc-ok': 'yes', 'off-mode-charge': '1',
                'variant': 'MP UFS', 'hw-revision': 'MP1.0', 'has-slot:boot': 'yes', 'has-slot:vbmeta': 'yes',
                'partition-size:boot_a': '0x4000000', 'partition-size:vbmeta_a': '0x10000',
                'partition-size:recovery_a': '0x4000000', 'partition-type:userdata': 'f2fs',
            }
            if cmd == 'getvar:all':
                for k, v in vars_.items():
                    send('INFO%s: %s' % (k, v))
                    time.sleep(0.01)
                send('OKAY')
            elif cmd.startswith('getvar:'):
                k = cmd[7:]
                send('OKAY' + vars_[k] if k in vars_ else 'FAIL' + 'GetVar Variable Not found')
            elif cmd.startswith('download:'):
                n = int(cmd[9:], 16)
                if n > 0x10000000:
                    send('FAILdata too large')
                    continue
                send('DATA%08x' % n)
                dl = b''
                while len(dl) < n:
                    dl += recv_pkt()
                log('fastboot: downloaded %d bytes' % len(dl))
                send('OKAY')
            elif cmd.startswith('flash:'):
                part = cmd[6:]
                if not phone.unlocked:
                    send('FAILFlashing is not allowed for Critical Partitions')
                    continue
                send('INFOWriting \'%s\'' % part)
                time.sleep(min(3, 0.5 + len(dl) / 4e6))
                phone.partitions[part] = len(dl)
                send('OKAY')
            elif cmd.startswith('erase:'):
                send('OKAY' if phone.unlocked else 'FAILErasing is not allowed in locked state')
            elif cmd in ('flashing unlock', 'flashing lock', 'oem unlock', 'oem lock'):
                want = cmd.endswith('unlock')
                if phone.unlocked == want:
                    send('FAILDevice already %s' % ('unlocked' if want else 'locked'))
                    continue
                send('INFOConfirm on the device with the volume and power keys')
                time.sleep(2)
                phone.unlocked = want
                send('INFO"the user" confirmed: the data was wiped')
                send('OKAY')
            elif cmd in ('reboot', 'reboot-bootloader', 'reboot-recovery', 'continue'):
                send('OKAY')
                if cmd != 'reboot-bootloader':
                    phone.bootloader = False
                log('fastboot:', cmd)
                time.sleep(0.2)
                return
            else:
                send('FAILunknown command')
    except OSError:
        pass
    finally:
        s.close()
        log('fastboot gone:', addr)


def fb_server(phone, port):
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(('0.0.0.0', port))
    srv.listen(4)
    log('fastboot on port', port)
    while True:
        s, addr = srv.accept()
        log('fastboot connection from', addr)
        threading.Thread(target=fb_client, args=(phone, s, addr), daemon=True).start()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--port', type=int, default=5555)
    ap.add_argument('--fb-port', type=int, default=5554)
    ap.add_argument('--root', help='the phone\'s files (default: a new temporary folder)')
    ap.add_argument('--keys', help='the keys "the user" allowed, kept between runs')
    ap.add_argument('--accept-after', type=float, default=3, help='seconds until "the user" taps Allow (-1 never)')
    ap.add_argument('--no-auth', action='store_true', help='no AUTH at all, as an emulator')
    ap.add_argument('--unlocked', action='store_true', help='the bootloader starts unlocked')
    ap.add_argument('-v', '--verbose', action='store_true')
    args = ap.parse_args()
    if not args.root:
        args.root = tempfile.mkdtemp(prefix='fake_adb_')
    make_root(args.root)
    log('the phone\'s files in', args.root)
    phone = Phone(args)
    phone.unlocked = args.unlocked
    threading.Thread(target=fb_server, args=(phone, args.fb_port), daemon=True).start()
    adb_server(phone, args.port)


if __name__ == '__main__':
    main()
