/*
 * puca_sfx.h — effets sonores de l'app Púca (non bloquant).
 * Sons fabriqués par tools/puca3d/sounds.py, lus dans assets/puca.pak et
 * mélangés (six voix) : un effet n'attend ni ne coupe le précédent.
 */
#pragma once
#include <stdbool.h>

typedef enum {
    SFX_TAP, SFX_HATCH, SFX_EAT, SFX_TREAT, SFX_HAPPY, SFX_REFUSE, SFX_CLEAN, SFX_HEAL,
    SFX_EVOLVE, SFX_WIN, SFX_LOSE, SFX_RIGHT, SFX_WRONG, SFX_CLOVER, SFX_LIGHT,
    SFX_LEVEL, SFX_TREASURE, SFX_PURR,
    SFX_STEP, SFX_JUMP, SFX_BOUNCE, SFX_CRASH, SFX_GHOST, SFX_THROUGH,
    SFX_WISP0, SFX_WISP_N = 10,             /* feux follets : dix notes qui montent */
    SFX_COUNT = SFX_WISP0 + SFX_WISP_N
} puca_sfx_t;

void puca_sfx(puca_sfx_t s);                /* depuis la tâche app */
/* app visible : le haut-parleur reste prêt, chaque son part aussitôt ;
 * false : les sons en cours se terminent, puis l'ampli est coupé */
void puca_sfx_session(bool on);
