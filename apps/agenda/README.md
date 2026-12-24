# Agenda

A calendar with events, tasks, birthdays and reminders for P4OS
(`aos.agenda`). It keeps everything on the card as iCalendar files, follows
calendars kept elsewhere (Google, iCloud, Outlook) through their `.ics`
address, and has a page in the portal to use it from a computer. The
system's own Calendar, which shows the month, stays as it is.

![Today](../../docs/img/app-agenda.png)
![The week](../../docs/img/app-agenda-week.png)
![An event](../../docs/img/app-agenda-event.png)
![Landscape: the month beside the day](../../docs/img/land-agenda.png)
![The portal's page](../../docs/img/web-agenda.jpg)

## Using it

- **Today** shows the day and the next ones, with the tasks due. **Week**
  and **Month** move with a swipe or the arrows. Touching an hour of the
  week, or a day of the month twice, makes an event there.
- **Events:** title, place, notes, a color of its own or its calendar's,
  all day or with a time, over several days, and up to six reminders. They
  repeat every so many days, weeks (on the days chosen), months (day 15, the
  third Tuesday, the last day) or years; for ever, until a day, or a number
  of times. Changing or deleting one of a series asks: only this one, this
  and the following, or all of them.
- **Tasks:** lists, priority, a due day or hour, repetition. Ticking one
  that repeats leaves it done and notes the next.
- **Birthdays** tell the age when the year is known. Somebody born on
  February 29 is celebrated on the 28th or on March 1 in other years, as
  Settings says.
- **Files:** Settings, "Bring in a file" (or the file touched in the Files
  app) takes an `.ics` (events and tasks, into a calendar or a new one) or a
  `.vcf` (the birthdays of the contacts a phone exports). Bringing the same file again updates and does not
  repeat. "Export" leaves an `.ics` at the card's root.
- **Subscriptions:** Settings, "Subscribe to a calendar", or more
  comfortably the portal's page. Google calls it *secret address in iCal
  format*, iCloud *public calendar*, Outlook *publish calendar* (the ICS
  link). It is read-only, and updated as often as chosen (two hours to
  begin with). A failed update keeps the previous copy and says why.

## When a reminder rings, and when it cannot

With "Remind with the app closed" on (it is, to begin with), Agenda starts
with the board and waits in the background; a reminder is a notice of the
system with its sound, over any app or on the lock screen, and in Agenda
itself a sheet with the snooze times. A notice touched opens the event,
where it can be snoozed too. "Insist until I see it" keeps
beeping for a minute, or until it is looked at.

It cannot ring:

- with the board off. When it starts, a notice says how many went by and
  Today has the list;
- after the app is closed from the open apps, by a change of language or by
  the Store updating it, until it is opened again or the board restarts. A
  notice says so when it is closed;
- while the board does not know the time.

And it shows without sound with Do Not Disturb on, the notices muted or the
volume at zero. Each of these is said on Today and in Settings, "Next
reminders", which also lists what is due to ring in the next 24 hours.

## What it keeps

| On the card | What |
|---|---|
| `data/agenda/personal.ics`, `tareas.ics`, `cumples.ics`, `cal<N>.ics` | a calendar, a list or the birthdays each, whole: name and color are inside |
| `data/agenda/*.ics.bak` | the one before the last change |
| `data/agenda/subs/s<N>.ics` | the last good copy of a subscription |
| `data/agenda/agenda.cfg`, `remind.txt` | the settings; what was snoozed and up to when reminders were seen |

A file is written beside itself, flushed, and then takes the name; a power
cut leaves the old one or the new one. A file that cannot be read is never
written over. An `.ics` copied into the folder from a computer shows up as
a calendar the next time the app starts.

A subscription's address lets anyone read that calendar, so it is treated as
a password: it is in the preference `sec_ag_sub<N>` and nowhere else (not
the log, not the card, not the portal's page, which only shows the host).
A backup without secrets leaves it out, and the subscription then asks for
it again.

The system's copy to a pendrive takes `data/`, and Agenda with it. The
`.p4bak` file has the preferences and not the apps' files: to keep the
events apart, use "Export everything" ([docs/BACKUP.md](../../docs/BACKUP.md)).

## iCalendar, as it understands it

- Reads VEVENT, VTODO, VALARM and VTIMEZONE, folded lines, and what
  Google, Outlook and iCloud do with them. What it does not know of an event
  is kept and written back.
- `RRULE` whole (RFC 5545: BYDAY with ordinals, BYSETPOS, BYWEEKNO,
  BYYEARDAY, WKST, COUNT, UNTIL...), `RDATE`, `EXDATE`, `RECURRENCE-ID`. The
  editor offers the usual ones; any other is shown as special and kept.
- Times in UTC, floating, or with `TZID`: the names of the IANA database
  and of Windows come with the app, and a `VTIMEZONE` it does not know by
  name is read from the file. Daylight saving is each zone's, so a meeting
  at 10:00 in New York moves here on the days it should.
- Left out: `RECURRENCE-ID` with `RANGE=THISANDFUTURE` changes only that
  one; attendees and invitations are kept but not shown; attachments are not
  opened. Up to 8 MB a file.

## How it is made

| File | What |
|---|---|
| `agd_util.c`, `agd_tz.c`, `agd_zones.c` | PSRAM, text, dates; time zones and their table (`apps/agenda/tools/gen_zones.py`) |
| `agd_rule.c`, `agd_model.c` | repetitions; what happens between two instants, what is changed of a series, tasks, birthdays |
| `agd_ics.c`, `agd_vcf.c` | iCalendar in and out, vCard in |
| `agd_store.c` | the files (a thread of its own), subscriptions |
| `agd_remind.c` | reminders, snoozing, what went by |
| `agd_ui*.c` | the screens |
| `agd_portal.c`, `web/agenda.js` | the portal's page; the board does the thinking |

The first six know nothing of the board and are tested on the computer,
under ASan and UBSan:

```bash
tests/agenda_host/run.sh
```

(every example of RFC 5545, some thousands of made-up rules against a slow
second opinion, the zones against the system's, files read, written and
read again). For subscriptions, `tools/fake_ics.py` is a server with good
calendars, cut ones, redirects, errors and one that is slow; nothing here
needs a real account.

## Ideas

- **CalDAV**, to change the calendars kept elsewhere and not only see them:
  it needs an account and its password, sync tokens and conflict handling.
- A widget with the next event, and snoozing from the notice itself: both
  need the firmware.
