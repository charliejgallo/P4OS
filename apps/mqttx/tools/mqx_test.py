#!/usr/bin/env python3
"""
Tests for Central MQTT's broker and bridge, against the simulator (or a
board on the bench), with clients of our own; standard library only.

    apps/mqttx/tools/mqx_test.py [--host 127.0.0.1] [--port 18831]
                                 [--remote-port 18830] [--user U --password P]
                                 [--only NAME ...] [--max-clients N]

The broker under test is the board's (--port). For the bridge tests, the
other broker is tools/fake_mqtt.py (--remote-port), and the app's rules have
to be the ones the test sets up (apps/mqttx/README.md):

    rule = bidir/# both 1
    rule = sensors/# out 0 "" "casa/"
    rule = cmd/# in 0 "casa/" "remote/"

Each test prints a line; the exit code is the number that failed. Never
point it at somebody's real broker.
"""
import argparse
import socket
import struct
import sys
import time

ARGS = None


def enc_len(n):
    out = bytearray()
    while True:
        d = n % 128
        n //= 128
        if n:
            d |= 0x80
        out.append(d)
        if not n:
            return bytes(out)


def mstr(s):
    if isinstance(s, str):
        s = s.encode()
    return struct.pack('>H', len(s)) + s


class Client:
    def __init__(self, cid, port=None, keepalive=30, clean=True, will=None, user=None, password=None,
                 connect=True, proto=4):
        self.cid = cid
        self.port = port or ARGS.port
        self.sock = socket.create_connection((ARGS.host, self.port), timeout=5)
        self.buf = b''
        self.pid = 0
        self.msgs = []          # (topic, payload, qos, retain)
        self.connack = None
        if connect:
            self.connect(keepalive, clean, will, user if user is not None else ARGS.user,
                         password if password is not None else ARGS.password, proto)

    def send(self, b):
        self.sock.sendall(b)

    def connect(self, keepalive, clean, will, user, password, proto=4):
        fl = 0x02 if clean else 0
        payload = mstr(self.cid)
        if will:
            fl |= 0x04 | (will[2] << 3) | (0x20 if will[3] else 0)
            payload += mstr(will[0]) + mstr(will[1])
        if user is not None:
            fl |= 0x80
            payload += mstr(user)
            if password is not None:
                fl |= 0x40
                payload += mstr(password)
        name = b'MQTT' if proto == 4 else b'MQIsdp'
        body = mstr(name) + bytes([proto, fl]) + struct.pack('>H', keepalive) + payload
        self.send(b'\x10' + enc_len(len(body)) + body)
        h, b = self.read_packet(5)
        assert h >> 4 == 2, f'expected CONNACK, got {h:#x}'
        self.connack = (b[0], b[1])
        return self.connack

    def recv_some(self, timeout):
        self.sock.settimeout(timeout)
        try:
            d = self.sock.recv(65536)
        except socket.timeout:
            return False
        if not d:
            raise ConnectionError('closed')
        self.buf += d
        return True

    def take(self):
        if len(self.buf) < 2:
            return None
        mul, rem, i = 1, 0, 1
        while True:
            if i >= len(self.buf):
                return None
            d = self.buf[i]
            rem += (d & 0x7F) * mul
            mul *= 128
            i += 1
            if not d & 0x80:
                break
        if len(self.buf) < i + rem:
            return None
        h, body = self.buf[0], self.buf[i:i + rem]
        self.buf = self.buf[i + rem:]
        return h, body

    def read_packet(self, timeout=3.0):
        end = time.time() + timeout
        while True:
            p = self.take()
            if p:
                return p
            left = end - time.time()
            if left <= 0:
                raise TimeoutError('no packet')
            self.recv_some(left)

    def handle(self, h, b):
        t = h >> 4
        if t == 3:
            qos = (h >> 1) & 3
            tl = struct.unpack('>H', b[:2])[0]
            topic = b[2:2 + tl].decode()
            p = 2 + tl
            if qos:
                pid = b[p:p + 2]
                p += 2
                self.send(b'\x40\x02' + pid)
            self.msgs.append((topic, b[p:], qos, bool(h & 1)))
            return None
        return (h, b)

    def pump(self, timeout=0.5, until=None):
        """reads for timeout seconds (or until until() is true); returns the non-PUBLISH packets"""
        others = []
        end = time.time() + timeout
        while time.time() < end:
            p = self.take()
            if p:
                o = self.handle(*p)
                if o:
                    others.append(o)
                if until and until():
                    break
                continue
            try:
                if not self.recv_some(max(0.01, end - time.time())):
                    continue
            except ConnectionError:
                others.append(('closed', b''))
                break
        return others

    def next_pid(self):
        self.pid = self.pid % 65535 + 1
        return self.pid

    def subscribe(self, *filters, qos=1):
        pid = self.next_pid()
        body = struct.pack('>H', pid) + b''.join(mstr(f) + bytes([qos]) for f in filters)
        self.send(b'\x82' + enc_len(len(body)) + body)
        end = time.time() + 3
        while time.time() < end:
            for h, b in self.pump(0.2):
                if h != 'closed' and h >> 4 == 9:
                    return list(b[2:])
        raise TimeoutError('no SUBACK')

    def unsubscribe(self, *filters):
        pid = self.next_pid()
        body = struct.pack('>H', pid) + b''.join(mstr(f) for f in filters)
        self.send(b'\xa2' + enc_len(len(body)) + body)
        end = time.time() + 3
        while time.time() < end:
            for h, b in self.pump(0.2):
                if h != 'closed' and h >> 4 == 11:
                    return True
        raise TimeoutError('no UNSUBACK')

    def publish(self, topic, payload, qos=0, retain=False, wait_ack=True):
        if isinstance(payload, str):
            payload = payload.encode()
        body = mstr(topic)
        pid = None
        if qos:
            pid = self.next_pid()
            body += struct.pack('>H', pid)
        body += payload
        self.send(bytes([0x30 | (qos << 1) | (1 if retain else 0)]) + enc_len(len(body)) + body)
        if qos and wait_ack:
            want = 4 if qos == 1 else 5
            end = time.time() + 3
            while time.time() < end:
                for h, b in self.pump(0.2):
                    if h != 'closed' and h >> 4 == want:
                        if qos == 2:
                            self.send(b'\x62\x02' + b[:2])
                            self.pump(0.3)
                        return True
            raise TimeoutError('no ack')
        return True

    def ping(self):
        self.send(b'\xc0\x00')
        end = time.time() + 2
        while time.time() < end:
            for h, b in self.pump(0.05):
                if h == 'closed':
                    return False
                if h >> 4 == 13:
                    return True
        return False

    def disconnect(self):
        try:
            self.send(b'\xe0\x00')
        except OSError:
            pass
        self.close()

    def close(self):
        try:
            self.sock.close()
        except OSError:
            pass

    def got(self, topic, timeout=2.0):
        self.pump(timeout, until=lambda: any(m[0] == topic for m in self.msgs))
        return [m for m in self.msgs if m[0] == topic]


RESULTS = []


def check(name, ok, detail=''):
    RESULTS.append((name, ok))
    print(('PASS' if ok else 'FAIL'), name, detail, flush=True)


def t_connect():
    c = Client('t-connect')
    check('connect', c.connack == (0, 0), str(c.connack))
    check('ping', c.ping())
    c.disconnect()
    c = Client('t-311', proto=3)
    check('connect MQIsdp (3.1)', c.connack[1] == 0, str(c.connack))
    c.disconnect()
    s = socket.create_connection((ARGS.host, ARGS.port), timeout=5)
    body = mstr(b'MQTT') + bytes([5, 2]) + struct.pack('>H', 30) + b'\x00' + mstr('t-v5')
    s.sendall(b'\x10' + enc_len(len(body)) + body)
    d = s.recv(16)
    check('MQTT 5 turned away as unsupported', d[:1] == b'\x20' and d[3] in (1, 0x84), d.hex())
    s.close()
    if ARGS.user:
        c = Client('t-badpass', password='wrong', connect=False)
        c.connect(30, True, None, ARGS.user, 'wrong')
        check('wrong password refused', c.connack[1] in (4, 5), str(c.connack))
        c.close()


def t_pubsub():
    a = Client('t-sub')
    codes = a.subscribe('test/+/x', 'test/deep/#', qos=1)
    check('suback', codes == [1, 1], str(codes))
    b = Client('t-pub')
    b.publish('test/one/x', 'q0', 0)
    b.publish('test/one/x', 'q1', 1)
    b.publish('test/deep/a/b/c', 'deep', 1)
    b.publish('test/no/match', 'nope', 0)
    a.pump(1.0)
    got = [(m[0], m[1].decode(), m[2]) for m in a.msgs]
    check('+ wildcard, QoS 0 and 1', ('test/one/x', 'q0', 0) in got and ('test/one/x', 'q1', 1) in got, str(got))
    check('# wildcard', ('test/deep/a/b/c', 'deep', 1) in got)
    check('no stray match', not any(t == 'test/no/match' for t, _, _ in got))
    b.publish('test/one/x', 'q2', 2)
    a.pump(0.6)
    check('QoS 2 publish delivered as 1', any(m[1] == b'q2' and m[2] == 1 for m in a.msgs))
    a.unsubscribe('test/+/x')
    a.msgs.clear()
    b.publish('test/one/x', 'after', 0)
    a.pump(0.6)
    check('unsubscribe', not a.msgs, str(a.msgs))
    s = Client('t-sys')
    s.subscribe('#', qos=0)
    b.publish('$SYS/test', 'sys', 0)
    s.pump(0.6)
    check('# does not reach $SYS', not any(m[0].startswith('$') for m in s.msgs))
    a.disconnect()
    b.disconnect()
    s.disconnect()


def t_retained():
    b = Client('t-ret-pub')
    b.publish('test/ret/a', 'kept', 1, retain=True)
    b.publish('test/ret/b', '{"t":21.5}', 0, retain=True)
    c = Client('t-ret-sub')
    c.subscribe('test/ret/#', qos=1)
    c.pump(0.8)
    got = {m[0]: (m[1], m[3]) for m in c.msgs}
    check('retained on subscribe', got.get('test/ret/a') == (b'kept', True) and got.get('test/ret/b', (0, 0))[1],
          str(got))
    c.msgs.clear()
    b.publish('test/ret/a', 'live', 0)
    c.pump(0.6)
    check('live delivery has retain 0', c.msgs and c.msgs[0][3] is False, str(c.msgs))
    b.publish('test/ret/a', '', 0, retain=True)
    b.publish('test/ret/b', '', 0, retain=True)
    time.sleep(0.3)
    d = Client('t-ret-sub2')
    d.subscribe('test/ret/#')
    d.pump(0.6)
    check('empty retained deletes', not d.msgs, str(d.msgs))
    for x in (b, c, d):
        x.disconnect()


def t_will():
    w = Client('t-watch')
    w.subscribe('test/will/#')
    d = Client('t-dies', will=('test/will/dies', 'gone', 1, False))
    d.close()           # no DISCONNECT: the will goes
    got = w.got('test/will/dies')
    check('will on a broken connection', got and got[0][1] == b'gone', str(got))
    g = Client('t-polite', will=('test/will/polite', 'gone', 0, False))
    g.disconnect()
    check('no will after DISCONNECT', not w.got('test/will/polite', 1.0))
    k = Client('t-silent', keepalive=2, will=('test/will/silent', 'timeout', 0, True))
    t0 = time.time()
    got = w.got('test/will/silent', 6.0)
    dt = time.time() - t0
    check('keepalive enforced (2 s → dropped)', got and 2.5 <= dt <= 4.5, f'{dt:.1f} s')
    k.close()
    r = Client('t-will-ret')
    r.subscribe('test/will/silent')
    check('a retained will is kept', r.got('test/will/silent') != [])
    b = Client('t-clean')
    b.publish('test/will/silent', '', 0, retain=True)
    for x in (w, r, b):
        x.disconnect()


def t_takeover():
    a = Client('t-same')
    b = Client('t-same')
    closed = any(h == 'closed' for h, _ in a.pump(1.0))
    check('same client id takes over', closed and b.ping())
    b.disconnect()


def t_session():
    a = Client('t-persist', clean=False)
    a.subscribe('test/persist/#', qos=1)
    a.disconnect()
    a = Client('t-persist', clean=False)
    check('session present', a.connack[0] == 1, str(a.connack))
    p = Client('t-persist-pub')
    p.publish('test/persist/x', 'still', 1)
    check('subscriptions kept', a.got('test/persist/x') != [])
    a.disconnect()
    a = Client('t-persist', clean=True)
    check('clean session drops it', a.connack[0] == 0)
    a.disconnect()
    a = Client('t-persist', clean=False)
    check('and it stays dropped', a.connack[0] == 0)
    a.disconnect()
    p.disconnect()


def t_capacity():
    """opens connections until the broker turns one away"""
    cs, why = [], ''
    for i in range(40):
        try:
            c = Client(f't-cap-{i}', connect=False)
            c.connect(60, True, None, ARGS.user, ARGS.password)
            if c.connack[1] != 0:
                why = f'CONNACK {c.connack[1]} at #{i + 1}'
                c.close()
                break
            cs.append(c)
        except (OSError, TimeoutError, ConnectionError, AssertionError) as e:
            why = f'{type(e).__name__} at #{i + 1}'
            break
    n = len(cs)
    alive = sum(1 for c in cs if c.ping())
    check('capacity', n > 0 and alive == n, f'{n} clients at once, all answering; then {why or "no refusal"}')
    for c in cs:
        c.disconnect()
    time.sleep(0.5)
    return n


def t_rate():
    a = Client('t-rate-sub')
    a.subscribe('test/rate/#', qos=0)
    b = Client('t-rate-pub')
    n = 2000
    t0 = time.time()
    for i in range(n):
        b.publish(f'test/rate/{i % 10}', str(i), 0)
    a.pump(10, until=lambda: len(a.msgs) >= n)
    dt = time.time() - t0
    check('throughput', len(a.msgs) == n, f'{len(a.msgs)}/{n} in {dt:.2f} s, {len(a.msgs) / dt:.0f} msg/s')
    a.disconnect()
    b.disconnect()


def t_big():
    a = Client('t-big-sub')
    a.subscribe('test/big')
    b = Client('t-big-pub')
    blob = bytes(range(256)) * 400       # 100 KB, binary
    b.publish('test/big', blob, 1)
    got = a.got('test/big', 4)
    check('a 100 KB payload', got and got[0][1] == blob, f'{len(got[0][1]) if got else 0} bytes')
    a.disconnect()
    b.disconnect()


def t_bridge():
    if not ARGS.remote_port:
        print('skip bridge (no --remote-port)')
        return
    local = Client('t-br-local')
    local.subscribe('bidir/#', 'cmd/#', 'casa/#', 'sensors/#', qos=1)
    remote = Client('t-br-remote', port=ARGS.remote_port, user='', password=None)
    remote.subscribe('bidir/#', 'casa/#', 'sensors/#', 'remote/#', qos=1)
    local.msgs.clear()
    remote.msgs.clear()
    # out with a prefix: sensors/... here is casa/sensors/... there
    local.publish('sensors/kitchen/t', '21.5', 1)
    got = remote.got('casa/sensors/kitchen/t', 3)
    check('bridge out with prefix', got and got[0][1] == b'21.5', str(remote.msgs))
    # in with prefixes: remote/cmd/... there is casa/cmd/... here
    remote.publish('remote/cmd/light', 'ON', 1)
    got = local.got('casa/cmd/light', 3)
    check('bridge in with prefixes', got and got[0][1] == b'ON', str(local.msgs))
    # both ways, and no echo
    local.msgs.clear()
    remote.msgs.clear()
    local.publish('bidir/a', 'from-here', 1)
    rgot = remote.got('bidir/a', 3)
    local.pump(1.5)
    echoes = [m for m in local.msgs if m[0] == 'bidir/a']
    check('bridge both: out', rgot and rgot[0][1] == b'from-here')
    check('bridge both: no echo back', len(echoes) == 1, f'{len(echoes)} copies here')
    remote.publish('bidir/b', 'from-there', 1)
    lgot = local.got('bidir/b', 3)
    remote.pump(1.5)
    rech = [m for m in remote.msgs if m[0] == 'bidir/b']
    check('bridge both: in', lgot and lgot[0][1] == b'from-there')
    check('bridge both: not sent back out', len(rech) == 1, f'{len(rech)} copies there')
    # outside the rules
    remote.publish('elsewhere/x', 'nope', 0)
    local.publish('elsewhere/y', 'nope', 0)
    time.sleep(1)
    local.pump(0.5)
    remote.pump(0.5)
    check('nothing outside the rules', not any(m[0].startswith('elsewhere') for m in local.msgs + remote.msgs))
    # retained, republished when the bridge connects (the app's test step restarts it)
    local.publish('bidir/ret', 'kept-here', 1, retain=True)
    time.sleep(0.5)
    r2 = Client('t-br-remote2', port=ARGS.remote_port, user='', password=None)
    r2.subscribe('bidir/ret')
    got = r2.got('bidir/ret', 2)
    check('retained goes out retained', got and got[0][3], str(got))
    r2.disconnect()
    local.disconnect()
    remote.disconnect()


TESTS = {
    'connect': t_connect, 'pubsub': t_pubsub, 'retained': t_retained, 'will': t_will,
    'takeover': t_takeover, 'session': t_session, 'big': t_big, 'rate': t_rate, 'bridge': t_bridge,
    'capacity': t_capacity,
}


def main():
    global ARGS
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--host', default='127.0.0.1')
    ap.add_argument('--port', type=int, default=18831)
    ap.add_argument('--remote-port', type=int, default=0)
    ap.add_argument('--user')
    ap.add_argument('--password')
    ap.add_argument('--only', nargs='*')
    ARGS = ap.parse_args()
    for name, fn in TESTS.items():
        if ARGS.only and name not in ARGS.only:
            continue
        try:
            fn()
        except Exception as e:      # one test that breaks must not hide the others
            check(name, False, f'{type(e).__name__}: {e}')
    bad = sum(1 for _, ok in RESULTS if not ok)
    print(f'{len(RESULTS) - bad} passed, {bad} failed')
    sys.exit(bad)


if __name__ == '__main__':
    main()
