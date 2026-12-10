/*
 * Save states: the whole machine between two frames, into a buffer and
 * back (amiga.h). Each unit has one function for its state, the same for
 * saving and loading (ami_state_t, amiga_internal.h); this file puts their
 * sections together:
 *
 *   header   "AMISTATE", the format's version, the length, a hash of the
 *            rest, the machine it needs (model, chipset, memory, Kickstart)
 *   sections a tag of 4 characters, the length, the unit's fields in host
 *            order: AMIG, ACON, MEMS, CPU, CIA, CUST, COPR, BLIT, DISP,
 *            AUDI, FLOP, INPT, RTC, WAIT
 *
 * Saved with the machine stopped between two frames (amiga_run_frame()
 * returned): no instruction, line or event is under way then. The ROM is
 * not saved (the Kickstart's hash must match), nor the disks: their files
 * by name and hash, unless a track was written to the image in memory.
 * A hard disk can't be saved (its image changes in place).
 */
#include <stdio.h>
#include <string.h>
#include "amiga_internal.h"

#define STATE_MAGIC     "AMISTATE"
#define STATE_HEADER    (8 + 4 + 4 + 4)

void st_bytes(ami_state_t *st, void *p, size_t n)
{
    if (st->bad || st->at + n > st->cap) {
        st->bad = true;
        return;
    }
    if (st->load) {
        memcpy(p, st->buf + st->at, n);
    } else if (st->buf) {
        memcpy(st->buf + st->at, p, n);
    }
    st->at += n;
}

void st_begin(ami_state_t *st, const char *tag)
{
    char t[4];
    memcpy(t, tag, 4);
    st_bytes(st, t, 4);
    if (st->load && memcmp(t, tag, 4) != 0) {
        st->bad = true;
    }
    uint32_t len = 0;
    st->mark = st->at;
    ST(st, len);
    st->section_end = st->at + len;
}

void st_end(ami_state_t *st)
{
    if (st->bad) {
        return;
    }
    if (st->load) {
        if (st->at != st->section_end) {
            st->bad = true;
        }
    } else if (st->buf) {
        uint32_t len = (uint32_t)(st->at - st->mark - 4);
        memcpy(st->buf + st->mark, &len, 4);
    }
}

/* A section of a state (its fields next), after the header */
bool st_find(const uint8_t *buf, size_t len, const char *tag, ami_state_t *st)
{
    size_t at = STATE_HEADER;
    while (at + 8 <= len) {
        uint32_t n;
        memcpy(&n, buf + at + 4, 4);
        if (n > len - at - 8) {
            return false;
        }
        if (memcmp(buf + at, tag, 4) == 0) {
            *st = (ami_state_t){ .buf = (uint8_t *)buf, .cap = at + 8 + n, .at = at + 8, .load = true,
                                 .mark = at + 4, .section_end = at + 8 + n };
            return true;
        }
        at += 8 + n;
    }
    return false;
}

uint32_t st_hash(const void *p, size_t n, uint32_t h)
{
    const uint8_t *b = p;
    for (size_t i = 0; i < n; i++) {
        h = (h ^ b[i]) * 0x01000193u;
    }
    return h;
}

/* The machine a state needs: what amiga_init() was given */
static void machine(ami_state_t *st, amiga_state_machine_t *m)
{
    st_begin(st, "MACH");
    ST(st, m->model);
    ST(st, m->ecs);
    ST(st, m->ntsc);
    ST(st, m->chip_size);
    ST(st, m->slow_size);
    ST(st, m->fast_size);
    ST(st, m->ext);
    ST(st, m->kick_major);
    ST(st, m->kick_minor);
    ST(st, m->kick_size);
    ST(st, m->kick_hash);
    st_end(st);
}

static void this_machine(amiga_state_machine_t *m)
{
    memset(m, 0, sizeof(*m));
    m->model = (uint8_t)ami.model;
    m->ecs = ami.ecs;
    m->ntsc = ami.ntsc;
    m->chip_size = ami.chip_size;
    m->slow_size = ami.slow_size;
    m->fast_size = ami.fast_size;
    m->ext = ami.ext != NULL;
    m->kick_major = (uint16_t)ami.kick_major;
    m->kick_minor = (uint16_t)ami.kick_minor;
    m->kick_size = ami.rom_size;
    /* (the working copy: words in host order, the same on the board and
     * the PC) */
    m->kick_hash = st_hash(ami.rom, ami.rom_size, 0x811C9DC5u);
}

/* Chip, slow and fast RAM */
static void memory_state(ami_state_t *st)
{
    st_bytes(st, ami.chip, ami.chip_size);
    if (ami.slow_size) {
        st_bytes(st, ami.slow, ami.slow_size);
    }
    if (ami.fast_size) {
        st_bytes(st, ami.fast, ami.fast_size);
    }
}

/* Every unit, in the order a load needs: the memory map's inputs (ami,
 * the boards, the memory) before the CPU's section rebuilds the map */
static void units(ami_state_t *st)
{
    st_begin(st, "AMIG"); amiga_state(st); st_end(st);
    st_begin(st, "ACON"); autoconf_state(st); st_end(st);
    st_begin(st, "MEMS"); memory_state(st); st_end(st);
    st_begin(st, "CPU "); cpu_state(st); st_end(st);
    st_begin(st, "CIA "); cia_state(st); st_end(st);
    st_begin(st, "CUST"); custom_state(st); st_end(st);
    st_begin(st, "COPR"); copper_state(st); st_end(st);
    st_begin(st, "BLIT"); blitter_state(st); st_end(st);
    st_begin(st, "DISP"); display_state(st); st_end(st);
    st_begin(st, "AUDI"); audio_state(st); st_end(st);
    st_begin(st, "FLOP"); floppy_state(st); st_end(st);
    st_begin(st, "INPT"); input_state(st); st_end(st);
    st_begin(st, "RTC "); rtc_state(st); st_end(st);
    st_begin(st, "WAIT"); wait_state(st); st_end(st);
}

static bool savable(void)
{
    for (int i = 0; i < AMIGA_HARD_DISKS; i++) {
        if (hd_image(i)) {
            return false;
        }
    }
    return !ami.cpu_running && !hdboard_wanted() && !gayle_present();
}

/* The whole state into buf (NULL: only counted) */
static size_t save(uint8_t *buf, size_t cap)
{
    ami_state_t st = { .buf = buf, .cap = cap };
    char magic[8];
    memcpy(magic, STATE_MAGIC, 8);
    uint32_t version = AMIGA_STATE_VERSION, len = 0, hash = 0;
    st_bytes(&st, magic, 8);
    ST(&st, version);
    ST(&st, len);
    ST(&st, hash);
    amiga_state_machine_t m;
    this_machine(&m);
    machine(&st, &m);
    units(&st);
    if (st.bad) {
        return 0;
    }
    if (buf) {
        len = (uint32_t)st.at;
        hash = st_hash(buf + STATE_HEADER, st.at - STATE_HEADER, 0x811C9DC5u);
        memcpy(buf + 12, &len, 4);
        memcpy(buf + 16, &hash, 4);
    }
    return st.at;
}

size_t amiga_state_size(void)
{
    if (!savable()) {
        return 0;
    }
    /* (the counting pass with the largest variable parts: the display's
     * records and the disks' tracks as they are now; then room to spare
     * for a busier frame) */
    return save(NULL, (size_t)-1) + 512 * 1024;
}

size_t amiga_state_save(uint8_t *buf, size_t cap)
{
    if (!savable()) {
        AMI_LOGW("state: not with a hard disk");
        return 0;
    }
    return save(buf, cap);
}

/* The header and the machine: false if it's no state of this format */
static bool header(const uint8_t *buf, size_t len, amiga_state_machine_t *m, size_t *at)
{
    if (len < STATE_HEADER || memcmp(buf, STATE_MAGIC, 8) != 0) {
        return false;
    }
    uint32_t version, total, hash;
    memcpy(&version, buf + 8, 4);
    memcpy(&total, buf + 12, 4);
    memcpy(&hash, buf + 16, 4);
    if (version != AMIGA_STATE_VERSION || total != len ||
        hash != st_hash(buf + STATE_HEADER, len - STATE_HEADER, 0x811C9DC5u)) {
        return false;
    }
    ami_state_t st = { .buf = (uint8_t *)buf, .cap = len, .at = STATE_HEADER, .load = true };
    memset(m, 0, sizeof(*m));
    machine(&st, m);
    *at = st.at;
    return !st.bad;
}

bool amiga_state_machine(const uint8_t *buf, size_t len, amiga_state_machine_t *m)
{
    size_t at;
    return header(buf, len, m, &at);
}

bool amiga_state_load(const uint8_t *buf, size_t len, char *why, size_t why_len)
{
    amiga_state_machine_t want, have;
    size_t at;
    if (!header(buf, len, &want, &at)) {
        snprintf(why, why_len, "not a save state of this version");
        return false;
    }
    this_machine(&have);
    if (memcmp(&want, &have, sizeof(want)) != 0) {
        snprintf(why, why_len, "made with other memory or another Kickstart");
        return false;
    }
    if (!savable()) {
        snprintf(why, why_len, "not with a hard disk");
        return false;
    }
    /* the disks first: a disk that can't be had leaves the machine as it is */
    if (!floppy_state_disks(buf, len, why, why_len)) {
        return false;
    }
    ami_state_t st = { .buf = (uint8_t *)buf, .cap = len, .at = at, .load = true };
    units(&st);
    if (st.bad || st.at != len) {
        /* (a state of this version that doesn't parse: a bug) */
        snprintf(why, why_len, "a damaged state: the Amiga was reset");
        amiga_reset();
        return false;
    }
    return true;
}
