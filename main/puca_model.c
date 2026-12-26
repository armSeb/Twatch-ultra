/* puca_model.c — voir puca_model.h */
#include "puca_model.h"
#include <math.h>
#include <stddef.h>
#include <string.h>

_Static_assert(offsetof(puca_t, bed) == PUCA_V1_SIZE, "état v1 : préfixe inchangé");
_Static_assert(offsetof(puca_t, xp) == PUCA_V2_SIZE, "état v2 : préfixe inchangé");

#define TICK      300                     /* s */
#define MAX_GAP   (7 * 86400)
#define H         3600
#define NIGHT_FROM 22
#define NIGHT_TO   7

#define TEEN_AT   (24 * H)
#define ADULT_AT  (72 * H)
#define GONE_AFTER (48 * H)
#define SICK_HUNGRY (4 * H)
#define SICK_DIRTY  (3 * H)
#define POOP_EVERY  (3 * H)
#define FIND_EVERY  (5 * H)

static int clampi(int v) { return v < 0 ? 0 : v > PUCA_MAX ? PUCA_MAX : v; }
static void add(uint16_t *v, int d) { *v = (uint16_t)clampi((int)*v + d); }

static void clover(puca_t *p, int n) { p->clovers = (uint16_t)(p->clovers + n > 999 ? 999 : p->clovers + n); }

uint32_t puca_rand(puca_t *p)
{
    uint32_t x = p->rng ? p->rng : 0x9E3779B9u;           /* xorshift32 */
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return p->rng = x;
}

void puca_new(puca_t *p)
{
    uint8_t snd = p->ver ? p->sound : 1;
    uint32_t r = p->rng;
    /* la progression (niveau, garde-robe, trésors, trèfles) survit au départ */
    puca_t k = *p;
    memset(p, 0, sizeof *p);
    if (k.ver == PUCA_VER) {
        memcpy(&p->xp, &k.xp, sizeof *p - offsetof(puca_t, xp));
        p->use[PK_FORM] = 0;
        p->find = 0;
        p->clovers = k.clovers;
    }
    p->ver = PUCA_VER;
    puca_upgrade(p);
    p->stage = p->prev_stage = PS_EGG;
    p->sound = snd;
    p->rng = r ? r : 0x1234567u;
}

static int local_hour(time_t t, int32_t tz_min)
{
    int64_t l = (int64_t)t + (int64_t)tz_min * 60;
    int64_t s = l % 86400;
    if (s < 0) s += 86400;
    return (int)(s / 3600);
}

static bool night_at(time_t t, int32_t tz_min)
{
    int h = local_hour(t, tz_min);
    return h >= NIGHT_FROM || h < NIGHT_TO;
}

/* réveil à 7 h locales après l'heure du coucher */
static uint32_t wake_after(uint32_t bed, int32_t tz_min)
{
    int64_t l = (int64_t)bed + (int64_t)tz_min * 60;
    int64_t s = l % 86400;
    if (s < 0) s += 86400;
    int64_t w = l - s + NIGHT_TO * 3600;
    if (l >= w) w += 86400;
    return (uint32_t)(w - (int64_t)tz_min * 60);
}

static bool sleeping_at(const puca_t *p, time_t t, int32_t tz_min)
{
    if (night_at(t, tz_min)) return true;
    return p->bed && (uint32_t)t >= p->bed && (uint32_t)t < wake_after(p->bed, tz_min);
}

bool puca_asleep(const puca_t *p, time_t now, int32_t tz_min)
{
    return p->stage >= PS_BABY && p->stage <= PS_ADULT && sleeping_at(p, now, tz_min);
}

bool puca_evening(time_t now, int32_t tz_min)
{
    time_t l = now + (time_t)tz_min * 60;
    struct tm t;
    gmtime_r(&l, &t);
    float h = t.tm_hour + t.tm_min / 60.0f, rise, set;
    puca_sun(t.tm_yday, tz_min, &rise, &set);
    return h >= set || h >= 20.0f || h < NIGHT_TO;
}

puca_res_t puca_bedtime(puca_t *p, time_t now, int32_t tz_min)
{
    if (p->stage < PS_BABY || p->stage > PS_ADULT) return PR_NOTHING;
    if (puca_asleep(p, now, tz_min)) {
        p->light_off = !p->light_off;
        if (!p->light_off && !night_at(now, tz_min)) p->bed = 0;   /* rallumé tôt : il se lève */
        return PR_OK;
    }
    if (!puca_evening(now, tz_min)) return PR_TOO_EARLY;
    p->bed = (uint32_t)now;
    p->light_off = 1;
    return PR_OK;
}

uint32_t puca_age_h(const puca_t *p, time_t now)
{
    if (p->stage == PS_EGG || p->stage == PS_GONE || (uint32_t)now < p->born) return 0;
    return ((uint32_t)now - p->born) / H;
}

int puca_care_pct(const puca_t *p)
{
    return p->care_n ? (int)(p->care_sum / p->care_n / 10) : 100;
}

static void grow(puca_t *p, uint32_t t)
{
    uint32_t age = t - p->born;
    if (p->stage == PS_BABY && age >= TEEN_AT) {
        p->stage = PS_TEEN;
        p->events |= PE_EVOLVED;
    } else if (p->stage == PS_TEEN && age >= ADULT_AT) {
        uint32_t days = age / 86400 ? age / 86400 : 1;
        int care = puca_care_pct(p);
        p->form = care >= 60 ? (p->steps_total / days >= 5000 ? PF_HARE : PF_HORSE) : PF_GOAT;
        p->stage = PS_ADULT;
        p->events |= PE_EVOLVED;
    }
}

static void tick(puca_t *p, uint32_t t, int32_t tz_min)
{
    bool night = sleeping_at(p, t, tz_min);
    bool was_night = sleeping_at(p, t - TICK, tz_min);
    if (was_night && !night) { p->light_off = 0; p->bed = 0; }   /* réveil : lumière rallumée */

    if (night) {
        add(&p->hunger, -2);
        add(&p->energy, p->light_off ? 25 : 10);
        if (!p->light_off) add(&p->mood, -2);             /* dort mal à la lumière */
    } else {
        add(&p->hunger, -8);                               /* ~10 h de plein à vide */
        add(&p->energy, -3 - (p->sick ? 3 : 0));          /* ~28 h de plein à vide */
        add(&p->mood, -5 - 2 * p->poops - (p->sick ? 5 : 0) - (p->hunger == 0 ? 5 : 0));
        if (p->digest) {
            p->digest_s += TICK;
            if (p->digest_s >= POOP_EVERY) {
                p->digest_s = 0;
                p->digest--;
                if (p->poops < PUCA_POOPS) { p->poops++; p->events |= PE_POOP; }
            }
        }
        int clean = PUCA_MAX - 300 * p->poops;
        p->care_sum += (uint32_t)((p->hunger + p->mood + (clean < 0 ? 0 : clean) + (p->sick ? 0 : PUCA_MAX)) / 4);
        p->care_n++;
        grow(p, t);
    }
    p->hungry_s = p->hunger == 0 ? p->hungry_s + TICK : 0;
    p->dirty_s = p->poops >= 3 ? p->dirty_s + TICK : 0;
    if (!p->sick && (p->hungry_s >= SICK_HUNGRY || p->dirty_s >= SICK_DIRTY)) {
        p->sick = 1;
        p->events |= PE_SICK;
    }
    p->neglect_s = (p->hunger == 0 && p->mood == 0) ? p->neglect_s + TICK : 0;
    if (p->neglect_s >= GONE_AFTER) {
        p->stage = PS_GONE;
        p->events |= PE_GONE;
    }
}

static void new_day(puca_t *p, uint32_t now, uint32_t day)
{
    if (day == p->day) return;
    p->streak = p->day && day == p->day + 1 ? (uint16_t)(p->streak + 1) : 1;
    p->day = day;
    p->gift = (uint8_t)(2 + (p->streak > 6 ? 6 : p->streak));
    clover(p, p->gift);
    p->events |= PE_GIFT;
    p->pets = p->run_clovers = 0;
    p->q_claim = 0;
    memset(p->q_prog, 0, sizeof p->q_prog);
    /* trois quêtes différentes, dont une au moins de course ou de marche */
    p->q_type[0] = (uint8_t)(puca_rand(p) % 4);
    for (int i = 1; i < PUCA_QUESTS; i++) {
        bool dup;
        do {
            p->q_type[i] = (uint8_t)(puca_rand(p) % PQ_COUNT);
            dup = false;
            for (int j = 0; j < i; j++) dup |= p->q_type[j] == p->q_type[i];
        } while (dup);
    }
    if (!p->find_t) p->find_t = now - FIND_EVERY + 1800;   /* la première vient vite */
}

void puca_update(puca_t *p, time_t now, int32_t tz_min, uint32_t steps, uint32_t day)
{
    uint32_t n = (uint32_t)now;
    if (p->stage == PS_EGG || p->stage == PS_GONE) { p->last = n; return; }
    if (n < p->last) { p->last = n; return; }              /* horloge reculée */
    if (n - p->last > MAX_GAP) p->last = n - MAX_GAP;
    while (p->last + TICK <= n && p->stage != PS_GONE) {
        p->last += TICK;
        tick(p, p->last, tz_min);
    }
    if (p->stage == PS_GONE) return;

    new_day(p, n, day);
    /* marche : humeur, et un trèfle par tranche de 1000 pas du jour */
    if (day != p->steps_day) { p->steps_day = day; p->steps_seen = 0; }
    if (steps > p->steps_seen) {
        uint32_t d = steps - p->steps_seen;
        uint32_t c = steps / 1000 - p->steps_seen / 1000;
        if (c) { p->clovers = (uint16_t)(p->clovers + c > 999 ? 999 : p->clovers + c); p->events |= PE_CLOVER; }
        add(&p->mood, (int)(d / 20 > 300 ? 300 : d / 20));
        p->steps_total += d;
        p->steps_seen = steps;
    }
    for (int i = 0; i < PUCA_QUESTS; i++)
        if (p->q_type[i] == PQ_WALK && steps > p->q_prog[i]) p->q_prog[i] = (uint16_t)(steps > 60000 ? 60000 : steps);
    /* de temps en temps, il gratte la terre et trouve quelque chose */
    if (!p->find && !p->sick && !sleeping_at(p, now, tz_min) && n - p->find_t >= FIND_EVERY) {
        p->find = 1;
        p->events |= PE_FIND;
    }
}

bool puca_egg_tap(puca_t *p, time_t now)
{
    if (p->stage != PS_EGG) return false;
    if (++p->egg_taps < PUCA_HATCH_TAPS) return false;
    p->stage = p->prev_stage = PS_BABY;
    p->born = p->last = (uint32_t)now;
    p->hunger = 700; p->mood = 800; p->energy = PUCA_MAX;
    p->rng ^= (uint32_t)now;
    return true;
}

puca_res_t puca_feed(puca_t *p, time_t now, int32_t tz_min)
{
    if (puca_asleep(p, now, tz_min)) return PR_ASLEEP;
    if (p->hunger >= 900) return PR_FULL;
    add(&p->hunger, 350);
    add(&p->mood, 30);
    if (p->digest < 3) p->digest++;
    puca_xp(p, 8);
    puca_quest(p, PQ_FEED, 1);
    return PR_OK;
}

puca_res_t puca_treat(puca_t *p, time_t now, int32_t tz_min)
{
    if (puca_asleep(p, now, tz_min)) return PR_ASLEEP;
    if (!p->clovers) return PR_NO_CLOVER;
    if ((uint32_t)now - p->treat_t > 2 * H) p->treats = 0;
    if (p->treats >= 3) return PR_FULL;                   /* pas trop de gâteau */
    p->clovers--;
    p->treats++;
    p->treat_t = (uint32_t)now;
    add(&p->mood, 250);
    add(&p->hunger, 80);
    puca_xp(p, 4);
    return PR_OK;
}

puca_res_t puca_play_ok(const puca_t *p, time_t now, int32_t tz_min)
{
    if (puca_asleep(p, now, tz_min)) return PR_ASLEEP;
    if (p->sick) return PR_SICK;
    if (p->energy < 100) return PR_TIRED;
    return PR_OK;
}

void puca_play_done(puca_t *p, int wins, int rounds)
{
    p->games++;
    add(&p->energy, -60);                                 /* une partie : 6 % */
    if (wins * 2 > rounds) {
        p->wins++;
        clover(p, 1);
        add(&p->mood, 300);
        puca_xp(p, 10);
        puca_quest(p, PQ_GUESS, 1);
    } else {
        add(&p->mood, 100);
    }
}

puca_res_t puca_clean(puca_t *p)
{
    if (!p->poops) return PR_NOTHING;
    p->poops = 0;
    p->dirty_s = 0;
    puca_xp(p, 5);
    add(&p->mood, 50);
    return PR_OK;
}

puca_res_t puca_heal(puca_t *p)
{
    if (!p->sick) return PR_NOTHING;
    p->sick = 0;
    p->hungry_s = p->dirty_s = 0;
    add(&p->mood, -30);                                   /* c'est amer */
    return PR_OK;
}

void puca_light(puca_t *p) { p->light_off = !p->light_off; }

void puca_sun(int yday, int32_t tz_min, float *rise, float *set)
{
    const float lat = 46.5f * (float)M_PI / 180, lon = 2.5f;
    int n = yday + 1;
    float decl = 23.44f * (float)M_PI / 180 * sinf(2 * (float)M_PI * (284 + n) / 365.0f);
    float b = 2 * (float)M_PI * (n - 81) / 364.0f;
    float eot = 9.87f * sinf(2 * b) - 7.53f * cosf(b) - 1.5f * sinf(b);         /* minutes */
    float c = (sinf(-0.833f * (float)M_PI / 180) - sinf(lat) * sinf(decl)) / (cosf(lat) * cosf(decl));
    if (c > 1) c = 1;
    if (c < -1) c = -1;
    float half = acosf(c) * 180 / (float)M_PI / 15.0f;                          /* heures */
    float noon = 12.0f - lon / 15.0f - eot / 60.0f + tz_min / 60.0f;
    *rise = noon - half;
    *set = noon + half;
}

/* ------------------------------------------------------------------ progression */
void puca_upgrade(puca_t *p)
{
    p->ver = PUCA_VER;
    if (!p->level) p->level = 1;
    for (int k = 0; k < PK_COUNT; k++) p->own[k] |= 1;     /* le premier de chaque est offert */
}

int puca_form(const puca_t *p) { return p->use[PK_FORM] ? p->use[PK_FORM] : p->form; }

uint32_t puca_xp_need(int level) { return 40u + 20u * (uint32_t)(level > 48 ? 48 : level); }

void puca_xp(puca_t *p, int n)
{
    uint32_t x = p->xp + (uint32_t)(n < 0 ? 0 : n);
    while (p->level < 99 && x >= puca_xp_need(p->level)) {
        x -= puca_xp_need(p->level);
        p->level++;
        clover(p, 3);
        p->events |= PE_LEVEL;
    }
    p->xp = (uint16_t)(x > 60000 ? 60000 : x);
}

static const puca_item_t SHOP[PK_COUNT][6] = {
    [PK_COAT]  = { { 0, 1 }, { 15, 1 }, { 20, 2 }, { 25, 3 }, { 30, 4 }, { 60, 7 } },
    [PK_ACC]   = { { 0, 1 }, { 10, 1 }, { 25, 3 }, { 40, 5 } },
    [PK_SCENE] = { { 0, 1 }, { 30, 2 }, { 45, 4 } },
    [PK_FORM]  = { { 0, 1 }, { 0, 5 }, { 0, 7 }, { 0, 9 } },
};

int puca_shop_count(int kind)
{
    static const uint8_t N[PK_COUNT] = { PUCA_COATS, PUCA_ACCS, PUCA_SCENES, 4 };
    return kind >= 0 && kind < PK_COUNT ? N[kind] : 0;
}

puca_item_t puca_shop(int kind, int i)
{
    return i >= 0 && i < puca_shop_count(kind) ? SHOP[kind][i] : (puca_item_t){ 0, 99 };
}

bool puca_owned(const puca_t *p, int kind, int i)
{
    if (kind == PK_FORM) return i == 0 || i == p->form || p->level >= puca_shop(kind, i).level;
    return i >= 0 && i < puca_shop_count(kind) && (p->own[kind] >> i & 1);
}

puca_res_t puca_wear(puca_t *p, int kind, int i)
{
    if (i < 0 || i >= puca_shop_count(kind)) return PR_NOTHING;
    if (kind == PK_FORM && p->stage != PS_ADULT) return PR_LOCKED;       /* il change de forme adulte */
    if (!puca_owned(p, kind, i)) {
        puca_item_t it = puca_shop(kind, i);
        if (p->level < it.level) return PR_LOCKED;
        if (p->clovers < it.price) return PR_NO_CLOVER;
        p->clovers -= it.price;
        p->own[kind] |= (uint8_t)(1u << i);
    }
    p->use[kind] = (uint8_t)(kind == PK_FORM && i == p->form ? 0 : i);
    return PR_OK;
}

void puca_pet(puca_t *p)
{
    puca_quest(p, PQ_PET, 1);
    if (p->pets < 12) { p->pets++; puca_xp(p, 2); add(&p->mood, 15); }   /* au-delà : pour le plaisir */
}

int puca_quest_goal(int t)
{
    static const uint16_t G[PQ_COUNT] = { 3000, 800, 300, 60, 2, 6, 1 };
    return t >= 0 && t < PQ_COUNT ? G[t] : 1;
}

int puca_quest_reward(int t)
{
    static const uint8_t R[PQ_COUNT] = { 6, 5, 6, 5, 3, 3, 4 };
    return t >= 0 && t < PQ_COUNT ? R[t] : 0;
}

void puca_quest(puca_t *p, int type, int n)
{
    for (int i = 0; i < PUCA_QUESTS; i++) {
        if (p->q_type[i] != type || n <= 0) continue;
        int v = type == PQ_RUN_ONE ? (n > p->q_prog[i] ? n : p->q_prog[i]) : p->q_prog[i] + n;
        p->q_prog[i] = (uint16_t)(v > 60000 ? 60000 : v);
    }
}

bool puca_quest_done(const puca_t *p, int i) { return p->day && p->q_prog[i] >= puca_quest_goal(p->q_type[i]); }
bool puca_quest_claimed(const puca_t *p, int i) { return p->q_claim >> i & 1; }

bool puca_quest_ready(const puca_t *p)
{
    for (int i = 0; i < PUCA_QUESTS; i++) if (puca_quest_done(p, i) && !puca_quest_claimed(p, i)) return true;
    return false;
}

/* un trésor qu'il n'a pas encore ; -1 si la collection est complète */
static int new_treasure(puca_t *p)
{
    int miss = 0;
    for (int i = 0; i < PUCA_TREASURES; i++) miss += !(p->treasures >> i & 1);
    if (!miss) return -1;
    int k = (int)(puca_rand(p) % (uint32_t)miss);
    for (int i = 0; i < PUCA_TREASURES; i++) {
        if (p->treasures >> i & 1) continue;
        if (!k--) { p->treasures |= (uint16_t)(1u << i); puca_xp(p, 30); return i; }
    }
    return -1;
}

int puca_quest_claim(puca_t *p, int i)
{
    if (i < 0 || i >= PUCA_QUESTS || !puca_quest_done(p, i) || puca_quest_claimed(p, i)) return -1;
    p->q_claim |= (uint8_t)(1u << i);
    clover(p, puca_quest_reward(p->q_type[i]));
    puca_xp(p, 25);
    if (p->q_claim != (1 << PUCA_QUESTS) - 1) return -1;
    int t = new_treasure(p);
    if (t < 0) clover(p, 10);
    return t;
}

int puca_find_open(puca_t *p, time_t now, int *clovers)
{
    *clovers = 0;
    if (!p->find) return -1;
    p->find = 0;
    p->find_t = (uint32_t)now;
    puca_xp(p, 6);
    if (puca_rand(p) % 100 < 45) {
        int t = new_treasure(p);
        if (t >= 0) return t;
    }
    *clovers = 2 + (int)(puca_rand(p) % 4);
    clover(p, *clovers);
    return -1;
}

int puca_run_done(puca_t *p, int meters, int wisps, int bonus, bool *record)
{
    if (meters < 0) meters = 0;
    *record = (uint32_t)meters > p->best;
    if (*record) p->best = (uint32_t)meters;
    p->run_total += (uint32_t)meters;
    p->games++;
    bool tired = p->energy < 100;                         /* épuisé : il court pour le plaisir */
    int c = tired ? 0 : wisps / 30 + bonus;
    if (p->run_clovers + c > 15) c = 15 - p->run_clovers; /* au plus 15 trèfles par jour */
    if (c < 0) c = 0;
    p->run_clovers = (uint16_t)(p->run_clovers + c);
    clover(p, c);
    puca_xp(p, meters / 25 > 40 ? 40 : meters / 25);
    add(&p->energy, -40);
    add(&p->mood, meters > 100 ? 150 : 60);
    puca_quest(p, PQ_RUN, meters);
    puca_quest(p, PQ_RUN_ONE, meters);
    puca_quest(p, PQ_WISPS, wisps);
    return c;
}
