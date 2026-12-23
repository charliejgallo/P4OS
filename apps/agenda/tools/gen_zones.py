#!/usr/bin/env python3
"""P4OS - Agenda: writes main/agd_zones.c, the time zones by name.

A calendar says DTSTART;TZID=America/New_York and nearly always brings the
zone's rules with it (VTIMEZONE). This table is for when it does not, and
to give a name to the board's own zone, which P4OS keeps as a POSIX rule.

The rules are the last line of each file of the system's tz database
(/usr/share/zoneinfo, public domain): the one in force from now on. The
Windows names are Outlook's and Exchange's, by CLDR's mapping.

    python3 apps/agenda/tools/gen_zones.py
"""
import os

ROOT = '/usr/share/zoneinfo'
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'main', 'agd_zones.c')

# When several names share the board's rule, the one a person would expect.
FIRST = ['America/Argentina/Buenos_Aires', 'America/Santiago', 'America/Mexico_City', 'America/New_York',
         'America/Chicago', 'America/Denver', 'America/Los_Angeles', 'America/Bogota', 'America/Caracas',
         'Europe/Madrid', 'Europe/London', 'Europe/Athens', 'Europe/Lisbon', 'Europe/Moscow', 'Asia/Tokyo',
         'Asia/Shanghai', 'Asia/Kolkata', 'Asia/Dubai', 'Asia/Karachi', 'Asia/Dhaka', 'Asia/Bangkok',
         'Australia/Sydney', 'Australia/Brisbane', 'Australia/Adelaide', 'Australia/Darwin', 'Pacific/Auckland',
         'Atlantic/Azores', 'Africa/Johannesburg', 'Africa/Nairobi', 'Africa/Lagos']

WINDOWS = """
Argentina Standard Time=America/Argentina/Buenos_Aires|SA Eastern Standard Time=America/Cayenne
E. South America Standard Time=America/Sao_Paulo|Bahia Standard Time=America/Bahia
Montevideo Standard Time=America/Montevideo|Paraguay Standard Time=America/Asuncion
Pacific SA Standard Time=America/Santiago|Magallanes Standard Time=America/Punta_Arenas
SA Western Standard Time=America/La_Paz|Central Brazilian Standard Time=America/Cuiaba
Venezuela Standard Time=America/Caracas|SA Pacific Standard Time=America/Bogota
Tocantins Standard Time=America/Araguaina|Greenland Standard Time=America/Nuuk
Atlantic Standard Time=America/Halifax|Newfoundland Standard Time=America/St_Johns
Eastern Standard Time=America/New_York|US Eastern Standard Time=America/Indiana/Indianapolis
Eastern Standard Time (Mexico)=America/Cancun|Cuba Standard Time=America/Havana
Haiti Standard Time=America/Port-au-Prince|Turks And Caicos Standard Time=America/Grand_Turk
Central Standard Time=America/Chicago|Central Standard Time (Mexico)=America/Mexico_City
Central America Standard Time=America/Guatemala|Canada Central Standard Time=America/Regina
Easter Island Standard Time=Pacific/Easter|Mountain Standard Time=America/Denver
Mountain Standard Time (Mexico)=America/Mazatlan|US Mountain Standard Time=America/Phoenix
Yukon Standard Time=America/Whitehorse|Pacific Standard Time=America/Los_Angeles
Pacific Standard Time (Mexico)=America/Tijuana|Alaskan Standard Time=America/Anchorage
Aleutian Standard Time=America/Adak|Hawaiian Standard Time=Pacific/Honolulu
Azores Standard Time=Atlantic/Azores|Cape Verde Standard Time=Atlantic/Cape_Verde
UTC=Etc/UTC|GMT Standard Time=Europe/London|Greenwich Standard Time=Atlantic/Reykjavik
Morocco Standard Time=Africa/Casablanca|W. Europe Standard Time=Europe/Berlin
Central Europe Standard Time=Europe/Budapest|Romance Standard Time=Europe/Paris
Central European Standard Time=Europe/Warsaw|W. Central Africa Standard Time=Africa/Lagos
GTB Standard Time=Europe/Bucharest|FLE Standard Time=Europe/Kiev
E. Europe Standard Time=Europe/Chisinau|Kaliningrad Standard Time=Europe/Kaliningrad
Egypt Standard Time=Africa/Cairo|South Africa Standard Time=Africa/Johannesburg
Israel Standard Time=Asia/Jerusalem|Jordan Standard Time=Asia/Amman|Middle East Standard Time=Asia/Beirut
Syria Standard Time=Asia/Damascus|Libya Standard Time=Africa/Tripoli|Namibia Standard Time=Africa/Windhoek
Turkey Standard Time=Europe/Istanbul|Arabic Standard Time=Asia/Baghdad|Arab Standard Time=Asia/Riyadh
Belarus Standard Time=Europe/Minsk|Russian Standard Time=Europe/Moscow
E. Africa Standard Time=Africa/Nairobi|Iran Standard Time=Asia/Tehran|Arabian Standard Time=Asia/Dubai
Azerbaijan Standard Time=Asia/Baku|Georgian Standard Time=Asia/Tbilisi|Caucasus Standard Time=Asia/Yerevan
Mauritius Standard Time=Indian/Mauritius|Russia Time Zone 3=Europe/Samara
Afghanistan Standard Time=Asia/Kabul|West Asia Standard Time=Asia/Tashkent
Ekaterinburg Standard Time=Asia/Yekaterinburg|Pakistan Standard Time=Asia/Karachi
India Standard Time=Asia/Kolkata|Sri Lanka Standard Time=Asia/Colombo|Nepal Standard Time=Asia/Kathmandu
Central Asia Standard Time=Asia/Almaty|Bangladesh Standard Time=Asia/Dhaka
Omsk Standard Time=Asia/Omsk|Myanmar Standard Time=Asia/Yangon|SE Asia Standard Time=Asia/Bangkok
N. Central Asia Standard Time=Asia/Novosibirsk|North Asia Standard Time=Asia/Krasnoyarsk
China Standard Time=Asia/Shanghai|North Asia East Standard Time=Asia/Irkutsk
Singapore Standard Time=Asia/Singapore|W. Australia Standard Time=Australia/Perth
Taipei Standard Time=Asia/Taipei|Ulaanbaatar Standard Time=Asia/Ulaanbaatar
Aus Central W. Standard Time=Australia/Eucla|Tokyo Standard Time=Asia/Tokyo|Korea Standard Time=Asia/Seoul
Yakutsk Standard Time=Asia/Yakutsk|Cen. Australia Standard Time=Australia/Adelaide
AUS Central Standard Time=Australia/Darwin|E. Australia Standard Time=Australia/Brisbane
AUS Eastern Standard Time=Australia/Sydney|West Pacific Standard Time=Pacific/Port_Moresby
Tasmania Standard Time=Australia/Hobart|Vladivostok Standard Time=Asia/Vladivostok
Lord Howe Standard Time=Australia/Lord_Howe|Central Pacific Standard Time=Pacific/Guadalcanal
Magadan Standard Time=Asia/Magadan|Norfolk Standard Time=Pacific/Norfolk
New Zealand Standard Time=Pacific/Auckland|Fiji Standard Time=Pacific/Fiji
Chatham Islands Standard Time=Pacific/Chatham|Tonga Standard Time=Pacific/Tongatapu
Samoa Standard Time=Pacific/Apia|Line Islands Standard Time=Pacific/Kiritimati
"""

SKIP = ('posix', 'right', 'SystemV')


def rules():
    z = {}
    for d, _, fs in os.walk(ROOT):
        for f in fs:
            with open(os.path.join(d, f), 'rb') as fh:
                b = fh.read()
            name = os.path.relpath(os.path.join(d, f), ROOT)
            if b[:4] != b'TZif' or b[4:5] == b'\0' or name.startswith(SKIP) or name in ('Factory', 'posixrules'):
                continue
            z[name] = b.rstrip(b'\n').rsplit(b'\n', 1)[-1].decode('ascii')
    return z


def main():
    z = rules()
    win = {}
    for part in WINDOWS.replace('\n', '|').split('|'):
        if part.strip():
            k, v = part.split('=')
            win[k.strip()] = z[v.strip()]
    table = [(n, z[n]) for n in FIRST]
    table += sorted((n, r) for n, r in z.items() if n not in FIRST)
    table += sorted(win.items())
    posix = sorted({r for _, r in table})
    with open(OUT, 'w') as o:
        o.write('/* P4OS - Agenda: the time zones by name. Written by apps/agenda/tools/gen_zones.py\n'
                ' * from the tz database (public domain) and CLDR\'s Windows names: do not edit. */\n'
                '#include "agd.h"\n\nconst char *const agd_zone_rules[] = {\n')
        for r in posix:
            o.write('    "%s",\n' % r)
        o.write('};\n\nconst agd_zone_name_t agd_zone_names[] = {\n')
        for n, r in table:
            o.write('    { "%s", %d },\n' % (n, posix.index(r)))
        o.write('};\n\nconst int agd_zone_names_n = %d;\n' % len(table))
    print('%d names, %d rules' % (len(table), len(posix)))


if __name__ == '__main__':
    main()
