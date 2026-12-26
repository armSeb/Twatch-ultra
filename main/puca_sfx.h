/* puca_sfx.h — petits airs « 8 bits » de l'app Púca (non bloquant) */
#pragma once
#include <stdbool.h>

typedef enum {
    SFX_TAP, SFX_HATCH, SFX_EAT, SFX_TREAT, SFX_HAPPY, SFX_REFUSE, SFX_CLEAN, SFX_HEAL,
    SFX_EVOLVE, SFX_WIN, SFX_LOSE, SFX_RIGHT, SFX_WRONG, SFX_CLOVER, SFX_LIGHT,
    SFX_LEVEL, SFX_TREASURE, SFX_PURR,
    /* course : brefs, ils ne se bousculent pas */
    SFX_STEP, SFX_JUMP, SFX_BOUNCE, SFX_CRASH, SFX_GHOST,
    SFX_WISP0, SFX_WISP5 = SFX_WISP0 + 5,
    SFX_COUNT
} puca_sfx_t;

void puca_sfx(puca_sfx_t s);
/* session (course) : le flux audio reste ouvert, les sons partent sans délai
 * et peuvent se couper l'un l'autre */
void puca_sfx_session(bool on);
