import datetime as D, json, os, random, subprocess, sys, zoneinfo
from refrule import expand, WD

out, part = sys.argv[1], sys.argv[2]            # "all but the rules made up", or which share of those
os.makedirs(out + "/" + part, exist_ok=True)
exe, out = out + "/t", out + "/" + part
fails = 0
def check(what, ok, detail=""):
    global fails
    print("%-74s %s" % (what, "ok" if ok else "FAILED"))
    if not ok:
        fails += 1
        print("     " + str(detail)[:1500])

P = subprocess.Popen([exe], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)
def do(*a):
    P.stdin.write("|".join(str(x) for x in a) + "\n"); P.stdin.flush()
    l = P.stdout.readline()
    if not l:
        P.wait(); print("the engine died at", a); sys.exit(1)
    try: return json.loads(l)
    except ValueError: print("not JSON:", l[:600], a); sys.exit(1)

def f(name, text, enc="utf-8"):
    p = out + "/" + name
    open(p, "wb").write(text if isinstance(text, bytes) else text.encode(enc))
    return p
def cal(*body): return "BEGIN:VCALENDAR\r\nVERSION:2.0\r\n" + "\r\n".join(body) + "\r\nEND:VCALENDAR\r\n"
def ev(uid, *lines): return "\r\n".join(["BEGIN:VEVENT", "UID:" + uid] + list(lines) + ["END:VEVENT"])
def utc(*a): return int(D.datetime(*a, tzinfo=D.timezone.utc).timestamp())
FMT = "%Y%m%dT%H%M%S"

def finish():
    P.stdin.close(); P.wait()
    check("nothing left over, nothing out of its place (ASan, UBSan)", P.returncode == 0, P.returncode)
    sys.exit(1 if fails else 0)

# ---- against the second opinion
if part.isdigit():
    random.seed(5545 + int(part))
    def some(a, k): return ",".join(str(x) for x in random.sample(a, random.randint(1, k)))
    def made_up():
        fr = random.choice(["YEARLY"] * 4 + ["MONTHLY"] * 4 + ["WEEKLY"] * 3 + ["DAILY"] * 2 + ["HOURLY", "MINUTELY"])
        r = ["FREQ=" + fr]
        if random.random() < .5: r.append("INTERVAL=%d" % random.choice([1, 2, 3, 4, 5, 7, 13]))
        if random.random() < .35: r.append("BYMONTH=" + some(range(1, 13), 4))
        if fr == "YEARLY" and random.random() < .2: r.append("BYWEEKNO=" + some([1, 2, 5, 20, 26, 51, 52, 53, -1, -2, -10], 4))
        if fr == "YEARLY" and random.random() < .2: r.append("BYYEARDAY=" + some([1, 2, 59, 60, 61, 100, 200, 365, 366, -1, -2, -366, -306], 4))
        if fr != "WEEKLY" and random.random() < .3: r.append("BYMONTHDAY=" + some(list(range(1, 32)) + [-1, -2, -3, -15, -30, -31], 6))
        if random.random() < .5:
            o = fr == "MONTHLY" or (fr == "YEARLY" and not any(x.startswith("BYWEEKNO") for x in r))
            d = []
            for _ in range(random.randint(1, 4)):
                n = random.choice([0, 0, 1, 2, 3, 4, 5, -1, -2, -5] + ([20, 53, -30] if fr == "YEARLY" else [])) if o else 0
                d.append((str(n) if n else "") + random.choice(WD))
            r.append("BYDAY=" + ",".join(dict.fromkeys(d)))
        if random.random() < .15: r.append("BYHOUR=" + some(range(24), 3))
        if random.random() < .1: r.append("BYMINUTE=" + some(range(60), 3))
        if random.random() < .2 and len([x for x in r if x.startswith("BY")]): r.append("BYSETPOS=" + some([1, 2, 3, 5, -1, -2, -4], 3))
        if random.random() < .3: r.append("WKST=" + random.choice(WD))
        x = random.random()
        if x < .2: r.append("COUNT=%d" % random.randint(1, 25))
        elif x < .4: r.append("UNTIL=%d%02d%02dT120000" % (random.randint(2020, 2026), random.randint(1, 12), random.randint(1, 28)))
        return ";".join(r)

    bad, n, seeks = [], 0, 0
    do("local", "UTC0")
    while n < 1500 and len(bad) < 4:
        st = D.datetime(random.randint(2018, 2021), random.randint(1, 12), random.randint(1, 28), random.randint(0, 23), random.choice([0, 15, 30, 59]))
        if random.random() < .15: st = st.replace(year=2020, month=2, day=29)
        if random.random() < .1: st = st.replace(month=1, day=31)
        rule = made_up()
        last = 2034 if "YEARLY" in rule or "MONTHLY" in rule else 2023 if "HOURLY" in rule else 2028
        if "MINUTELY" in rule: last = st.year
        want = [x.strftime(FMT) for x in expand(st, rule, last, 40) if x.year <= last]
        got = [x for x in do("rule", st.strftime(FMT), rule, len(want)) if int(x[:4]) <= last]
        n += 1
        if got != want: bad.append((st, rule, "got", got[:12], "want", want[:12])); continue
        if len(want) > 6 and "COUNT" not in rule:       # and the same from the middle
            k = random.randint(2, len(want) - 2)
            seeks += 1
            got = do("rule", st.strftime(FMT), rule, len(want) - k, want[k])
            if got != want[k:]: bad.append(("seek", st, rule, want[k], "got", got[:12], "want", want[k:][:12]))
        if n % 5 == 0:
            p = do("print", rule); q = do("print", p)
            if p != q or do("rule", st.strftime(FMT), p, len(want)) != do("rule", st.strftime(FMT), rule, len(want)): bad.append(("print", rule, p))
    check("%d rules made up, %d of them also from the middle: as the second opinion" % (n, seeks), not bad, "\n     ".join(map(str, bad)))

    finish()

random.seed(1)

# ---- repetitions: every example of RFC 5545, 3.8.5.3 ------------------------------------------------------
def days(spec, t="090000"):
    """'1997 Sep 2-11,13; Oct 1' ..."""
    o, y, m = [], None, None
    MON = "Jan Feb Mar Apr May Jun Jul Aug Sep Oct Nov Dec".split()
    for w in spec.replace(";", " ").split():
        if w.isdigit() and len(w) == 4: y = int(w)
        elif w in MON: m = MON.index(w) + 1
        else:
            for r in w.split(","):
                a, _, b = r.partition("-")
                for d in range(int(a), int(b or a) + 1): o.append("%04d%02d%02dT%s" % (y, m, d, t))
    return o

def rng(a, b, step=1):
    a, b = D.date(*a), D.date(*b); o = []
    while a <= b: o.append(a.strftime("%Y%m%dT090000")); a += D.timedelta(step)
    return o

S = "19970902T090000"
RFC = [
 ("daily for 10", S, "FREQ=DAILY;COUNT=10", days("1997 Sep 2-11"), 1),
 ("daily until 24 December", S, "FREQ=DAILY;UNTIL=19971224T000000Z", rng((1997,9,2),(1997,12,23)), 1),
 ("every other day", S, "FREQ=DAILY;INTERVAL=2", rng((1997,9,2),(1997,12,3),2), 0),
 ("every 10 days, 5", S, "FREQ=DAILY;INTERVAL=10;COUNT=5", days("1997 Sep 2,12,22 Oct 2,12"), 1),
 ("every day in January, yearly", "19980101T090000", "FREQ=YEARLY;UNTIL=20000131T140000Z;BYMONTH=1;BYDAY=SU,MO,TU,WE,TH,FR,SA", days("1998 Jan 1-31 1999 Jan 1-31 2000 Jan 1-31"), 1),
 ("every day in January, daily", "19980101T090000", "FREQ=DAILY;UNTIL=20000131T140000Z;BYMONTH=1", days("1998 Jan 1-31 1999 Jan 1-31 2000 Jan 1-31"), 1),
 ("weekly for 10", S, "FREQ=WEEKLY;COUNT=10", days("1997 Sep 2,9,16,23,30 Oct 7,14,21,28 Nov 4"), 1),
 ("weekly until 24 December", S, "FREQ=WEEKLY;UNTIL=19971224T000000Z", rng((1997,9,2),(1997,12,23),7), 1),
 ("every other week", S, "FREQ=WEEKLY;INTERVAL=2;WKST=SU", days("1997 Sep 2,16,30 Oct 14,28 Nov 11,25 Dec 9,23 1998 Jan 6,20 Feb 3,17"), 0),
 ("weekly on Tuesday and Thursday, 5 weeks", S, "FREQ=WEEKLY;UNTIL=19971007T000000Z;WKST=SU;BYDAY=TU,TH", days("1997 Sep 2,4,9,11,16,18,23,25,30 Oct 2"), 1),
 ("...the same by COUNT", S, "FREQ=WEEKLY;COUNT=10;WKST=SU;BYDAY=TU,TH", days("1997 Sep 2,4,9,11,16,18,23,25,30 Oct 2"), 1),
 ("every other week MO,WE,FR", "19970901T090000", "FREQ=WEEKLY;INTERVAL=2;UNTIL=19971224T000000Z;WKST=SU;BYDAY=MO,WE,FR", days("1997 Sep 1,3,5,15,17,19,29 Oct 1,3,13,15,17,27,29,31 Nov 10,12,14,24,26,28 Dec 8,10,12,22"), 1),
 ("every other week TU,TH, 8", S, "FREQ=WEEKLY;INTERVAL=2;COUNT=8;WKST=SU;BYDAY=TU,TH", days("1997 Sep 2,4,16,18,30 Oct 2,14,16"), 1),
 ("first Friday, 10", "19970905T090000", "FREQ=MONTHLY;COUNT=10;BYDAY=1FR", days("1997 Sep 5 Oct 3 Nov 7 Dec 5 1998 Jan 2 Feb 6 Mar 6 Apr 3 May 1 Jun 5"), 1),
 ("first Friday until 24 December", "19970905T090000", "FREQ=MONTHLY;UNTIL=19971224T000000Z;BYDAY=1FR", days("1997 Sep 5 Oct 3 Nov 7 Dec 5"), 1),
 ("every other month, first and last Sunday", "19970907T090000", "FREQ=MONTHLY;INTERVAL=2;COUNT=10;BYDAY=1SU,-1SU", days("1997 Sep 7,28 Nov 2,30 1998 Jan 4,25 Mar 1,29 May 3,31"), 1),
 ("second-to-last Monday, 6", "19970922T090000", "FREQ=MONTHLY;COUNT=6;BYDAY=-2MO", days("1997 Sep 22 Oct 20 Nov 17 Dec 22 1998 Jan 19 Feb 16"), 1),
 ("third-to-last day of the month", "19970928T090000", "FREQ=MONTHLY;BYMONTHDAY=-3", days("1997 Sep 28 Oct 29 Nov 28 Dec 29 1998 Jan 29 Feb 26"), 0),
 ("2nd and 15th, 10", S, "FREQ=MONTHLY;COUNT=10;BYMONTHDAY=2,15", days("1997 Sep 2,15 Oct 2,15 Nov 2,15 Dec 2,15 1998 Jan 2,15"), 1),
 ("first and last day, 10", "19970930T090000", "FREQ=MONTHLY;COUNT=10;BYMONTHDAY=1,-1", days("1997 Sep 30 Oct 1,31 Nov 1,30 Dec 1,31 1998 Jan 1,31 Feb 1"), 1),
 ("every 18 months, 10th to 15th", "19970910T090000", "FREQ=MONTHLY;INTERVAL=18;COUNT=10;BYMONTHDAY=10,11,12,13,14,15", days("1997 Sep 10-15 1999 Mar 10-13"), 1),
 ("every Tuesday, every other month", S, "FREQ=MONTHLY;INTERVAL=2;BYDAY=TU", days("1997 Sep 2,9,16,23,30 Nov 4,11,18,25 1998 Jan 6,13,20,27 Mar 3,10,17,24,31"), 0),
 ("yearly in June and July", "19970610T090000", "FREQ=YEARLY;COUNT=10;BYMONTH=6,7", days("1997 Jun 10 Jul 10 1998 Jun 10 Jul 10 1999 Jun 10 Jul 10 2000 Jun 10 Jul 10 2001 Jun 10 Jul 10"), 1),
 ("every other year, January to March", "19970310T090000", "FREQ=YEARLY;INTERVAL=2;COUNT=10;BYMONTH=1,2,3", days("1997 Mar 10 1999 Jan 10 Feb 10 Mar 10 2001 Jan 10 Feb 10 Mar 10 2003 Jan 10 Feb 10 Mar 10"), 1),
 ("every third year, days 1, 100 and 200", "19970101T090000", "FREQ=YEARLY;INTERVAL=3;COUNT=10;BYYEARDAY=1,100,200", days("1997 Jan 1 Apr 10 Jul 19 2000 Jan 1 Apr 9 Jul 18 2003 Jan 1 Apr 10 Jul 19 2006 Jan 1"), 1),
 ("20th Monday of the year", "19970519T090000", "FREQ=YEARLY;BYDAY=20MO", days("1997 May 19 1998 May 18 1999 May 17"), 0),
 ("Monday of week 20", "19970512T090000", "FREQ=YEARLY;BYWEEKNO=20;BYDAY=MO", days("1997 May 12 1998 May 11 1999 May 17"), 0),
 ("every Thursday in March", "19970313T090000", "FREQ=YEARLY;BYMONTH=3;BYDAY=TH", days("1997 Mar 13,20,27 1998 Mar 5,12,19,26 1999 Mar 4,11,18,25"), 0),
 ("every Thursday in summer", "19970605T090000", "FREQ=YEARLY;BYDAY=TH;BYMONTH=6,7,8", days("1997 Jun 5,12,19,26 Jul 3,10,17,24,31 Aug 7,14,21,28 1998 Jun 4,11,18,25 Jul 2,9,16,23,30 Aug 6,13,20,27"), 0),
 ("every Friday the 13th (DTSTART is taken off by EXDATE there)", S, "FREQ=MONTHLY;BYDAY=FR;BYMONTHDAY=13", days("1997 Sep 2 1998 Feb 13 Mar 13 Nov 13 1999 Aug 13 2000 Oct 13"), 0),
 ("the Saturday after the first Sunday", "19970913T090000", "FREQ=MONTHLY;BYDAY=SA;BYMONTHDAY=7,8,9,10,11,12,13", days("1997 Sep 13 Oct 11 Nov 8 Dec 13 1998 Jan 10 Feb 7 Mar 7 Apr 11 May 9 Jun 13"), 0),
 ("US Presidential elections", "19961105T090000", "FREQ=YEARLY;INTERVAL=4;BYMONTH=11;BYDAY=TU;BYMONTHDAY=2,3,4,5,6,7,8", days("1996 Nov 5 2000 Nov 7 2004 Nov 2"), 0),
 ("third of TU,WE,TH", "19970904T090000", "FREQ=MONTHLY;COUNT=3;BYDAY=TU,WE,TH;BYSETPOS=3", days("1997 Sep 4 Oct 7 Nov 6"), 1),
 ("second-to-last weekday", "19970929T090000", "FREQ=MONTHLY;BYDAY=MO,TU,WE,TH,FR;BYSETPOS=-2", days("1997 Sep 29 Oct 30 Nov 27 Dec 30 1998 Jan 29 Feb 26 Mar 30"), 0),
 ("every 3 hours, 9 to 17", S, "FREQ=HOURLY;INTERVAL=3;UNTIL=19970902T210000Z", ["19970902T090000", "19970902T120000", "19970902T150000"], 1),
 ("every 15 minutes, 6", S, "FREQ=MINUTELY;INTERVAL=15;COUNT=6", ["19970902T%s00" % t for t in ("0900", "0915", "0930", "0945", "1000", "1015")], 1),
 ("every hour and a half, 4", S, "FREQ=MINUTELY;INTERVAL=90;COUNT=4", ["19970902T%s00" % t for t in ("0900", "1030", "1200", "1330")], 1),
 ("every 20 minutes, 9:00 to 16:40, daily", S, "FREQ=DAILY;BYHOUR=9,10,11,12,13,14,15,16;BYMINUTE=0,20,40", ["199709%02dT%02d%02d00" % (d, h, m) for d in (2, 3) for h in range(9, 17) for m in (0, 20, 40)], 0),
 ("...and minutely", S, "FREQ=MINUTELY;INTERVAL=20;BYHOUR=9,10,11,12,13,14,15,16", ["199709%02dT%02d%02d00" % (d, h, m) for d in (2, 3) for h in range(9, 17) for m in (0, 20, 40)], 0),
 ("WKST=MO makes a difference", "19970805T090000", "FREQ=WEEKLY;INTERVAL=2;COUNT=4;BYDAY=TU,SU;WKST=MO", days("1997 Aug 5,10,19,24"), 1),
 ("...against WKST=SU", "19970805T090000", "FREQ=WEEKLY;INTERVAL=2;COUNT=4;BYDAY=TU,SU;WKST=SU", days("1997 Aug 5,17,19,31"), 1),
 ("30 February is skipped", "20070115T090000", "FREQ=MONTHLY;BYMONTHDAY=15,30;COUNT=5", days("2007 Jan 15,30 Feb 15 Mar 15,30"), 1),
]
do("local", "EST5EDT,M4.1.0,M10.5.0")      # the America/New_York of the RFC's examples
bad = []
for what, st, rule, want, whole in RFC:
    got = do("rule", st, rule, len(want) + (5 if whole else 0))
    if got != want: bad.append((what, rule, "got", got[:14], "want", want[:14]))
check("RFC 5545: its %d examples of RRULE" % len(RFC), not bad, bad)

check("a rule that never happens ends", do("rule", S, "FREQ=YEARLY;BYMONTH=2;BYMONTHDAY=30", 5) == [S])
check("...and one by the second with an hour that is far, too", len(do("rule", S, "FREQ=SECONDLY;BYMONTH=1;BYHOUR=3;BYMINUTE=0;BYSECOND=0", 4)) == 4)
check("not a rule: refused", [do("rule", S, x, 3) for x in ("", "FREQ=NEVER", "BYDAY=MO", "FREQ=WEEKLY;BYDAY=XX")] == ["bad"] * 4)

# ---- time zones: against the system's -------------------------------------------------------------------
bad = []
ZN = ["America/Argentina/Buenos_Aires", "America/New_York", "Europe/Madrid", "Europe/London", "America/Santiago", "Australia/Lord_Howe", "Asia/Kolkata",
      "Asia/Kathmandu", "Pacific/Auckland", "Pacific/Chatham", "America/St_Johns", "America/Sao_Paulo", "Asia/Tokyo", "Africa/Cairo", "Asia/Jerusalem",
      "America/Havana", "America/Asuncion", "Europe/Dublin", "Pacific/Kiritimati", "Atlantic/Azores", "America/Nuuk", "Europe/Chisinau"]
have = []
for name in ZN:
    z = do("named", name)
    if z < 0: bad.append((name, "unknown")); continue
    have.append((name, z)); zi = zoneinfo.ZoneInfo(name)
    for _ in range(300):
        t = random.randint(utc(2026, 1, 1), utc(2036, 1, 1))
        w = int(D.datetime.fromtimestamp(t, zi).utcoffset().total_seconds())
        if do("off", z, t) != w: bad.append((name, t, do("off", z, t), w)); break
    for _ in range(300):
        # near the changes, where it is hard: a gap or a repeated hour
        d = D.datetime(random.randint(2026, 2035), random.choice([3, 4, 9, 10, 11]), random.randint(1, 30), random.randint(0, 4), random.choice([0, 15, 30, 45]))
        want = int(d.replace(tzinfo=zi).timestamp())        # fold=0: PEP 495 reads both as the RFC does
        got = do("toutc", z, int(d.replace(tzinfo=D.timezone.utc).timestamp()))
        if got != want: bad.append((name, d, got, want)); break
check("%d zones: the offsets and the hours that are not there or come twice" % len(ZN), not bad, bad)
bad = []
for name, z in have:                    # written as a VTIMEZONE and read again
    k = do("vtz", z)
    for _ in range(120):
        t = random.randint(utc(2026, 1, 1), utc(2036, 1, 1))
        if k < 0 or do("off", z, t) != do("off", k, t): bad.append((name, k, t)); break
check("...and what we write of them as a VTIMEZONE says the same", not bad, bad)
same = [("Romance Standard Time", "Europe/Paris"), ("Argentina Standard Time", "America/Argentina/Buenos_Aires"), ("/mozilla.org/20050126_1/Europe/Madrid", "Europe/Madrid"),
        ("Eastern Standard Time", "America/New_York"), ("US/Pacific", "America/Los_Angeles"), ("(UTC-03:00) Ciudad de Buenos Aires", "America/Argentina/Buenos_Aires"), ("GMT+0530", "Asia/Kolkata")]
check("Outlook's names, Mozilla's, and an offset for a name", all(do("off", do("named", a), t) == do("off", do("named", b), t)
      for a, b in same for t in (utc(2026, 1, 15), utc(2026, 7, 15))), [(a, do("named", a)) for a, b in same])
check("a name nobody knows", do("named", "Customized Time Zone") == -1)
names = {}
for r in ("ART3", "<-03>3", "CET-1CEST,M3.5.0,M10.5.0/3", "JST-9", "EST5EDT,M3.2.0,M11.1.0", "UTC0", "<+0545>-5:45", "XYZ7"):
    do("local", r); names[r] = do("localname")
check("the board's rule has a name others know", names["ART3"] == names["<-03>3"] and all("/" in v for k, v in names.items()), names)

# ---- iCalendar --------------------------------------------------------------------------------------------------
do("local", "<-03>3")
NY = """BEGIN:VTIMEZONE\r\nTZID:America/New_York\r\nBEGIN:DAYLIGHT\r\nDTSTART:20070311T020000\r\nTZOFFSETFROM:-0500\r\nTZOFFSETTO:-0400\r\nRRULE:FREQ=YEARLY;BYMONTH=3;BYDAY=2SU\r\nEND:DAYLIGHT\r\nBEGIN:STANDARD\r\nDTSTART:20071104T020000\r\nTZOFFSETFROM:-0400\r\nTZOFFSETTO:-0500\r\nRRULE:FREQ=YEARLY;BYMONTH=11;BYDAY=1SU\r\nEND:STANDARD\r\nEND:VTIMEZONE"""
a = f("a.ics", cal("X-WR-CALNAME:Trabajo\\, y m\u00e1s", "X-APPLE-CALENDAR-COLOR:#34C759FF",
  ev("1", "DTSTART;TZID=America/New_York:20260302T090000", "DTEND;TZID=America/New_York:20260302T100000", "RRULE:FREQ=WEEKLY;COUNT=4", "SUMMARY:Reuni\u00f3n",
     "DESCRIPTION:uno\\ndos\\, tres\\; y una l\u00ednea la", " rga que sigue \\\\ ac\u00e1", "ATTENDEE;CN=\"P\u00e9rez; Ana: ella\";ROLE=REQ-PARTICIPANT:mailto:ana@example.com",
     "BEGIN:VALARM", "ACTION:DISPLAY", "TRIGGER:-PT15M", "END:VALARM", "BEGIN:VALARM", "ACTION:EMAIL", "TRIGGER:-P1D", "SUMMARY:x", "END:VALARM",
     "BEGIN:VALARM", "ACTION:AUDIO", "TRIGGER;RELATED=END:PT0S", "END:VALARM", "BEGIN:VALARM", "ACTION:DISPLAY", "TRIGGER;VALUE=DATE-TIME:20260301T120000Z", "END:VALARM"),
  NY,       # after who names it
  ev("2", "DTSTART;VALUE=DATE:20260310", "DTEND;VALUE=DATE:20260313", "SUMMARY:Viaje", "LOCATION:C\u00f3rdoba", "URL:https://example.com/a,b;c", "COLOR:tomato"),
  ev("3", "DTSTART:20260315T233000Z", "DURATION:PT1H30M", "SUMMARY:En UTC", "STATUS:TENTATIVE"),
  ev("4", "DTSTART:20260316T080000", "SUMMARY:Flotante"),
  ev("5", "DTSTART;TZID=Nada/Que Ver:20260317T080000", "SUMMARY:Zona rara"),
  ev("6", "SUMMARY:sin fecha"),
  "BEGIN:VTODO\r\nUID:7\r\nDUE;VALUE=DATE:20260320\r\nSUMMARY:Pagar\r\nPRIORITY:1\r\nEND:VTODO",
  "BEGIN:VTODO\r\nUID:8\r\nDTSTART:20260320T100000\r\nDUE:20260321T100000\r\nSTATUS:COMPLETED\r\nCOMPLETED:20260319T000000Z\r\nSUMMARY:Hecha\r\nEND:VTODO",
  "BEGIN:VJOURNAL\r\nUID:9\r\nSUMMARY:diario\r\nEND:VJOURNAL"))
r = do("read", a)
check("a calendar read: what it is and how much", r["ok"] and r["whole"] and r["events"] == 5 and r["todos"] == 2 and r["bad"] == 1 and r["dropped"] == 1
      and r["name"] == "Trabajo, y m\u00e1s" and r["color"] == 0x34C759, r)
e = do("ev", 0)
check("a text unfolded and unescaped", e["notes"] == "uno\ndos, tres; y una l\u00ednea larga que sigue \\ ac\u00e1", e["notes"])
check("reminders: before, at the end, at a moment; the e-mail one is kept aside", e["al"] == [[-900, 0, 0, 0], [0, 1, 0, 0], [0, 0, 1, utc(2026, 3, 1, 12)]]
      and "ACTION:EMAIL" in e["extra"] and "ATTENDEE;CN=\"P\u00e9rez; Ana: ella\"" in e["extra"], e)
s = [x for x in do("show", "20260301", "20260401") if x["uid"] == "1"]
check("9:00 in New York, on both sides of their change of hour, in Buenos Aires", [x["at"] for x in s] == ["20260302T110000", "20260309T100000", "20260316T100000", "20260323T100000"], s)
s = {x["title"]: x for x in do("show", "20260310", "20260318") if x["uid"] != "1"}
check("three whole days, a UTC night, a floating time, an unknown zone", s["Viaje"]["all"] == 1 and s["Viaje"]["day1"] - s["Viaje"]["day0"] == 2 and s["En UTC"]["at"] == "20260315T203000"
      and s["En UTC"]["t1"] - s["En UTC"]["t0"] == 5400 and s["Flotante"]["at"] == "20260316T080000" and s["Zona rara"]["at"] == "20260317T080000", s)
check("a day shows what started before it", [x["title"] for x in do("show", "20260312", "20260313")] == ["Viaje"] and do("show", "20260313", "20260314") == [])
t = do("ev", 5), do("ev", 6)
check("tasks: due, done", t[0]["type"] == 1 and t[0]["prio"] == 1 and t[0]["due"] == utc(2026, 3, 20, 3) and t[1]["flags"] & 8 and t[1]["due"] == utc(2026, 3, 21, 13), t)

def everything(n): return [do("ev", i) for i in range(n)]
one = everything(r["n"]), do("show", "20260101", "20270101")
w = out + "/w.ics"; do("write", w)
r2 = do("read", w)
two = everything(r2["n"]), do("show", "20260101", "20270101")
check("written and read again: the same, name, colour and all", one == two and r2["name"] == r["name"] and r2["color"] == r["color"] and r2["bad"] == 0, [(x, y) for x, y in zip(one[0], two[0]) if x != y])
txt = open(w, "rb").read()
check("...in lines of 75 bytes at most, ended in CRLF, none cut inside a letter", all(len(l) <= 75 for l in txt.split(b"\r\n")) and b"\n" not in txt.replace(b"\r\n", b"")
      and all(l.decode("utf-8") is not None for l in txt.split(b"\r\n")) and b"TZID:America/New_York" in txt, max(txt.split(b"\r\n"), key=len))
do("write", out + "/w2.ics")
check("...and writing again changes nothing", open(out + "/w2.ics", "rb").read() == txt)

# exceptions
x = f("x.ics", cal(ev("s", "DTSTART:20260105T100000", "DTEND:20260105T110000", "RRULE:FREQ=DAILY;COUNT=6", "EXDATE:20260106T100000,20260107T100000", "SUMMARY:serie"),
  ev("s", "RECURRENCE-ID:20260108T100000", "DTSTART:20260108T180000", "DTEND:20260108T190000", "SUMMARY:movida"),
  ev("s", "RECURRENCE-ID:20260109T100000", "DTSTART:20260109T100000", "STATUS:CANCELLED", "SUMMARY:serie"),
  ev("h", "DTSTART:20260201T100000", "RDATE:20260203T120000,20260205T100000", "SUMMARY:sueltas"),
  ev("p", "DTSTART;TZID=America/New_York:20260706T090000", "RRULE:FREQ=DAILY;COUNT=3", "SUMMARY:zonas"),
  ev("p", "RECURRENCE-ID:20260707T130000Z", "DTSTART:20260707T150000Z", "SUMMARY:zonas2")))
do("read", x)
s = do("show", "20260101", "20260201")
check("EXDATE, one moved, one cancelled", [(q["at"], q["title"]) for q in s] == [("20260105T100000", "serie"), ("20260108T180000", "movida"), ("20260110T100000", "serie")], s)
check("RDATE", [q["at"] for q in do("show", "20260201", "20260301")] == ["20260201T100000", "20260203T120000", "20260205T100000"])
check("an exception told in UTC of a series in New York", [(q["at"], q["title"]) for q in do("show", "20260701", "20260801")] ==
      [("20260706T100000", "zonas"), ("20260707T120000", "zonas2"), ("20260708T100000", "zonas")], do("show", "20260701", "20260801"))

# files as they come in the wild
u = "BEGIN:VCALENDAR\nBEGIN:VEVENT\nSUMMARY:sin uid ni CR\nDTSTART:20260101T100000\nEND:VEVENT\nEND:VCALENDAR"
r = do("read", f("b.ics", b"\xef\xbb\xbf" + u.encode())); a1 = do("ev", 0)["uid"]
check("a BOM, bare LF, no UID (it gets one, the same each time)", r["ok"] and r["events"] == 1 and a1 and do("read", f("b.ics", u))["ok"] and do("ev", 0)["uid"] == a1, r)
do("read", f("l.ics", u.replace("sin uid", "Mu\u00f1oz"), "latin-1"))
check("Latin-1", do("ev", 0)["title"] == "Mu\u00f1oz ni CR", do("ev", 0))
r = do("read", f("web.ics", "<!DOCTYPE html>\n<html>\n" + "<p>x</p>\n" * 50))
check("a web page: not a calendar", not r["ok"] and not r["ics"], r)
r = do("read", f("cut.ics", cal(ev("1", "DTSTART:20260101", "SUMMARY:a"), ev("2", "DTSTART:20260102", "SUMMARY:b"))[:-60]))
check("a file cut in the middle: told apart", r["ics"] and not r["whole"] and r["events"] == 1, r)
r = do("read", f("old.ics", cal(ev("1", "DTSTART:20200101T100000Z", "SUMMARY:vieja"), ev("2", "DTSTART:20200101T100000Z", "RRULE:FREQ=WEEKLY", "SUMMARY:sigue"),
      ev("3", "DTSTART:20200101T100000Z", "RRULE:FREQ=WEEKLY;UNTIL=20200301T000000Z", "SUMMARY:termin\u00f3"), ev("4", "DTSTART:20260101T100000Z", "SUMMARY:nueva", "X-ALGO:1"))), 1, utc(2025, 6, 1))
check("a subscription: what ended long ago is left out, and what we do not read", r["events"] == 2 and r["dropped"] == 2 and do("ev", 1)["extra"] == "", r)
for i in range(400):                    # damaged files: anything but a crash (ASan is looking)
    b = bytearray(open(random.choice([a, x, w]), "rb").read())
    for _ in range(random.randint(1, 12)):
        k = random.randrange(len(b))
        c = random.random()
        if c < .5: b[k] = random.randrange(256)
        elif c < .75: del b[k:k + random.randint(1, 40)]
        else: b[k:k] = random.choice([b"\r\n", b"BEGIN:VEVENT\r\n", b"END:VALARM\r\n", b"99999999999", b'"', b";", b":"])
    r = do("read", f("z.ics", bytes(b))); do("show", "20250101", "20280101"); do("write", out + "/z2.ics")
check("400 damaged files: read or refused, never a crash", True)
check("durations", [do("dur", s) for s in ("P1DT2H", "-PT15M", "P2W", "+PT0S", "P", "15M", "PT")] == [[1, 1, 7200], [1, 0, -900], [1, 14, 0], [1, 0, 0], [0, 0, 0], [0, 0, 0], [0, 0, 0]])

# ---- an event across the change of hour
do("local", "CET-1CEST,M3.5.0,M10.5.0/3")
do("read", f("c.ics", cal(ev("n", "DTSTART;TZID=Europe/Madrid:20260327T230000", "DTEND;TZID=Europe/Madrid:20260328T070000", "RRULE:FREQ=DAILY;COUNT=4", "SUMMARY:noche"),
                          ev("d", "DTSTART;VALUE=DATE:20260329", "SUMMARY:domingo"))))
s = do("show", "20260327", "20260402")
check("the night the clock moves: each keeps its 8 hours and starts at 23:00", [(q["at"], q["t1"] - q["t0"]) for q in s if q["uid"] == "n"] ==
      [("202603%02dT230000" % d, 28800) for d in (27, 28, 29, 30)], s)
check("...and that Sunday lasts 23 hours", [q["t1"] - q["t0"] for q in s if q["uid"] == "d"] == [23 * 3600], s)

# ---- changing a series ------------------------------------------------------------------------------------------
do("local", "<-03>3")
SER = f("s.ics", cal(ev("s", "DTSTART:20260105T100000", "DTEND:20260105T110000", "RRULE:FREQ=WEEKLY;BYDAY=MO,WE;COUNT=8", "EXDATE:20260114T100000", "SUMMARY:serie"),
                     ev("s", "RECURRENCE-ID:20260119T100000", "DTSTART:20260119T150000", "DTEND:20260119T160000", "SUMMARY:tarde")))
def seen(a="20260101", b="20260401"): return [(q["at"][2:8] + q["at"][8:11], q["title"]) for q in do("show", a, b)]
BASE = [("260105T10", "serie"), ("260107T10", "serie"), ("260112T10", "serie"), ("260119T15", "tarde"), ("260121T10", "serie"), ("260126T10", "serie"), ("260128T10", "serie")]
def fresh():
    do("read", SER)
    return seen()
check("a series of 8, one off and one moved", fresh() == BASE, seen())
fresh(); do("del", "s", "20260112T100000", 0)
check("only this one, off", seen() == [x for x in BASE if x[0] != "260112T10"], seen())
fresh(); do("del", "s", "20260119T100000", 0)
check("...one that had been moved", seen() == [x for x in BASE if x[1] != "tarde"], seen())
fresh(); do("del", "s", "20260119T100000", 1)
check("this and the ones after, off", seen() == BASE[:3], seen())
fresh(); do("del", "s", "20260119T100000", 2)
check("all, off, exceptions too", do("ev", 0) is None)
fresh(); do("put", "s", "20260107T100000", 0, "20260108T120000", "sola", "-")
check("only this one, moved to another day", seen() == [BASE[0], ("260108T12", "sola")] + BASE[2:], seen())
fresh(); do("put", "s", "20260112T100000", 1, "20260112T113000", "luego", "-")
got = seen()
check("this and the ones after: another time; what was off stays off and what was moved, moved", got == BASE[:2] +
      [("260112T11", "luego"), ("260119T15", "tarde"), ("260121T11", "luego"), ("260126T11", "luego"), ("260128T11", "luego")], got)
fresh(); do("put", "s", "20260112T100000", 2, "20260112T090000", "todas", "-")
check("all of them: an hour before, from the first", seen() == [(d.replace("T10", "T09"), "todas" if t == "serie" else t) for d, t in BASE], seen())
fresh(); do("put", "s", "20260112T100000", 2, "20260112T100000", "diaria", "FREQ=DAILY;COUNT=5")
check("all of them, another rule: from the first", seen() == [("2601%02dT10" % d, "diaria") for d in range(5, 10)], seen())
fresh(); do("put", "s", "20260112T100000", 1, "20260112T100000", "mensual", "FREQ=MONTHLY;COUNT=2")
check("another rule from this one on", seen() == BASE[:2] + [("260112T10", "mensual"), ("260212T10", "mensual")], seen())
fresh(); do("put", "s", "20260107T100000", 2, "20260107", "entero", "-")
s = do("show", "20260101", "20260201")
check("all of them, whole days", len(s) == 8 and all(q["all"] for q in s) and s[0]["at"] == "20260105T000000", s)
do("write", w); k = do("show", "20260101", "20260301"); do("read", w)
check("...and it survives being written", do("show", "20260101", "20260301") == k)
do("read", f("fv.ics", cal(ev("v", "DTSTART;TZID=America/New_York:20260301T220000", "DTEND;TZID=America/New_York:20260301T230000", "RRULE:FREQ=DAILY", "SUMMARY:v"))))
do("del", "v", "20260310T220000", 1)
check("cut in another zone, near midnight", len(do("show", "20260201", "20260501")) == 9, seen("20260201", "20260501"))

# ---- importing twice
do("read", a); n0 = do("read", a)["n"]
check("the same file imported again: nothing twice", do("merge", a) == [0, 0, n0], n0)
b2 = open(a, "rb").read().replace(b"SUMMARY:Viaje", b"SEQUENCE:3\r\nSUMMARY:Viaje largo").decode()
check("...one of them newer: updated", do("merge", f("a2.ics", b2)) == [0, 1, n0 - 1] and any(q["title"] == "Viaje largo" for q in do("show", "20260301", "20260401")))

# ---- tasks -------------------------------------------------------------------------------------------------------------
def todo(uid, *l): return "\r\n".join(["BEGIN:VTODO", "UID:" + uid] + list(l) + ["END:VTODO"])
T = f("t.ics", cal(todo("r", "DTSTART;VALUE=DATE:20260105", "DUE;VALUE=DATE:20260105", "RRULE:FREQ=WEEKLY", "SUMMARY:regar"), todo("u", "SUMMARY:una vez"),
                   todo("k", "DTSTART;VALUE=DATE:20260105", "DUE;VALUE=DATE:20260105", "RRULE:FREQ=DAILY;COUNT=2", "SUMMARY:dos")))
do("read", T)
r = do("done", "r", 1, utc(2026, 1, 5, 15)); e = do("ev", 0); d = do("ev", 3)
check("a weekly task done: one finished, and the next is in a week", r == 0 and e["start"] == "20260112T000000" and not e["flags"] & 8 and d["flags"] & 8 and d["title"] == "regar" and d["rule"] == "", (e, d))
do("done", "r", 1, utc(2026, 2, 4, 15))
check("...done three weeks late: the next is after today", do("ev", 0)["start"] == "20260209T000000", do("ev", 0))
check("one that is not repeated: done, and undone", do("done", "u", 1, utc(2026, 1, 5)) == 1 and do("ev", 1)["pct"] == 100 and do("done", "u", 0, utc(2026, 1, 5)) == 0 and do("ev", 1)["flags"] == 0)
r = [do("done", "k", 1, utc(2026, 1, 5, 15)), do("done", "k", 1, utc(2026, 1, 6, 15))]
check("...the last of a series: done", r == [0, 1], r)
n = do("write", w); r = do("read", w)
check("...and written, a repeated one with its DTSTART", r["todos"] == r["n"] and do("ev", 0)["start"] == "20260209T000000" and do("ev", 0)["rule"] == "FREQ=WEEKLY", r)

# ---- birthdays -------------------------------------------------------------------------------------------------------------
do("clear")
check("the next birthday and the age", do("bday", 1985, 4, 12, 0, "20260413") == [1, "20270412T000000", 42] and do("bday", 1985, 4, 12, 0, "20260412") == [1, "20260412T000000", 41])
check("no year: no age", do("bday", 0, 7, 1, 0, "20260101") == [1, "20260701T000000", -1])
check("29 February: the 28th, and the 29th when there is one", do("bday", 2000, 2, 29, 0, "20260101")[1:] == ["20260228T000000", 26] and do("bday", 2000, 2, 29, 0, "20280101")[1] == "20280229T000000")
check("...or 1 March for who prefers it", do("bday", 2000, 2, 29, 1, "20260101")[1] == "20260301T000000" and do("bday", 2000, 2, 29, 1, "20280101")[1] == "20280229T000000")
check("not a date", do("bday", 2001, 2, 29, 0, "20260101")[0] == 0 and do("bday", 0, 2, 30, 0, "20260101")[0] == 0 and do("bday", 0, 2, 29, 0, "20260101")[0] == 1)
do("clear"); do("bday", 2000, 2, 29, 0, "20260101"); do("bday", 2004, 2, 29, 1, "20260101")
def bd(y): return [(q["at"][4:8], q["age"]) for q in do("show", "%d0101" % y, "%d0101" % (y + 1))]
one = [bd(y) for y in (2026, 2027, 2028)]
check("...on the calendar too, every year", one == [[("0228", 26), ("0301", 22)], [("0228", 27), ("0301", 23)], [("0229", 28), ("0229", 24)]], one)
do("write", w); do("read", w)
check("...written as a rule any calendar reads", [bd(y) for y in (2026, 2027, 2028)] == one and b"RRULE:FREQ=YEARLY;BYMONTH=2;BYMONTHDAY=-1" in open(w, "rb").read(), open(w).read())

# ---- vCard --------------------------------------------------------------------------------------------------------------------
v = """BEGIN:VCARD\r
VERSION:3.0\r
N:P\u00e9rez;Ana;Mar\u00eda;;\r
FN:Ana P\u00e9rez\r
PHOTO;ENCODING=b;TYPE=JPEG:""" + "\r\n ".join(["/9j/4AAQSkZJRgABAQAAAQABAAD" * 3] * 200) + """\r
BDAY:1985-04-12\r
END:VCARD\r
BEGIN:VCARD\r
VERSION:3.0\r
item1.FN:Luis\\, el de abajo\r
BDAY;X-APPLE-OMIT-YEAR=1604:1604-02-29\r
END:VCARD\r
BEGIN:VCARD\r
VERSION:4.0\r
FN:Bruno\r
BDAY:--0703\r
END:VCARD\r
BEGIN:VCARD\r
VERSION:2.1\r
N;CHARSET=UTF-8;ENCODING=QUOTED-PRINTABLE:Mu=C3=B1oz;Jos=C3=A9;;;\r
BDAY:19700101\r
END:VCARD\r
BEGIN:VCARD\r
VERSION:3.0\r
FN:Sin fecha\r
END:VCARD\r
BEGIN:VCARD\r
VERSION:4.0\r
FN:En texto\r
BDAY;VALUE=text:circa 1800\r
END:VCARD\r
BEGIN:VCARD\r
VERSION:2.1\r
FN;ENCODING=QUOTED-PRINTABLE:Un nombre=\r
 largo=20cortado\r
BDAY:2001-12-31T00:00:00Z\r
END:VCARD\r
"""
r = do("vcf", f("c.vcf", v))
check("vCard 2.1, 3.0 and 4.0: names and birthdays", r["cards"] == 7 and [(q["name"], q["y"], q["m"], q["d"]) for q in r["b"]] ==
      [("Ana P\u00e9rez", 1985, 4, 12), ("Luis, el de abajo", 0, 2, 29), ("Bruno", 0, 7, 3), ("Jos\u00e9 Mu\u00f1oz", 1970, 1, 1), ("Un nombre largo cortado", 2001, 12, 31)], r)
for i in range(200):
    b = bytearray(v.encode())
    for _ in range(6): b[random.randrange(len(b))] = random.randrange(256)
    do("vcf", f("z.vcf", bytes(b)))
check("...200 damaged ones: never a crash", do("vcf", f("z.vcf", b"\xff\xd8" * 9000))["cards"] == 0)

# ---- the rest
check("side by side", do("spans", "60-120,60-120,90-150,150-200,300-360,320-330,330-340") == [[0, 3], [1, 3], [2, 3], [0, 1], [0, 2], [1, 2], [1, 2]], do("spans", "60-120,60-120,90-150,150-200,300-360,320-330,330-340"))
check("a search does not mind accents or capitals", do("has", "Reuni\u00f3n en C\u00d3RDOBA", "cordoba") and do("has", "Reunion", "Reuni\u00f3n") and not do("has", "abc", "abd"))
check("the number of the week", all(do("week", d.strftime("%Y%m%d")) == d.isocalendar()[1] for d in (D.date(2020, 12, 25) + D.timedelta(k) for k in range(800))))

finish()
