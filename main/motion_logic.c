/* motion_logic.c — voir motion_logic.h. */
#include "motion_logic.h"
#include <string.h>

static int dist(int a, int b) { return a > b ? a - b : b - a; }

bool pose_step(pose_t *p, const pose_conf_t *c, int x, int y, int z, int64_t t)
{
    if (z < c->zmin) { p->in = false; return false; }
    if (!p->in || dist(x, p->x) > c->box || dist(y, p->y) > c->box || dist(z, p->z) > c->box) {
        *p = (pose_t){ .in = true, .x = x, .y = y, .z = z, .t0 = t };
    }
    return t - p->t0 >= c->hold_ms;
}

int face_learn(int votes, int z)
{
    if (z > 700 && votes < 8) return votes + 1;
    if (z < -700 && votes > -8) return votes - 1;
    return votes;
}

int face_z(int votes, int z)
{
    if (votes >= FACE_KNOWN) return z;
    if (votes <= -FACE_KNOWN) return -z;
    return z < 0 ? -z : z;
}

#define VIEW_UP     500       /* regardée : moins de ~60° de l'horizontale */
#define VIEW_UP_MS  400
#define VIEW_LOW    260       /* baissée : plus de ~75° */
#define VIEW_LOW_MS 600
#define VIEW_FLIP   (-600)    /* retournée : écran vers le bas */
#define VIEW_FLIP_MS 300

void view_reset(view_t *v) { memset(v, 0, sizeof *v); }

static bool held(int64_t *since, bool cond, int64_t t, int ms)
{
    if (!cond) { *since = 0; return false; }
    if (!*since) *since = t;
    return t - *since >= ms;
}

view_ev_t view_step(view_t *v, int z, int64_t t)
{
    if (held(&v->seen, z > VIEW_UP, t, VIEW_UP_MS)) v->armed = true;
    if (z > -200) v->up = true;               /* le retournement part d'une montre non retournée */
    bool flip = held(&v->flip, z < VIEW_FLIP, t, VIEW_FLIP_MS) && v->up;
    bool low = held(&v->low, z < VIEW_LOW, t, VIEW_LOW_MS) && v->armed;
    if (flip) return VIEW_FLIPPED;
    return low ? VIEW_LOWERED : VIEW_NONE;
}

/* ------------------------------------------------------------------ */
#define DAY_TICKS (86400LL * MACT_TICKS)

/* bits Bosch : 1 marche, 2 course, 3 vélo, 4 véhicule ; +8 = début */
static void add(mact_t *a, int k, uint64_t ts)
{
    /* négatif permis : une fin livrée en retard (latence) corrige ce que
     * act_split avait déjà compté */
    int64_t d = (int64_t)(ts - a->t0[k]);
    if (d > DAY_TICKS || d < -DAY_TICKS) return;             /* horloge remise à zéro */
    a->tot[k] += d;
    if (a->tot[k] < 0) a->tot[k] = 0;
}

void act_event(mact_t *a, uint16_t bits, uint64_t ts)
{
    for (int k = 0; k < MACT_N; k++) {
        uint8_t m = (uint8_t)(1u << k);
        if ((bits >> (k + 1) & 1) && (a->cur & m)) { add(a, k, ts); a->cur &= (uint8_t)~m; }
        if ((bits >> (k + 9) & 1) && !(a->cur & m)) { a->t0[k] = ts; a->cur |= m; }
    }
}

void act_split(mact_t *a, uint64_t now)
{
    for (int k = 0; k < MACT_N; k++)
        if (a->cur & (1u << k)) { add(a, k, now); a->t0[k] = now; }
}

void act_stop(mact_t *a) { a->cur = 0; }

uint32_t act_seconds(const mact_t *a, mact_kind_t k) { return (uint32_t)(a->tot[k] / MACT_TICKS); }
