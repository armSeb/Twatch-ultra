/* app_puca.c avec une horloge factice et des raccourcis pour les captures (script_puca.c). */
#include <time.h>
#include "wclock.h"
time_t sim_clock = 1781460000;             /* 14 juin 2026, 20 h à Paris */
static void sim_local(struct tm *o) { time_t t = sim_clock + 7200; gmtime_r(&t, o); }
static bool sim_valid(void) { return true; }
static int32_t sim_tz(void) { return 120; }
#define time(x) sim_clock
#define wclock_local_tm sim_local
#define wclock_time_valid sim_valid
#define wclock_tz_offset_min sim_tz
#include "app_puca.c"
#undef time

/* heure locale (h, min) du même jour */
void sim_puca_hour(int h, int mn) { sim_clock = 1781460000 - 20 * 3600 + h * 3600 + mn * 60; m.last = (uint32_t)sim_clock; if (v_home && s_ld == LD_DONE) { light(true); s_first = true; } }
void sim_puca_set(int stage, int form, int coat, int acc, int scene)
{
    load();
    m.stage = m.prev_stage = (uint8_t)stage; m.form = (uint8_t)form;
    m.use[PK_COAT] = (uint8_t)coat; m.use[PK_ACC] = (uint8_t)acc; m.use[PK_SCENE] = (uint8_t)scene; m.use[PK_FORM] = 0;
    m.own[0] = 0x0F; m.own[1] = 7; m.own[2] = 3; m.clovers = 48; m.level = 6; m.xp = 90;
    m.hunger = 820; m.mood = 900; m.energy = 640; m.poops = 0; m.sick = 0; m.light_off = 0; m.events = 0; m.find = 0;
    m.born = (uint32_t)sim_clock - 9 * 86400; m.last = (uint32_t)sim_clock; m.best = 412; m.run_total = 5230; m.streak = 4;
    m.treasures = 0x2D3; m.sound = 1;
    m.q_type[0] = PQ_RUN; m.q_type[1] = PQ_WISPS; m.q_type[2] = PQ_PET;
    m.q_prog[0] = 520; m.q_prog[1] = 60; m.q_prog[2] = 6; m.q_claim = 4;
    if (v_home) { dress(); if (s_ld == LD_DONE) { s_ld = LD_SCENE; s_ld_step = 0; } refresh_ui(); }
}
void sim_puca_poops(int n, int find, int sick) { m.poops = (uint8_t)n; m.find = (uint8_t)find; m.sick = (uint8_t)sick; refresh_ui(); }
void sim_puca_event(int e) { if (e & PE_GIFT) m.gift = 5; if (e & PE_LEVEL) m.level = 7; if (e & PE_EVOLVED) { m.stage = PS_ADULT; m.prev_stage = PS_TEEN; } m.events |= (uint8_t)e; }
void sim_puca_pos(float x, float yaw) { s_a.x = x; s_a.y = 0; s_a.yaw = s_face = yaw; s_pause = v_ms + 100000; }
