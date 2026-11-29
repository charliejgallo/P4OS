/*
 * P4OS - Mensajes: playing a voice message.
 *
 * One at a time, in a thread of its own (its stack in PSRAM, as every
 * thread of an app): the Ogg Opus file is decoded 20 ms at a time
 * (mj_ogg.c, libopus's decoder in fixed point) at 24 kHz, enough for a voice
 * and half the work of 48, and written to the streaming speaker
 * (aos_hal_spk_*), which takes 16-bit mono at any rate and mixes it into the
 * board's 48 kHz.
 *
 * The pace is the clock's: the thread keeps LEAD_MS of sound ahead of what
 * has been heard, and also never more than that waiting in the speaker's
 * ring (aos_hal_spk_queued). So a minute of voice never sits decoded in
 * memory (it would be 2.9 MB at 24 kHz), and where the speaker does not
 * report its queue (the simulator without an audio device) it still plays
 * in real time. Pause keeps the speaker open and stops writing: the ring
 * empties into silence. While the speaker is open the system keeps the app
 * alive when it is left.
 *
 * The screen asks mj_voice_state() ten times a second for the progress.
 */
#include "mj_ogg.h"
#include "mj_ui.h"

#define VOICE_RATE 24000
#define CHUNK      480             /* 20 ms                                   */
#define LEAD_MS    300

static struct {
    volatile bool running, stop, paused, failed;
    volatile int32_t id;
    volatile uint32_t pos_ms, dur_ms;
    char path[176];
    uint32_t decode_us, decoded;   /* the measure: time spent decoding, samples */
} V;

static void voice_main(void *arg)
{
    (void)arg;
    const char *why = NULL;
    mj_ogg_t *o = mj_ogg_open(V.path, VOICE_RATE, &why);
    if (!o) {
        mj_log("voice: cannot play: %s", why ? why : "?");
        V.failed = true;
        V.running = false;
        return;
    }
    V.dur_ms = mj_ogg_duration_ms(o);
    if (!aos_hal_spk_open(VOICE_RATE)) {
        mj_log("voice: the speaker did not open");
        mj_ogg_close(o);
        V.failed = true;
        V.running = false;
        return;
    }
    mj_log("voice: playing %u ms (%u KB of decoder)", (unsigned)V.dur_ms, (unsigned)(mj_ogg_bytes(o) / 1024));
    int16_t buf[CHUNK];
    uint32_t written = 0, heard_ms = 0, last = mj_now_ms();
    bool end = false;
    V.decode_us = V.decoded = 0;
    while (!V.stop) {
        uint32_t now = mj_now_ms();
        if (!V.paused) heard_ms += now - last;
        last = now;
        uint32_t written_ms = (uint32_t)((uint64_t)written * 1000 / VOICE_RATE);
        if (heard_ms > written_ms) heard_ms = written_ms;
        V.pos_ms = heard_ms;
        if (V.paused) {
            mj_sleep_ms(20);
            continue;
        }
        if (end) {
            if (heard_ms >= written_ms) break;   /* the last of it was heard */
            mj_sleep_ms(20);
            continue;
        }
        int queued = aos_hal_spk_queued();
        if (written_ms > heard_ms + LEAD_MS || queued > VOICE_RATE * LEAD_MS / 1000) {
            mj_sleep_ms(10);
            continue;
        }
        uint64_t t0 = aos_hal_uptime_us();
        int n = mj_ogg_read(o, buf, CHUNK);
        V.decode_us += (uint32_t)(aos_hal_uptime_us() - t0);
        if (n <= 0) {
            if (n < 0) mj_log("voice: a broken packet at %u ms", (unsigned)written_ms);
            end = true;
            continue;
        }
        V.decoded += (uint32_t)n;
        int off = 0;
        while (off < n && !V.stop) {
            int w = aos_hal_spk_write(buf + off, n - off);
            if (w <= 0) {
                mj_sleep_ms(5);
                continue;
            }
            off += w;
        }
        written += (uint32_t)n;
    }
    if (V.decoded)
        mj_log("voice: %u ms decoded in %u ms of the CPU (%u ms per second of audio)",
               (unsigned)(V.decoded * 1000u / VOICE_RATE), (unsigned)(V.decode_us / 1000),
               (unsigned)((uint64_t)V.decode_us * VOICE_RATE / V.decoded / 1000));
    aos_hal_spk_close();
    mj_ogg_close(o);
    V.running = false;
}

void mj_voice_stop(void)
{
    if (!V.running) {
        V.id = 0;
        return;
    }
    V.stop = true;
    for (int i = 0; i < 200 && V.running; i++) mj_sleep_ms(10);
    if (V.running) mj_log("voice: the thread did not stop");
    V.id = 0;
}

bool mj_voice_play(int32_t id, const char *path)
{
    mj_voice_stop();
    memset((void *)&V, 0, sizeof V);
    mj_scpy(V.path, sizeof V.path, path);
    V.id = id;
    V.running = true;
    if (!mj_thread_start("mj_voice", voice_main, NULL, 32768)) {
        V.running = false;
        V.id = 0;
        return false;
    }
    return true;
}

void mj_voice_pause(bool pause)
{
    V.paused = pause;
}

/* The message playing (0 none), where it is and how long it is. A playback
 * that ended or failed reports its id once more with done set, so the screen
 * can put its button back. */
int32_t mj_voice_state(uint32_t *pos_ms, uint32_t *dur_ms, bool *paused, bool *failed)
{
    if (pos_ms) *pos_ms = V.pos_ms;
    if (dur_ms) *dur_ms = V.dur_ms;
    if (paused) *paused = V.paused;
    if (failed) *failed = V.failed;
    return V.running ? V.id : 0;
}

/* What it ended with (for the screen to clear): the id, and forgets it. */
int32_t mj_voice_ended(bool *failed)
{
    if (V.running || !V.id) return 0;
    int32_t id = V.id;
    if (failed) *failed = V.failed;
    V.id = 0;
    V.failed = false;
    return id;
}
