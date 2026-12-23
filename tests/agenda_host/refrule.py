"""RFC 5545's table of what each BY part does, day by day: slow, simple and
written apart from the engine, to check it against."""
import datetime as D

WD = ["MO", "TU", "WE", "TH", "FR", "SA", "SU"]

def parse(s):
    r = {}
    for p in s.split(";"):
        k, v = p.split("=")
        r[k] = v
    return r

def ints(r, k): return [int(x) for x in r[k].split(",")] if k in r else None

def dim(y, m): return ((D.date(y + (m == 12), m % 12 + 1, 1)) - D.date(y, m, 1)).days

def week1(y, wkst):
    j4 = D.date(y, 1, 4)
    return j4 - D.timedelta((j4.weekday() - wkst) % 7)

def weekno(d, wkst):
    for y in (d.year + 1, d.year, d.year - 1):
        w = week1(y, wkst)
        if d >= w: return y, (d - w).days // 7 + 1, (week1(y + 1, wkst) - w).days // 7

def expand(start, rule, until_year, limit):
    """start: datetime (naive). Yields datetimes, start first."""
    r = parse(rule)
    f, n = r["FREQ"], int(r.get("INTERVAL", 1))
    wkst = WD.index(r.get("WKST", "MO"))
    count = int(r["COUNT"]) if "COUNT" in r else None
    until = D.datetime.strptime(r["UNTIL"][:15].ljust(15, "0") if "T" in r["UNTIL"] else r["UNTIL"] + "T235959", "%Y%m%dT%H%M%S") if "UNTIL" in r else None
    bm, bmd, byd, bwn, bsp = (ints(r, k) for k in ("BYMONTH", "BYMONTHDAY", "BYYEARDAY", "BYWEEKNO", "BYSETPOS"))
    bh, bmi, bs = ints(r, "BYHOUR"), ints(r, "BYMINUTE"), ints(r, "BYSECOND")
    bd = None
    if "BYDAY" in r:
        bd = [(int(x[:-2]) if x[:-2] else 0, WD.index(x[-2:])) for x in r["BYDAY"].split(",")]
    if not (bmd or byd or bwn or bd):
        if f == "YEARLY":
            if not bm: bm = [start.month]
            bmd = [start.day]
        elif f == "MONTHLY": bmd = [start.day]
        elif f == "WEEKLY": bd = [(0, start.weekday())]
    elif f == "YEARLY" and bwn and not (bmd or byd or bd): bd = [(0, start.weekday())]

    def day_ok(d):
        if bm and d.month not in bm: return False
        ml, yl = dim(d.year, d.month), 366 if dim(d.year, 2) == 29 else 365
        if bmd and not (d.day in bmd or d.day - ml - 1 in bmd): return False
        yd = d.timetuple().tm_yday
        if byd and not (yd in byd or yd - yl - 1 in byd): return False
        if bwn:
            y, w, last = weekno(d, wkst)
            if not (w in bwn or w - last - 1 in bwn): return False
        if bd:
            for o, w in bd:
                if d.weekday() != w: continue
                if not o or f not in ("MONTHLY", "YEARLY") or (f == "YEARLY" and bwn): return True
                if f == "MONTHLY" or bm: a, b = (d.day - 1) // 7 + 1, -((ml - d.day) // 7 + 1)
                else: a, b = (yd - 1) // 7 + 1, -((yl - yd) // 7 + 1)
                if o in (a, b): return True
            return False
        return True

    ONE = D.timedelta(1)
    def periods():
        """each period's candidate datetimes, in order"""
        d0 = start.date()
        hs, ms, ss = bh or [start.hour], bmi or [start.minute], bs or [start.second]
        times = [D.time(h, m, s) for h in sorted(set(hs)) for m in sorted(set(ms)) for s in sorted(set(ss))]
        if f in ("YEARLY", "MONTHLY", "WEEKLY", "DAILY"):
            k = 0
            while True:
                if f == "YEARLY":
                    y = d0.year + k * n
                    if y > until_year: return
                    # with BYWEEKNO too: the RFC does not say whose the days of
                    # week 1 that fall in December are; the year they fall in
                    a, b = D.date(y, 1, 1), D.date(y + 1, 1, 1)
                elif f == "MONTHLY":
                    q = d0.year * 12 + d0.month - 1 + k * n
                    y, m = q // 12, q % 12 + 1
                    if y > until_year: return
                    a = D.date(y, m, 1); b = a + D.timedelta(dim(y, m))
                elif f == "WEEKLY":
                    a = d0 - D.timedelta((d0.weekday() - wkst) % 7) + D.timedelta(7 * n * k); b = a + 7 * ONE
                    if a.year > until_year: return
                else:
                    a = d0 + D.timedelta(n * k); b = a + ONE
                    if a.year > until_year: return
                k += 1
                out, d = [], a
                while d < b:
                    if day_ok(d): out += [D.datetime.combine(d, t) for t in times]
                    d += ONE
                yield out
        else:
            step = {"HOURLY": 3600, "MINUTELY": 60, "SECONDLY": 1}[f]
            t = start.replace(minute=0, second=0) if step == 3600 else start.replace(second=0) if step == 60 else start
            while t.year <= until_year:
                ok = day_ok(t.date()) and not (bh and t.hour not in bh) and not (step < 3600 and bmi and t.minute not in bmi) and not (step == 1 and bs and t.second not in bs)
                if not ok: yield []
                elif step == 3600: yield [t.replace(minute=m, second=s) for m in sorted(set(ms)) for s in sorted(set(ss))]
                elif step == 60: yield [t.replace(second=s) for s in sorted(set(ss))]
                else: yield [t]
                t += D.timedelta(seconds=step * n)

    got = 1
    yield start
    for c in periods():
        if bsp: c = [x for i, x in enumerate(c) if i + 1 in bsp or i - len(c) in bsp]
        for x in c:
            if x <= start: continue
            if until and x > until: return
            if (count and got >= count) or got >= limit: return
            got += 1
            yield x
        if (count and got >= count) or got >= limit: return
