/*
 * P4OS - the board itself as a Home Assistant device over MQTT
 * (aos_mqtt_device.c): its CPU, temperature, memory, Wi-Fi, card, uptime
 * and firmware as sensors, and a restart button, on the MQTT app's broker
 * with Home Assistant's discovery. Off unless switched on (the MQTT app,
 * Connection; the portal's MQTT page).
 */
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

void aos_mqtt_device_boot(void);        /* aos_apps.c: starts it if it was left on */
bool aos_mqtt_device_on(void);
void aos_mqtt_device_set(bool on);      /* saves; off empties its configs on the broker */

#ifdef __cplusplus
}
#endif
