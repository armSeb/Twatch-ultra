/*
 * app_events.h — bus d'événements vers la tâche applicative.
 *
 * Règle d'architecture : LVGL et l'état applicatif n'appartiennent qu'à la
 * tâche « app ». Les autres contextes (tâche hôte NimBLE, ISR AXP, timers)
 * ne font que poster des événements. Aucun mutex LVGL, aucun accès croisé.
 */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "freertos/FreeRTOS.h"

typedef enum {
    EV_AXP_IRQ = 1,     /* ligne IRQ de l'AXP2101 basse                     */
    EV_NOTIF,           /* une notification ANCS est dispo dans la file      */
    EV_NOTIF_REMOVED,   /* a = UID iOS retiré                                */
    EV_BLE_STATE,       /* a = ble_state_t                                   */
    EV_PASSKEY,         /* a = code à 6 chiffres à afficher                  */
    EV_PAIRING_DONE,    /* a = 0 succès, sinon code d'erreur                 */
    EV_TIME_SYNC,       /* t = epoch UTC, a = offset local en minutes ou INT32_MIN */
    EV_TOUCH_INT,       /* écran éteint : ligne INT du CST9217 basse (toucher) */
    EV_MEDIA,           /* lecture en cours (AMS) modifiée : media_get()     */
    EV_OTA,             /* a = code OTA_EV_* (progression, fin, erreur)      */
    EV_APP,             /* a = (index app << 16) | code (app_post_event)     */
    EV_MOTION,          /* ligne INT du BHI260AP (geste « lever le poignet ») */
    EV_WIFI,            /* a = WIFI_EV_* (wifi_mgr.h)                        */
    EV_CALL,            /* a = (app_call_t *) : fonction à exécuter ici (app_call) */
    EV_MESH_ALERT,      /* a = numéro du message MeshCore, t = MC_ALERT_* (mc_alert.c) */
    EV_SD,              /* a = sd_ev_t (sdcard.h) : carte illisible, réparation */
    EV_COUNT,
} app_ev_type_t;

typedef struct {
    app_ev_type_t type;
    int32_t a;
    int64_t t;
} app_event_t;

/* diagnostic conso : événements traités écran éteint, par type (main.c) */
extern uint32_t g_wake_cnt[EV_COUNT];

bool app_post(const app_event_t *ev);
bool app_post_from_isr(const app_event_t *ev, BaseType_t *hp_woken);

/* exécute fn(arg) sur la tâche app et attend la fin (au plus timeout_ms
 * avant le début) ; false = non exécuté. Jamais depuis la tâche app. */
bool app_call(void (*fn)(void *), void *arg, int timeout_ms);

static inline bool app_post_simple(app_ev_type_t type, int32_t a)
{
    app_event_t ev = { .type = type, .a = a, .t = 0 };
    return app_post(&ev);
}
