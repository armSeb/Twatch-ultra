/*
 * puca_run.h — « la Course sauvage » : le Púca galope sur trois voies, évite
 * les pierres levées, saute les troncs, rebondit sur les champignons et
 * ramasse les feux follets. Jauge pleine : il devient spectre pour quelques
 * secondes (rien ne l'arrête, tout compte double).
 *
 * Image calculée en 205 × 251 et doublée en douceur au moment de l'affichage.
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"
#include "puca_actor.h"
#include "puca_sfx.h"

typedef struct {
    int form, coat, acc, scene;          /* af_t, garde-robe, décor */
    uint32_t top, bot;                   /* ciel */
    bool night;
    uint32_t best;                       /* record (m) : borne à dépasser */
    bool hint;                           /* première fois : explique les gestes */
} run_cfg_t;

typedef struct {
    void (*sfx)(puca_sfx_t s);
    void (*vibrate)(void);
    void (*over)(int meters, int wisps, int golden);     /* il est tombé */
} run_cb_t;

/* fb : 205 × 251 pixels au moins (PSRAM) ; la scène principale doit être cachée */
bool run_open(lv_obj_t *parent, uint16_t *fb, const run_cfg_t *cfg, const run_cb_t *cb);
void run_restart(uint32_t best);
void run_tick(float dt);
void run_stop(void);                     /* interrompt la course : compte ce qui est fait */
void run_close(void);
