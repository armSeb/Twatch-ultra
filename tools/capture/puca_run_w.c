/* puca_run.c avec un pilote automatique : joue la course pour les captures, et
 * vérifie que les obstacles laissent toujours un passage. */
#include <stdio.h>
#define SIM_RUN_HIT(o) sim_hit(o)
static void sim_hit(const void *o);
#include "puca_run.c"

static void sim_hit(const void *p)                             /* ce qui l'entourait à la chute */
{
    const obj_t *h = p;
    printf("chute : type %d voie %.0f, lui x %.2f z %.2f vz %.1f voie %d, %.1f m/s ;", h->type, h->x / LANE, R->x, R->z, R->vz, R->lane, R->sp);
    for (int i = 0; i < NOBJ; i++) if (R->o[i].type && R->o[i].type < O_WISP && fabsf(R->o[i].y - R->pos) < 12) printf(" [%d %+.0f %+.1f]", R->o[i].type, R->o[i].x / LANE, R->o[i].y - R->pos);
    printf("\n");
}

static bool blocks(const obj_t *o, int lane)
{
    return (o->type == O_MENHIR || o->type == O_BUSH || o->type == O_SHROOM) ? fabsf(o->x - lane * LANE) < .62f : o->type == O_LOG;
}

/* à appeler avant chaque image ; renvoie la distance, ou −1 si la course est finie */
int sim_pilot(void)
{
    if (!R || R->over) return -1;
    float look = R->sp * .95f, cost[3] = { 0, 0, 0 };
    for (int i = 0; i < NOBJ; i++) {
        const obj_t *o = &R->o[i];
        float d = o->y - R->pos;
        if (!o->type || d < -.3f || d > look) continue;
        for (int l = 0; l < 3; l++) {
            if (o->type == O_MENHIR && blocks(o, l - 1)) cost[l] += 100 * (1.2f - d / look);
            if (o->type == O_WISP && fabsf(o->x - (l - 1) * LANE) < .5f) cost[l] -= .5f;
        }
    }
    int b = R->lane + 1;
    for (int l = 0; l < 3; l++) if (cost[l] < cost[b] - .2f && (l == 1 || b == 1 || cost[1] < 50)) b = l;
    if (b != R->lane + 1) move(b > R->lane + 1 ? 1 : -1);
    for (int i = 0; i < NOBJ; i++) {
        const obj_t *o = &R->o[i];
        float d = o->y - R->pos;
        if ((o->type == O_LOG || o->type == O_BUSH) && d > 0 && d < R->sp * .24f && blocks(o, R->lane)) jump();
    }
    return (int)R->pos;
}
float sim_ghost(void) { return R ? R->ghost : 0; }
