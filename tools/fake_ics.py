#!/usr/bin/env python3
"""A calendar server that is not one, for Agenda's subscriptions.

    tools/fake_ics.py [port] [address]          (8930, only on this machine)

What each address does:

    /ok.ics        a calendar as Google writes it: UTC, America/New_York with
                   its VTIMEZONE, a series with a moved day, a cancelled one
    /outlook.ics   as Outlook writes it: Windows' zone names, CRLF folding in
                   the middle of a character, no VTIMEZONE for one of them
    /icloud.ics    as iCloud: Latin letters, an alarm, a whole day, RDATE
    /changing.ics  one more event each time it is asked for
    /redirect      302 to /ok.ics
    /loop          302 to itself
    /slow.ics      a piece per second
    /cut.ics       the connection ends half way (Content-Length says more)
    /noend.ics     complete, but without END:VCALENDAR
    /html          200 and a sign-in page, as an address that is not public
    /big.ics       9 MB
    /empty.ics     a calendar with nothing
    /404 /410 /401 /500   that error
    /n/<count>.ics a calendar with that many events

Every request is written down; the board must never write the address."""
import datetime as D
import sys
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

NY = """BEGIN:VTIMEZONE
TZID:America/New_York
BEGIN:DAYLIGHT
TZOFFSETFROM:-0500
TZOFFSETTO:-0400
TZNAME:EDT
DTSTART:19700308T020000
RRULE:FREQ=YEARLY;BYMONTH=3;BYDAY=2SU
END:DAYLIGHT
BEGIN:STANDARD
TZOFFSETFROM:-0400
TZOFFSETTO:-0500
TZNAME:EST
DTSTART:19701101T020000
RRULE:FREQ=YEARLY;BYMONTH=11;BYDAY=1SU
END:STANDARD
END:VTIMEZONE"""

T = D.date.today()
MON = T - D.timedelta(days=T.weekday())


def day(i):
    return (MON + D.timedelta(days=i)).strftime("%Y%m%d")


def cal(body, name="Trabajo", extra=""):
    return ("BEGIN:VCALENDAR\nPRODID:-//Google Inc//Google Calendar 70.9054//EN\nVERSION:2.0\n"
            f"CALSCALE:GREGORIAN\nMETHOD:PUBLISH\nX-WR-CALNAME:{name}\nX-WR-TIMEZONE:America/New_York\n"
            f"{extra}{body}\nEND:VCALENDAR\n").replace("\n", "\r\n").encode()


def ev(uid, title, *lines):
    return "\n".join(["BEGIN:VEVENT", f"UID:{uid}", "DTSTAMP:20261201T120000Z", f"SUMMARY:{title}", *lines, "END:VEVENT"])


def ok():
    return cal("\n".join([
        ev("g1@google.com", "Stand-up", f"DTSTART;TZID=America/New_York:{day(0)}T083000", f"DTEND;TZID=America/New_York:{day(0)}T084500",
           "RRULE:FREQ=WEEKLY;BYDAY=MO,TU,WE,TH,FR", f"EXDATE;TZID=America/New_York:{day(3)}T083000"),
        ev("g1@google.com", "Stand-up (later)", f"RECURRENCE-ID;TZID=America/New_York:{day(2)}T083000",
           f"DTSTART;TZID=America/New_York:{day(2)}T110000", f"DTEND;TZID=America/New_York:{day(2)}T113000"),
        ev("g2@google.com", "Release", f"DTSTART:{day(3)}T190000Z", f"DTEND:{day(3)}T200000Z", "LOCATION:Online"),
        ev("g3@google.com", "Off-site", f"DTSTART;VALUE=DATE:{day(5)}", f"DTEND;VALUE=DATE:{day(7)}"),
        ev("g4@google.com", "Called off", f"DTSTART:{day(4)}T150000Z", f"DTEND:{day(4)}T160000Z", "STATUS:CANCELLED"),
    ]), extra=NY + "\n")


def outlook():
    b = cal("\n".join([
        ev("040000008200E00074C5B7101A82E008@outlook", "Presentación de resultados del año con la dirección y los equipos de diseño",
           f"DTSTART;TZID=Romance Standard Time:{day(2)}T160000", f"DTEND;TZID=Romance Standard Time:{day(2)}T170000"),
        ev("o2@outlook", "1:1", f'DTSTART;TZID="(UTC-03:00) Buenos Aires":{day(1)}T110000', "DURATION:PT30M"),
    ]), name="Outlook")
    out = b""                               # folded at 75 bytes, wherever that falls
    for line in b.split(b"\r\n"):
        while len(line) > 75:
            out += line[:75] + b"\r\n"
            line = b" " + line[75:]
        out += line + b"\r\n"
    return out


def icloud():
    return cal("\n".join([
        ev("I1", "Cena de fin de año", f"DTSTART;TZID=America/Argentina/Buenos_Aires:{day(9)}T210000",
           f"DTEND;TZID=America/Argentina/Buenos_Aires:{day(10)}T010000",
           "BEGIN:VALARM\nACTION:DISPLAY\nTRIGGER:-PT30M\nEND:VALARM"),
        ev("I2", "Pileta", f"DTSTART;VALUE=DATE:{day(5)}", f"RDATE;VALUE=DATE:{day(8)},{day(12)}"),
    ]), name="Casa")


N = 0


class H(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *a):
        print(time.strftime("%H:%M:%S"), self.path, *a[1:2], flush=True)

    def send(self, body, code=200, kind="text/calendar; charset=utf-8", length=None, **h):
        self.send_response(code)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body) if length is None else length))
        for k, v in h.items():
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        global N
        p = self.path.split("?")[0]
        if p in ("/ok.ics", "/outlook.ics", "/icloud.ics"):
            self.send({"/ok.ics": ok, "/outlook.ics": outlook, "/icloud.ics": icloud}[p]())
        elif p == "/changing.ics":
            N += 1
            self.send(cal("\n".join(ev(f"c{i}", f"Visit {i + 1}", f"DTSTART:{day(1)}T{12 + i % 10}0000Z", "DURATION:PT1H") for i in range(N)), "Changing"))
        elif p == "/redirect":
            self.send(b"", 302, Location="/ok.ics")
        elif p == "/loop":
            self.send(b"", 302, Location="/loop")
        elif p == "/slow.ics":
            b = ok()
            self.send(b"", length=len(b))
            for i in range(0, len(b), len(b) // 6 + 1):
                self.wfile.write(b[i:i + len(b) // 6 + 1])
                self.wfile.flush()
                time.sleep(1)
        elif p == "/cut.ics":
            b = ok()
            self.send(b[:len(b) // 2], length=len(b))
            self.close_connection = True
        elif p == "/noend.ics":
            self.send(ok().replace(b"END:VCALENDAR\r\n", b""))
        elif p == "/html":
            self.send(b"<!doctype html><html><body>Sign in</body></html>", kind="text/html")
        elif p == "/big.ics":
            self.send(cal("X-FILL:" + "x" * (9 << 20)))
        elif p == "/empty.ics":
            self.send(cal("X-NOTHING:1"))
        elif p.startswith("/n/"):
            n = int(p[3:].split(".")[0])
            self.send(cal("\n".join(ev(f"n{i}", f"Event {i}", f"DTSTART:{day(i % 60)}T{i % 24:02d}0000Z", "DURATION:PT45M") for i in range(n)), "Many"))
        elif p[1:].isdigit():
            self.send(b"no", int(p[1:]), "text/plain")
        else:
            self.send(b"no", 404, "text/plain")


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8930
    print(f"http://127.0.0.1:{port}/ok.ics", flush=True)
    ThreadingHTTPServer((sys.argv[2] if len(sys.argv) > 2 else "127.0.0.1", port), H).serve_forever()
