#!/usr/bin/env python3
"""
Make-believe devices for Central MQTT's broker: each one connects to the
board (the simulator) as a client of its own, with a last will, subscribes
to its command topic, publishes its state retained and its readings every
few seconds, and answers its commands. Standard library only; it reuses the
client of mqx_test.py.

    apps/mqttx/tools/fake_devices.py [--host 127.0.0.1] [--port 18831]
                                     [--rate 2] [--n 5]

The devices (as many as --n, in this order):

    shelly-plug-3a1f     shellies/plug-3a1f/relay/0 on|off, .../power, .../energy
    tasmota-bulb-7c22    tele/bulb-7c22/STATE {"POWER":..,"Dimmer":..}, cmnd/bulb-7c22/POWER
    esp-air-quality      esp-air/sensor/co2/state, pm25, temperature
    esp-garden           garden/soil/moisture, garden/valve (command garden/valve/set)
    door-bell            doorbell/ring (a press now and then), doorbell/status
"""
import argparse
import json
import os
import random
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mqx_test as mt     # noqa: E402


class Dev:
    def __init__(self, cid, status_topic, cmd):
        self.c = mt.Client(cid, will=(status_topic, 'offline', 1, True), keepalive=30)
        self.c.publish(status_topic, 'online', 1, retain=True)
        self.c.subscribe(cmd, qos=1)
        self.cmd = cmd

    def commands(self):
        self.c.pump(0.01)
        got, self.c.msgs = self.c.msgs, []
        return got


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--host', default='127.0.0.1')
    ap.add_argument('--port', type=int, default=18831)
    ap.add_argument('--rate', type=float, default=2.0)
    ap.add_argument('--n', type=int, default=5)
    a = ap.parse_args()
    mt.ARGS = argparse.Namespace(host=a.host, port=a.port, user=None, password=None)
    st = {'relay': 'on', 'power': 61.0, 'energy': 3.21, 'bulb': 'ON', 'dim': 70, 'co2': 640, 'pm': 8.0,
          't': 22.4, 'soil': 41, 'valve': 'closed'}
    devs = []
    specs = [
        ('shelly-plug-3a1f', 'shellies/plug-3a1f/online', 'shellies/plug-3a1f/relay/0/command'),
        ('tasmota-bulb-7c22', 'tele/bulb-7c22/LWT', 'cmnd/bulb-7c22/#'),
        ('esp-air-quality', 'esp-air/status', 'esp-air/+/+/command'),
        ('esp-garden', 'garden/status', 'garden/valve/set'),
        ('door-bell', 'doorbell/status', 'doorbell/chime/set'),
    ][:a.n]
    for cid, status, cmd in specs:
        devs.append(Dev(cid, status, cmd))
        print('connected', cid, flush=True)
    devs[0].c.publish('shellies/plug-3a1f/announce', json.dumps(
        {'id': 'plug-3a1f', 'model': 'SHPLG-S', 'fw_ver': '20230913', 'ip': '10.20.30.41'}), 0, retain=True)
    while True:
        st['power'] = max(0.0, st['power'] + random.uniform(-6, 6)) if st['relay'] == 'on' else 0.0
        st['energy'] += st['power'] / 3600 / 1000 * a.rate * 60
        st['co2'] = int(min(1600, max(420, st['co2'] + random.uniform(-25, 30))))
        st['pm'] = round(max(1.0, st['pm'] + random.uniform(-1, 1)), 1)
        st['t'] = round(st['t'] + random.uniform(-0.15, 0.15), 1)
        st['soil'] = int(min(80, max(10, st['soil'] + random.choice((-1, 0, 0, 1)))))
        for d in devs:
            for topic, pay, _, _ in d.commands():
                p = pay.decode(errors='replace').strip()
                print('command', topic, p, flush=True)
                if 'relay' in topic:
                    st['relay'] = 'off' if p == 'off' or (p == 'toggle' and st['relay'] == 'on') else 'on'
                elif 'bulb' in topic:
                    st['bulb'] = 'OFF' if p.upper() == 'OFF' or (p.upper() == 'TOGGLE' and st['bulb'] == 'ON') else 'ON'
                elif 'valve' in topic:
                    st['valve'] = 'open' if p.lower() in ('open', 'on') else 'closed'
        if len(devs) > 0:
            c = devs[0].c
            c.publish('shellies/plug-3a1f/relay/0', st['relay'], 0, retain=True)
            c.publish('shellies/plug-3a1f/relay/0/power', f"{st['power']:.1f}", 0)
            c.publish('shellies/plug-3a1f/relay/0/energy', f"{st['energy']:.3f}", 0)
        if len(devs) > 1:
            devs[1].c.publish('tele/bulb-7c22/STATE', json.dumps(
                {'Time': time.strftime('%Y-%m-%dT%H:%M:%S'), 'POWER': st['bulb'], 'Dimmer': st['dim'],
                 'Color': '255,180,90', 'Wifi': {'RSSI': random.randint(60, 80)}}), 0)
        if len(devs) > 2:
            c = devs[2].c
            c.publish('esp-air/sensor/co2/state', str(st['co2']), 0)
            c.publish('esp-air/sensor/pm25/state', str(st['pm']), 0)
            c.publish('esp-air/sensor/temperature/state', str(st['t']), 0)
        if len(devs) > 3:
            devs[3].c.publish('garden/soil/moisture', str(st['soil']), 0)
            devs[3].c.publish('garden/valve', st['valve'], 0, retain=True)
        if len(devs) > 4 and random.random() < 0.1:
            devs[4].c.publish('doorbell/ring', json.dumps({'button': 1, 'at': int(time.time())}), 1)
        for d in devs:
            if not d.c.ping():
                print('lost', d.c.cid, flush=True)
                return 1
        time.sleep(a.rate)


if __name__ == '__main__':
    sys.exit(main() or 0)
