/*
 * P4OS - Mensajes: Ogg Opus to PCM (mj_ogg.h says what and why).
 */
#include "mj_ogg.h"

#include <stdio.h>
#include <string.h>

#include "mj_port.h"
#include "opus.h"

#define PKT_MAX   (16 * 1024)          /* a packet longer than this is broken (a voice message's are ~100 bytes) */
#define FRAME_MAX 5760                 /* 120 ms at 48 kHz, per channel        */

struct mj_ogg {
    FILE *f;
    int rate, channels;
    int pre_skip;                      /* at the output rate, still to drop    */
    int pre_skip48;
    OpusDecoder *dec;
    size_t dec_bytes;
    /* the current page */
    uint8_t seg[255];
    int nseg, iseg;                    /* its segments are read as they come   */
    /* the packet being put together */
    uint8_t *pkt;
    int pkt_n;
    /* what a packet decoded to and was not given out yet */
    int16_t *pcm;
    int pcm_n, pcm_at;
    uint32_t given;                    /* samples given out                    */
    uint32_t total;                    /* the samples there are (end trimming), 0 unknown */
    uint32_t duration_ms;
    bool eof;
};

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* The next page's header and data; false at the end of the file. */
static bool next_page(mj_ogg_t *o)
{
    uint8_t h[27];
    if (fread(h, 1, 27, o->f) != 27) return false;
    if (memcmp(h, "OggS", 4) || h[4] != 0) return false;
    o->nseg = h[26];
    if (fread(o->seg, 1, (size_t)o->nseg, o->f) != (size_t)o->nseg) return false;
    o->iseg = 0;
    return true;
}

/* The next whole packet into o->pkt; false at the end. */
static bool next_packet(mj_ogg_t *o)
{
    o->pkt_n = 0;
    for (;;) {
        if (o->iseg >= o->nseg) {
            if (!next_page(o)) return false;
            continue;
        }
        int len = o->seg[o->iseg++];
        if (o->pkt_n + len > PKT_MAX) return false;
        if (fread(o->pkt + o->pkt_n, 1, (size_t)len, o->f) != (size_t)len) return false;
        o->pkt_n += len;
        if (len < 255) return true;    /* a lacing value under 255 ends it */
    }
}

/* The length from the last page that ends a packet: its granule position
 * counts 48 kHz samples, pre-skip included. */
static uint32_t find_duration(FILE *f, int pre_skip48, uint32_t *samples48)
{
    long here = ftell(f);
    if (fseek(f, 0, SEEK_END)) return 0;
    long size = ftell(f);
    long from = size > 65536 ? size - 65536 : 0;
    size_t n = (size_t)(size - from);
    uint8_t *b = (uint8_t *)mj_malloc(n);
    uint32_t ms = 0;
    if (b && !fseek(f, from, SEEK_SET) && fread(b, 1, n, f) == n) {
        for (long i = (long)n - 27; i >= 0; i--) {
            if (b[i] != 'O' || memcmp(b + i, "OggS", 4)) continue;
            uint32_t lo = le32(b + i + 6), hi = le32(b + i + 10);
            if (lo == 0xffffffffu && hi == 0xffffffffu) continue;    /* no packet ends here */
            /* voice messages are short: the high half is 0 */
            if (hi) break;
            int64_t g = (int64_t)lo - pre_skip48;
            ms = g > 0 ? (uint32_t)(g / 48) : 0;
            *samples48 = g > 0 ? (uint32_t)g : 0;
            break;
        }
    }
    mj_free(b);
    fseek(f, here, SEEK_SET);
    return ms;
}

void mj_ogg_close(mj_ogg_t *o)
{
    if (!o) return;
    if (o->f) fclose(o->f);
    mj_free(o->dec);
    mj_free(o->pkt);
    mj_free(o->pcm);
    mj_free(o);
}

mj_ogg_t *mj_ogg_open(const char *path, int rate, const char **why)
{
    const char *w = "no memory";
    mj_ogg_t *o = (mj_ogg_t *)mj_calloc(sizeof *o);
    if (!o) goto fail;
    o->rate = rate;
    o->pkt = (uint8_t *)mj_malloc(PKT_MAX);
    if (!o->pkt) goto fail;
    o->f = fopen(path, "rb");
    if (!o->f) {
        w = "cannot open the file";
        goto fail;
    }
    /* OpusHead: "OpusHead", version, channels, pre-skip, rate, gain, family */
    if (!next_packet(o) || o->pkt_n < 19 || memcmp(o->pkt, "OpusHead", 8)) {
        w = "not Ogg Opus";
        goto fail;
    }
    o->channels = o->pkt[9];
    o->pre_skip48 = o->pkt[10] | o->pkt[11] << 8;
    int gain = (int16_t)(o->pkt[16] | o->pkt[17] << 8);
    if (o->channels < 1 || o->channels > 2 || o->pkt[18] != 0) {
        w = "more than two channels";
        goto fail;
    }
    o->pre_skip = (int)((int64_t)o->pre_skip48 * rate / 48000);
    /* OpusTags, then the audio */
    if (!next_packet(o) || o->pkt_n < 8 || memcmp(o->pkt, "OpusTags", 8)) {
        w = "no OpusTags";
        goto fail;
    }
    o->dec_bytes = (size_t)opus_decoder_get_size(o->channels);
    o->dec = (OpusDecoder *)mj_malloc(o->dec_bytes);
    o->pcm = (int16_t *)mj_malloc(sizeof(int16_t) * FRAME_MAX * 2);
    if (!o->dec || !o->pcm) goto fail;
    if (opus_decoder_init(o->dec, rate, o->channels) != OPUS_OK) {
        w = "the decoder refused the rate";
        goto fail;
    }
    if (gain) opus_decoder_ctl(o->dec, OPUS_SET_GAIN(gain));
    o->duration_ms = find_duration(o->f, o->pre_skip48, &o->total);
    /* the last page's granule says where the audio ends: what the last
     * packet decodes past it is the encoder's padding (RFC 7845, 4.4) */
    o->total = (uint32_t)((uint64_t)o->total * (uint32_t)rate / 48000);
    return o;
fail:
    if (why) *why = w;
    mj_ogg_close(o);
    return NULL;
}

int mj_ogg_read(mj_ogg_t *o, int16_t *out, int max)
{
    int got = 0;
    if (o->total && o->given + (uint32_t)max > o->total) max = o->given < o->total ? (int)(o->total - o->given) : 0;
    while (got < max) {
        if (o->pcm_at < o->pcm_n) {
            int n = o->pcm_n - o->pcm_at;
            if (n > max - got) n = max - got;
            memcpy(out + got, o->pcm + o->pcm_at, (size_t)n * sizeof(int16_t));
            o->pcm_at += n;
            got += n;
            continue;
        }
        if (o->eof || !next_packet(o)) {
            o->eof = true;
            break;
        }
        int n = opus_decode(o->dec, o->pkt, o->pkt_n, o->pcm, FRAME_MAX * o->rate / 48000, 0);
        if (n < 0) return got ? got : -1;
        if (o->channels == 2)
            for (int i = 0; i < n; i++) o->pcm[i] = (int16_t)(((int)o->pcm[2 * i] + o->pcm[2 * i + 1]) / 2);
        o->pcm_at = 0;
        o->pcm_n = n;
        /* the encoder's delay at the start, dropped */
        if (o->pre_skip) {
            int k = o->pre_skip < n ? o->pre_skip : n;
            o->pcm_at = k;
            o->pre_skip -= k;
        }
    }
    o->given += (uint32_t)got;
    return got;
}

uint32_t mj_ogg_pos_ms(const mj_ogg_t *o)
{
    return (uint32_t)((uint64_t)o->given * 1000 / (uint32_t)o->rate);
}

uint32_t mj_ogg_duration_ms(const mj_ogg_t *o)
{
    return o->duration_ms;
}

size_t mj_ogg_bytes(const mj_ogg_t *o)
{
    return o->dec_bytes + PKT_MAX + sizeof(int16_t) * FRAME_MAX * 2 + sizeof *o;
}
