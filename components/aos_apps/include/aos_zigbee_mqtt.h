/*
 * P4OS - the board's Zigbee devices on an MQTT broker, for Home Assistant
 * (aos_zigbee_mqtt.c).
 *
 * The devices joined to the board's own Zigbee network (aos_zigbee.h) are
 * published on the broker the MQTT app connects to (aos_mqtt.h), the way
 * Zigbee2MQTT does it, so a Home Assistant at home picks them up by itself:
 *
 *   <base>/<ieee>                    the device's state, a retained JSON
 *                                    ({"temperature":21.5,"state_l1":"ON"...})
 *   <base>/<ieee>/set/l<ep>          ON, OFF or TOGGLE for an output
 *   <base>/<ieee>/set/bri<ep>        0-254 for a dimmer
 *   <base>/bridge/state              "online" while the board publishes
 *   <disc>/<component>/p4os_<ieee>/<what>/config
 *                                    Home Assistant's MQTT discovery, one per
 *                                    sensor, switch or light, retained
 *
 * <base> is "p4os/zigbee" and <disc> "homeassistant" unless changed. It
 * runs only while it is switched on (Zigbee, My network, Home Assistant),
 * and publishes only while the MQTT service is connected; the broker's
 * address, user and password are the MQTT app's.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool on;
    char base[48];              /* "p4os/zigbee" */
    char disc[32];              /* "homeassistant" */
} aos_zbm_config_t;

enum { AOS_ZBM_OFF = 0,         /* switched off */
       AOS_ZBM_NO_BROKER,       /* the MQTT app has no broker */
       AOS_ZBM_WAITING,         /* the MQTT service is not connected yet */
       AOS_ZBM_NO_NETWORK,      /* connected, but the board's Zigbee network is not up */
       AOS_ZBM_ON };            /* publishing */

typedef struct {
    int      state;             /* AOS_ZBM_* */
    int      devices;           /* published */
    int      entities;          /* discovery configs published */
    uint32_t states;            /* state messages sent */
    uint32_t commands;          /* commands taken from the broker */
} aos_zbm_info_t;

void aos_zbm_boot(void);                    /* aos_apps.c: starts it if it was left on */
void aos_zbm_config(aos_zbm_config_t *out);
bool aos_zbm_set_config(const aos_zbm_config_t *c);   /* saves, and starts or stops it */
void aos_zbm_info(aos_zbm_info_t *out);

#ifdef __cplusplus
}
#endif
