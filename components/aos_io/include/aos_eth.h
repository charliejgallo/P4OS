/*
 * P4OS - Ethernet over a wire: a W5500 on an SPI port of the header
 * (docs/plan/ETHERNET.md). The board has no Ethernet of its own, and the
 * module may not be there: it is off until switched on, and switching it on
 * with nothing connected says so and gives up.
 *
 * Where the chip is comes from modules.txt, "module w5500 spi.a" (its cs=
 * and rst= when they are not the port's); with no such line it is looked
 * for on spi.a with the port's own chip select. The SPI port is opened
 * through aos_io_spi_* under the owner "Ethernet", so the pin arbiter and
 * every app see it taken.
 *
 * While it has a link and an address the wire is the way out: its route
 * goes before the Wi-Fi's, and pulling the cable gives the route back.
 *
 * The SPI port is not lost to the bench. The sensor service reads a chip of
 * its own on the same port with Ethernet running (a thermocouple: two bytes
 * a second). An app that opens the port - Bus, EEPROM, a radio, a card
 * reader - gets it whole: Ethernet stops for as long as the app has the
 * port, says so, and comes back by itself a few seconds after the port was
 * last let go (an app opens and closes it for every transfer). A long
 * or slow transfer on shared wires would starve it anyway, and a bench tool
 * must not have to wonder.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AOS_ETH_OWNER       "Ethernet"
#define AOS_ETH_DEFAULT_HZ  8000000u    /* jumper wires on the header; a board with short tracks takes more */

typedef struct {
    bool     enabled;           /* the preference: it starts at boot */
    bool     running;           /* the driver is up: the chip answered */
    bool     link;              /* a cable with someone at the other end */
    int      speed_mbps;        /* 10 or 100; 0 with no link */
    bool     full_duplex;
    char     ip[16], mask[16], gw[16];      /* "" until DHCP answers */
    uint8_t  mac[6];
    char     port[16];          /* "spi.a" */
    int      cs;                /* the chip select's GPIO */
    uint32_t spi_hz;            /* as the hardware makes it */
    uint32_t link_s;            /* seconds the link has been up */
    uint32_t links;             /* times the link came up since it started */
    char     err[80];           /* why it is not running; "" when it is. A catalogue key, maybe with data: aos_eth_err_text() */
    bool     paused;            /* stopped while an app has its SPI port; back when the port is free */
    char     paused_by[24];     /* that app, as it named itself to the pin arbiter */
    int      mode;              /* aos_eth_mode_t: a client of the network, or the bench's */
    uint32_t rx_frames;         /* frames that came in since it started */
    uint32_t restarts;          /* times the watch found it dead and started it again, since the boot */
} aos_eth_info_t;

/* Reads the preference and starts it if it is on. Once, at boot. */
void aos_eth_boot(void);
/* Sets the preference and starts or stops it now. false when it was asked to
 * start and could not: aos_eth_info() says why. */
bool aos_eth_enable(bool on);
/* The SPI clock, kept as a preference; it takes effect at the next start. */
void aos_eth_set_clock(uint32_t hz);
void aos_eth_info(aos_eth_info_t *out);

/* The info's err is a catalogue key in Spanish, alone or followed by
 * AOS_ETH_ERR_SEP and data that is not translated (a port, an esp_err_t's
 * name), so that whoever shows it can look the key up. This writes it for
 * the eye: tr (aos_tr, or NULL to leave it in Spanish) applied to the key,
 * then the data in the key's %s if it has one, or after it in brackets. */
#define AOS_ETH_ERR_SEP "\x1f"
static inline void aos_eth_err_text(const char *err, const char *(*tr)(const char *), char *out, size_t n)
{
    if (!out || !n) return;
    char key[96];
    const char *sep = strchr(err ? err : "", AOS_ETH_ERR_SEP[0]);
    size_t kl = sep ? (size_t)(sep - err) : strlen(err ? err : "");
    if (kl >= sizeof key) kl = sizeof key - 1;
    memcpy(key, err ? err : "", kl);
    key[kl] = 0;
    const char *k = tr && key[0] ? tr(key) : key;
    const char *data = sep ? sep + 1 : "";
    const char *pct = strstr(k, "%s");
    if (pct) snprintf(out, n, "%.*s%s%s", (int)(pct - k), k, data, pct + 2);
    else if (*data) snprintf(out, n, "%s (%s)", k, data);
    else snprintf(out, n, "%s", k);
}

/* ---- for the tools that test a network port (Red, Cable) ---- */

/* What the DHCP server gave with the address. */
typedef struct {
    bool     valid;             /* the wire has an address */
    char     server[16];        /* who gave it; "" when it was not DHCP */
    char     dns1[16], dns2[16];
    uint32_t lease_s;           /* for how long it was given */
    uint32_t age_s;             /* how long ago */
} aos_eth_dhcp_t;
void aos_eth_dhcp(aos_eth_dhcp_t *out);

/* The switch at the other end of the cable, as it announces itself: LLDP,
 * or Cisco's CDP. A switch that is not managed says nothing. */
typedef struct {
    char     proto[8];          /* "LLDP" or "CDP" */
    char     system[64];        /* the switch's name */
    char     port[48];          /* this port, as the switch calls it */
    char     port_desc[64];     /* and as whoever set it up described it */
    char     descr[96];         /* the model and its software */
    char     chassis[32];       /* its MAC or identifier */
    char     mgmt[40];          /* where it is managed from */
    int      vlan;              /* the port's untagged VLAN; 0 not said */
    int      poe;               /* 1 the port offers power, 0 it does not, -1 not said */
    uint32_t ttl_s;             /* for how long the switch says this holds */
    uint32_t age_s;             /* since the last announcement */
    uint32_t heard;             /* announcements since listening began */
} aos_eth_neighbor_t;

/* Listening for the announcement. The chip then passes on every frame on
 * the wire, not only the board's, so it is on only while a tool asks: call
 * it again every second or two, it switches itself off five seconds after
 * the last call. Turning it on forgets what was heard before. */
void aos_eth_listen(bool on);
/* false: nothing heard since listening began. */
bool aos_eth_neighbor(aos_eth_neighbor_t *out);
/* Reads a whole Ethernet frame: true when it is an announcement, with what
 * it says (age_s and heard left at 0). aos_eth_announce.c. */
bool aos_eth_parse_announce(const uint8_t *frame, size_t len, aos_eth_neighbor_t *out);

/* The bench network: the wire not as one more client of the house's network
 * but for a device plugged straight into it.
 *
 *   AOS_ETH_CLIENT   the usual: an address by DHCP, and the way out.
 *   AOS_ETH_STATIC   an address given here, next to a device whose own is
 *                    known, to reach its page: "192.168.1.200" for a device
 *                    at 192.168.1.64. The mask is 255.255.255.0.
 *   AOS_ETH_SERVER   the board is AOS_ETH_BENCH_IP and gives addresses out
 *                    by DHCP to whatever is plugged in.
 *   AOS_ETH_SHARE    the same, and what is plugged in goes out to the
 *                    internet by the board's Wi-Fi (NAT): a device with no
 *                    Wi-Fi of its own gets the house's. It reaches the
 *                    house's other devices too, as anything on that Wi-Fi.
 *
 * In all but the first the wire is not the board's way out, the Wi-Fi goes on
 * being it, and whoever comes in by it is judged by the wired network's
 * trust switch, off unless turned on at the board (aos_access.c). It is not
 * kept: after a restart the wire is a client again. Changing it starts the
 * driver again; false when it did not start. */
typedef enum { AOS_ETH_CLIENT = 0, AOS_ETH_STATIC, AOS_ETH_SERVER, AOS_ETH_SHARE } aos_eth_mode_t;
#define AOS_ETH_BENCH_IP "192.168.77.1"
bool aos_eth_bench(aos_eth_mode_t mode, const char *ip);

/* Who is talking on the wire, for the tool that finds a device of unknown
 * address plugged straight into the board: every station heard while
 * listening (aos_eth_listen), with the address it said was its own and
 * what it said of itself. aos_eth_stations.c. */
#define AOS_ETH_STATIONS    24
#define AOS_ETH_SAID_ARP    0x001
#define AOS_ETH_SAID_DHCP   0x002
#define AOS_ETH_SAID_MDNS   0x004
#define AOS_ETH_SAID_SSDP   0x008
#define AOS_ETH_SAID_NBNS   0x010       /* NetBIOS names */
#define AOS_ETH_SAID_LLMNR  0x020
#define AOS_ETH_SAID_WSD    0x040       /* WS-Discovery: ONVIF cameras, printers */
#define AOS_ETH_SAID_SWITCH 0x080       /* what switches say: LLDP, CDP, spanning tree */
#define AOS_ETH_SAID_IPV6   0x100
#define AOS_ETH_SAID_OTHER  0x200

typedef struct {
    uint8_t  mac[6];
    char     ip[16];            /* its own address, as it said it; "" not heard yet */
    char     name[40];          /* the name it gave: DHCP, mDNS or NetBIOS */
    char     vendor[48];        /* what it says it is: DHCP's vendor class, SSDP's server line */
    char     location[72];      /* where its UPnP description is: SSDP's location line */
    uint16_t said;              /* AOS_ETH_SAID_* */
    bool     wants_dhcp;        /* it asked for an address by DHCP */
    char     wants[16];         /* the address it asked DHCP for */
    bool     answered;          /* it answered a question of aos_eth_arp_ask() */
    uint32_t frames;
    uint32_t age_s;             /* since it was last heard */
    uint32_t since_s;           /* since it was first heard */
} aos_eth_station_t;

/* The stations heard since listening began; how many it wrote, at most max. */
int aos_eth_stations(aos_eth_station_t *out, int max);
/* Asks the wire who has this address (host byte order), by ARP: the one that
 * has it answers, whatever network the board itself is on, and the answer
 * shows in aos_eth_stations(). false: no link, or the driver is busy. */
bool aos_eth_arp_ask(uint32_t ip);
/* The table itself, for the platforms: a frame heard (self: the board's own
 * MAC, left out), the list, and forgetting everything. Not locked. */
void aos_eth_station_note(const uint8_t *frame, size_t len, const uint8_t *self, uint32_t now_ms);
int  aos_eth_station_list(aos_eth_station_t *out, int max, uint32_t now_ms);
void aos_eth_station_clear(void);

/* Looking at the traffic that reaches the port: every frame into a file on
 * the card, in the pcap format (Wireshark opens it), with what was counted
 * and noticed on the way. On a switch that is what is sent to everyone and
 * to the board; on a mirror port, everything. What the board itself sends
 * is not in it. aos_eth_watch.c. */
typedef struct {
    uint32_t frames, bytes;
    uint32_t bcast, mcast, others;      /* by whom they were for: everyone, a group, another station */
    uint32_t arp, dhcp, ipv4, ipv6, other;
    uint32_t bcast_now, bcast_peak;     /* broadcasts in the last second, and in the worst one */
    int      dhcp_n;                    /* DHCP servers heard answering: more than one is trouble */
    char     dhcp_srv[3][16];
    bool     dup;                       /* one address claimed by two stations */
    char     dup_ip[16];
    uint8_t  dup_a[6], dup_b[6];
    bool     storm;                     /* hundreds of broadcasts a second, for seconds */
} aos_eth_watch_t;

typedef struct {
    bool     on;
    char     file[40];          /* its name in the card's folder of network surveys */
    uint32_t seconds;           /* it has been going for */
    uint32_t kept;              /* frames written */
    uint32_t size;              /* bytes of file */
    uint32_t dropped;           /* frames that came faster than the card took them */
    char     err[64];           /* why it stopped by itself, in Spanish; "" */
    aos_eth_watch_t seen;
} aos_eth_capture_t;

/* Starts a capture into a new file. false, with err in the info: no card,
 * Ethernet not running. It stops at AOS_ETH_CAPTURE_MAX bytes of file, and
 * five seconds after the last aos_eth_capture_info(): whoever shows it
 * keeps it going. */
#define AOS_ETH_CAPTURE_MAX (16u * 1024 * 1024)
bool aos_eth_capture_start(void);
void aos_eth_capture_stop(void);
void aos_eth_capture_info(aos_eth_capture_t *out);
/* The counting and the file themselves, for the platforms. Not locked. */
void aos_eth_watch_reset(void);
void aos_eth_watch_note(const uint8_t *frame, size_t len, const uint8_t *self, uint32_t now_ms);
void aos_eth_watch_get(aos_eth_watch_t *out, uint32_t now_ms);
bool aos_eth_pcap_header(FILE *f);
bool aos_eth_pcap_record(FILE *f, const uint8_t *frame, uint32_t kept, uint32_t whole, uint32_t sec, uint32_t usec);

/* For the SPI service (aos_io.c). An app asks for a port: if Ethernet is on
 * it, it stops and lets it go (true), and if it was already waiting for that
 * port, it goes on waiting. And a port has nobody on it any more: a paused
 * Ethernet counts a few seconds from here and starts again. */
bool aos_eth_yield(const char *port, const char *to);
void aos_eth_port_free(const char *port);
/* Told when Ethernet pauses for an app and when it is back, to say so on the
 * screen. It runs in the thread that opened or closed the port. */
typedef void (*aos_eth_notice_t)(bool paused, const char *port, const char *by);
void aos_eth_on_pause(aos_eth_notice_t cb);

#ifdef __cplusplus
}
#endif
