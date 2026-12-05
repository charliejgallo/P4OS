/*
 * P4OS - network speakers, inside the HAL (aos_netout*.c). The public side
 * is in aos_hal.h ("Network speakers"); this is what the files share.
 *
 *   aos_netout.c        the core: the device list, the session's thread, the
 *                       ring the mixer fills, the live WAV the board serves.
 *   aos_netout_disc.c   finding them: an mDNS query (legacy unicast, from a
 *                       port of its own, so it does not need 5353) and SSDP.
 *   aos_netout_dlna.c   UPnP AVTransport: SetAVTransportURI and Play.
 *   aos_netout_cast.c   CASTV2: launch the default media receiver, LOAD.
 *   aos_netout_raop.c   AirPlay 1: RTSP, RTP with uncompressed ALAC, sync,
 *                       timing and resends.
 *
 * The audio: always stereo at 44.1 kHz, the player's music taken from its
 * decoder as it is, the rest of the mix added (aos_netout.c says how).
 */
#pragma once

#include "aos_hal.h"

#include <stdbool.h>
#include <stdint.h>

#define NETOUT_RATE         48000       /* the mixer's */
#define NETOUT_OUT_RATE     44100       /* what goes out, stereo */
#define NETOUT_HTTP_PORT    8095        /* the live WAV for DLNA and Cast */
#define NETOUT_MAX_DEVS     24

/* ---- the core, for the protocols ---------------------------------------- */

/* the board's address as the device will see it ("192.168.x.y"), "" if none */
const char *netout_my_ip(void);
/* the live stream's URL: "http://<ip>:8095/live.wav" */
void        netout_stream_url(char *out, size_t n);
/* the session asks to stop: a protocol's loop returns soon after */
bool        netout_should_stop(void);
/* the board's volume, 0..100 */
int         netout_volume(void);
/* netout_read() applies the volume to the samples (the default: DLNA and
 * Cast); off, it hands them as the mixer made them and the protocol sets
 * the receiver's own volume (AirPlay) */
void        netout_sample_gain(bool on);
/* 'frames' stereo frames at 44.1 kHz (interleaved, host order): the music
 * and the rest mixed, at the clock's pace, silence where nothing plays.
 * Blocks until they are due, or the session stops (false). */
bool        netout_read(int16_t *out, int frames);
/* the HTTP stream has a listener: what the protocol waits for after LOAD */
bool        netout_stream_fetched(void);
/* a line for the status, from a session thread */
void        netout_set_why(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void        netout_playing(void);

/* the device being played on, for its protocol */
typedef struct {
    aos_netout_dev_t pub;
    char             location[160];    /* DLNA: its description's URL */
    char             control[160];     /* DLNA: AVTransport's control URL, absolute */
    char             txt[200];         /* mDNS TXT, "k=v" joined by ';' */
} netout_dev_t;

/* ---- finding them (aos_netout_disc.c) ------------------------------------ */

/* One round: mDNS for _googlecast._tcp and _raop._tcp, SSDP for
 * MediaRenderer; each found one goes to found(). About 3 s. */
void netout_discover(void (*found)(const netout_dev_t *d));

/* the value of 'key' in a "k=v;k=v" TXT, "" if it is not there */
void netout_txt_get(const char *txt, const char *key, char *out, size_t n);

/* ---- the protocols: each runs a whole session, returns when it ends ------ */

/* 0 when it ended because it was told to stop; < 0 a failure, after
 * netout_set_why() said which */
int netout_dlna_session(const netout_dev_t *d);
int netout_cast_session(const netout_dev_t *d);
int netout_raop_session(const netout_dev_t *d);
/* the DLNA control URL and name from a description's XML (the discovery's) */
bool netout_dlna_describe(netout_dev_t *d);

/* ---- for the mixer (aos_audio_p4.c on the board, hal_sim.c in the sim) --- */

/* a device is chosen and its session is up or coming: the speaker is silent */
bool aos_netout_active(void);
/* the mixer: one block of its sources but the music, mono at 48 kHz */
void aos_netout_feed(const int16_t *mono, int n);
/* the decoder: what it decoded, interleaved, at its own rate */
void aos_netout_music_put(const int16_t *pcm, int frames, int channels, uint32_t rate);
/* the mixer: it played this many samples (48 kHz) of the player's ring */
void aos_netout_music_release(int bus_samples);
/* the player dropped what it had queued (a seek, a skip, a stop) */
void aos_netout_music_flush(void);
/* called when a session starts: the player starts again from what is heard
 * (aos_audio_p4.c; a weak nothing elsewhere) */
void aos_netout_music_resync(void);
