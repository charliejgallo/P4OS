/*
 * P4OS - an app's own notifications: aos_ui_notify() (aos_ui.h).
 *
 * Mensajes, Correo, Malla and Cielo pushed theirs through aos_notif_push(),
 * the providers' door (aos_notif_internal.h), each with a uid range of its
 * own invented on the spot, and touching one only opened the notification
 * centre. This is the door for the apps: the same store and the same policy
 * as the phone's (do not disturb, the categories, the sound), the app's name
 * as the system shows it, a uid made from the app and a key of its own (a
 * new one with the same key takes the old one's place: "3 new mails" after
 * "2 new mails"), and what touching it
 * opens: the app, with an argument it takes from its show()
 * (aos_ui_take_open_arg), the way Archivos opens a photo in Fotos.
 *
 * Callable from any task, like aos_notif_push(): it only reads the app's
 * name and hands the store a copy.
 */
#include "aos_ui.h"
#include "aos_i18n.h"
#include "aos_hal.h"
#include "aos_notif_internal.h"
#include "aos_internal.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

/* Apart from the phone's (small counters), the bot's, Home Assistant's,
 * Zigbee's and the serial monitor's ranges: 0x6xxxxxxx is the apps'. */
#define APP_UID_BASE    0x60000000u
#define APP_UID_MASK    0x0FFFFFFFu

static uint32_t fnv(uint32_t h, const char *s)
{
    while (s && *s) {
        h ^= (uint8_t)*s++;
        h *= 16777619u;
    }
    return h;
}

uint32_t aos_ui_notify_uid(const char *app_id, const char *key)
{
    static volatile uint32_t s_seq;
    uint32_t h = fnv(2166136261u, app_id);
    h = fnv(h ^ 0x1Fu, key && *key ? key : NULL);
    if (!key || !*key) {
        char n[16];
        snprintf(n, sizeof n, "#%lu", (unsigned long)++s_seq);
        h = fnv(h, n);
    }
    uint32_t uid = APP_UID_BASE | (h & APP_UID_MASK);
    return uid == APP_UID_BASE ? APP_UID_BASE + 1 : uid;
}

uint32_t aos_ui_notify(const char *app_id, aos_notif_category_t category, const char *key,
                       const char *title, const char *message, const char *arg)
{
    if (!app_id || !*app_id || !title) {
        return 0;
    }
    aos_notif_t n;
    memset(&n, 0, sizeof n);
    n.uid = aos_ui_notify_uid(app_id, key);
    n.category = category < AOS_NOTIF_CATEGORY_COUNT ? category : AOS_NOTIF_OTHER;
    const aos_app_t *a = aos_ui_app_find(app_id);
    snprintf(n.app, sizeof n.app, "%s", a && a->desc.name ? _(a->desc.name) : app_id);
    snprintf(n.title, sizeof n.title, "%s", title);
    snprintf(n.message, sizeof n.message, "%s", message ? message : "");
    n.when = time(NULL);
    n.repeticiones = 1;
    /* the same key: the old one goes, this one takes its place */
    if (key && *key) aos_notif_push_removed(n.uid);
    /* what it opens goes first: the UI may pop it before this returns */
    aos_notif_set_open(n.uid, app_id, arg);
    if (!aos_notif_push(&n)) {
        return 0;               /* the policy dropped it (a category switched off) */
    }
    return n.uid;
}

void aos_ui_notify_withdraw(const char *app_id, const char *key)
{
    if (!app_id || !key || !*key) {
        return;
    }
    aos_notif_push_removed(aos_ui_notify_uid(app_id, key));
}

/* The banner and the notification centre: true when it opened an app */
bool aos_ui_notif_open(uint32_t uid)
{
    char app[40], arg[96];
    if (!aos_notif_open_of(uid, app, sizeof app, arg, sizeof arg)) {
        return false;
    }
    aos_hal_notif_remove(uid);          /* read: it leaves the list, as on a phone */
    return aos_ui_open_app_with(app, arg[0] ? arg : NULL);
}
