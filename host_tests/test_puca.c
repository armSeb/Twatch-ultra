/* Tests PC de la vie du Púca (puca_model.c) */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "puca_model.h"

#define H 3600
#define D 86400
static const int32_t TZ = 60;                       /* Paris, heure d'hiver */
static time_t at(int day, int hour) { return 1767225600 + day * D + hour * H - TZ * 60; }   /* 01/01/2026 local */

static void care(puca_t *p, time_t t)               /* une visite attentionnée */
{
    puca_update(p, t, TZ, 0, 0);
    while (puca_feed(p, t, TZ) == PR_OK) {}
    puca_clean(p);
    puca_heal(p);
    if (puca_play_ok(p, t, TZ) == PR_OK) puca_play_done(p, 4, 5);
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    puca_t p = { 0 };
    puca_new(&p);
    assert(p.stage == PS_EGG);
    /* l'œuf n'évolue pas tout seul */
    puca_update(&p, at(5, 12), TZ, 5000, 5);
    assert(p.stage == PS_EGG && p.clovers == 0);
    for (int i = 0; i < PUCA_HATCH_TAPS - 1; i++) assert(!puca_egg_tap(&p, at(0, 9)));
    assert(puca_egg_tap(&p, at(0, 9)) && p.stage == PS_BABY);
    for (int h = 12; h <= 21; h += 3) care(&p, at(0, h));

    /* la nuit il dort : pas de repas, la lumière éteinte le repose mieux */
    puca_update(&p, at(0, 23), TZ, 0, 0);
    assert(puca_asleep(&p, at(0, 23), TZ));
    assert(puca_feed(&p, at(0, 23), TZ) == PR_ASLEEP);
    puca_light(&p);
    uint16_t e = p.energy;
    puca_update(&p, at(1, 6), TZ, 0, 1);
    assert(p.energy > e && p.light_off);
    puca_update(&p, at(1, 8), TZ, 0, 1);
    assert(!p.light_off);                                /* rallumée au réveil */

    /* repas : satiété, digestion → crotte trois heures plus tard */
    puca_clean(&p);
    p.digest = 0; p.digest_s = 0; p.events = 0;
    p.hunger = 500;
    assert(puca_feed(&p, at(1, 8), TZ) == PR_OK && p.digest == 1);
    puca_update(&p, at(1, 11) + 600, TZ, 0, 1);
    assert(p.poops == 1 && (p.events & PE_POOP));
    assert(puca_clean(&p) == PR_OK && p.poops == 0);
    assert(puca_feed(&p, at(1, 11), TZ) == PR_OK);

    /* marche : un trèfle par 1000 pas du jour */
    uint16_t c0 = p.clovers;
    puca_update(&p, at(1, 12), TZ, 2500, 1);
    assert(p.clovers == c0 + 2);
    puca_update(&p, at(1, 12) + 300, TZ, 3100, 1);
    assert(p.clovers == c0 + 3);
    puca_update(&p, at(2, 12), TZ, 400, 2);            /* nouveau jour : compteur reparti */
    assert(p.clovers == c0 + 3 + p.gift && p.gift && p.steps_seen == 400);
    assert(puca_treat(&p, at(2, 12), TZ) == PR_OK && p.clovers == c0 + 2 + p.gift);

    /* soigné régulièrement : jeune à 24 h, adulte à 72 h, forme selon les soins */
    for (int d = 2; d <= 4; d++) for (int h = 8; h <= 20; h += 3) care(&p, at(d, h));
    assert(p.stage == PS_ADULT && p.form == PF_HORSE);
    printf("adulte soigné : %s, soins %d %%\n", p.form == PF_HORSE ? "cheval" : "?", puca_care_pct(&p));

    /* un grand marcheur bien soigné devient lièvre */
    puca_t q = { 0 };
    puca_new(&q);
    for (int i = 0; i < PUCA_HATCH_TAPS; i++) puca_egg_tap(&q, at(0, 9));
    for (int d = 0; d <= 3; d++) for (int h = 9; h <= 21; h += 3) { care(&q, at(d, h)); puca_update(&q, at(d, h), TZ, (uint32_t)(h - 8) * 700, (uint32_t)d); }
    assert(q.stage == PS_ADULT && q.form == PF_HARE);

    /* négligé : malade, puis bouc, puis parti au bout de 48 h d'abandon */
    puca_t n = { 0 };
    puca_new(&n);
    for (int i = 0; i < PUCA_HATCH_TAPS; i++) puca_egg_tap(&n, at(0, 9));
    puca_update(&n, at(1, 15), TZ, 0, 1);
    assert(n.sick && (n.events & PE_SICK));
    assert(puca_play_ok(&n, at(1, 15), TZ) == PR_SICK);
    assert(puca_heal(&n) == PR_OK && !n.sick);
    for (int d = 1; d <= 3; d++) { puca_update(&n, at(d, 12), TZ, 0, (uint32_t)d); puca_feed(&n, at(d, 12), TZ); }
    puca_update(&n, at(3, 20), TZ, 0, 3);
    assert(n.stage == PS_ADULT && n.form == PF_GOAT);
    puca_update(&n, at(9, 12), TZ, 0, 9);
    assert(n.stage == PS_GONE && (n.events & PE_GONE));
    puca_new(&n);
    assert(n.stage == PS_EGG);

    /* horloge reculée, très longue absence : pas de boucle infinie */
    puca_t r = q;
    puca_update(&r, at(1, 0), TZ, 0, 1);
    puca_update(&r, at(400, 12), TZ, 0, 400);
    assert(r.stage == PS_GONE);
    /* le coucher plus tôt : refusé l'après-midi, accepté après le coucher du soleil,
     * il dort jusqu'à 7 h ; rallumer avant 22 h le réveille */
    puca_t b = { 0 };
    puca_new(&b);
    for (int i = 0; i < PUCA_HATCH_TAPS; i++) puca_egg_tap(&b, at(0, 9));
    assert(puca_bedtime(&b, at(0, 15), TZ) == PR_TOO_EARLY);
    assert(puca_evening(at(0, 19), TZ) && puca_bedtime(&b, at(0, 19), TZ) == PR_OK);
    assert(puca_asleep(&b, at(0, 20), TZ) && b.light_off);
    assert(puca_bedtime(&b, at(0, 20), TZ) == PR_OK && !b.light_off && !puca_asleep(&b, at(0, 20), TZ));
    assert(puca_bedtime(&b, at(0, 20) + 60, TZ) == PR_OK);
    puca_update(&b, at(0, 21), TZ, 0, 0);
    uint16_t eb = b.energy;
    puca_update(&b, at(0, 21) + 1800, TZ, 0, 0);
    assert(b.energy > eb);                                 /* il récupère dès 21 h */
    puca_update(&b, at(1, 8), TZ, 0, 1);
    assert(!puca_asleep(&b, at(1, 8), TZ) && b.bed == 0 && !b.light_off);

    /* soleil : 17 novembre (heure d'hiver) et 21 juin (heure d'été) au centre de la France */
    float sr, st;
    puca_sun(320, 60, &sr, &st);
    printf("17/11 : lever %.2f h, coucher %.2f h\n", sr, st);
    assert(sr > 7.8f && sr < 8.4f && st > 16.9f && st < 17.4f);
    puca_sun(171, 120, &sr, &st);
    printf("21/06 : lever %.2f h, coucher %.2f h\n", sr, st);
    assert(sr > 5.7f && sr < 6.2f && st > 21.6f && st < 22.1f);
    /* progression : reprise d'un état v2, niveaux, quêtes, garde-robe, course */
    puca_t v = { 0 };
    puca_new(&v);
    for (int i = 0; i < PUCA_HATCH_TAPS; i++) puca_egg_tap(&v, at(0, 9));
    memset(&v.xp, 0xA5, sizeof v - PUCA_V2_SIZE);          /* v2 : la suite n'existe pas */
    memset(&v.xp, 0, sizeof v - PUCA_V2_SIZE);
    v.ver = 2; v.clovers = 4;
    puca_upgrade(&v);
    assert(v.ver == PUCA_VER && v.level == 1 && puca_owned(&v, PK_COAT, 0) && !puca_owned(&v, PK_COAT, 1));
    v.events = 0;
    puca_update(&v, at(0, 10), TZ, 0, 100);
    assert((v.events & PE_GIFT) && v.streak == 1 && v.gift == 3 && v.clovers == 7);
    assert(v.q_type[0] != v.q_type[1] && v.q_type[1] != v.q_type[2] && v.q_type[0] != v.q_type[2] && !puca_quest_ready(&v));
    puca_update(&v, at(0, 11), TZ, 0, 100);
    assert(v.clovers == 7 && v.find && (v.events & PE_FIND));   /* un seul cadeau par jour, une trouvaille */
    int cl;
    int tr = puca_find_open(&v, at(0, 11), &cl);
    assert((tr >= 0) != (cl > 0) && !v.find);
    assert(puca_wear(&v, PK_COAT, 5) == PR_LOCKED);
    v.clovers = 0;
    assert(puca_wear(&v, PK_COAT, 1) == PR_NO_CLOVER);
    v.clovers = 15;
    assert(puca_wear(&v, PK_COAT, 1) == PR_OK && v.clovers == 0 && v.use[PK_COAT] == 1);
    assert(puca_wear(&v, PK_COAT, 0) == PR_OK && puca_wear(&v, PK_COAT, 1) == PR_OK && v.clovers == 0);
    assert(puca_wear(&v, PK_FORM, PF_GOAT) == PR_LOCKED);  /* pas encore adulte */
    for (int i = 0; i < PUCA_QUESTS; i++) { assert(puca_quest_claim(&v, i) == -1 && !puca_quest_claimed(&v, i)); v.q_prog[i] = (uint16_t)puca_quest_goal(v.q_type[i]); }
    uint16_t t0 = v.treasures;
    assert(puca_quest_ready(&v) && puca_quest_claim(&v, 0) == -1 && puca_quest_claim(&v, 1) == -1);
    assert(puca_quest_claim(&v, 2) >= 0 && v.treasures != t0 && !puca_quest_ready(&v) && puca_quest_claim(&v, 2) == -1);
    bool rec;
    v.run_clovers = 0; v.energy = PUCA_MAX;
    assert(puca_run_done(&v, 500, 45, 1, &rec) == 2 && rec && v.best == 500);
    assert(puca_run_done(&v, 400, 2000, 0, &rec) == 13 && !rec && puca_run_done(&v, 400, 2000, 0, &rec) == 0);
    puca_update(&v, at(1, 10), TZ, 0, 101);
    assert(v.streak == 2 && v.run_clovers == 0);
    puca_update(&v, at(1, 11), TZ, 0, 105);
    assert(v.streak == 1);
    v.stage = PS_ADULT; v.form = PF_HORSE; v.level = 9;
    assert(puca_wear(&v, PK_FORM, PF_GOAT) == PR_OK && puca_form(&v) == PF_GOAT && puca_wear(&v, PK_FORM, PF_HORSE) == PR_OK && puca_form(&v) == PF_HORSE);
    v.treasures = (1 << PUCA_TREASURES) - 1;               /* collection complète : des trèfles */
    for (int i = 0; i < 50; i++) { v.find = 1; assert(puca_find_open(&v, at(2, 9), &cl) == -1 && cl > 0); }
    puca_xp(&v, 60000);
    assert(v.level <= 99 && v.xp < puca_xp_need(v.level));
    uint16_t lv = v.level;
    puca_new(&v);                                          /* nouvel œuf : la progression reste */
    assert(v.stage == PS_EGG && v.level == lv && puca_owned(&v, PK_COAT, 1) && v.treasures);

    printf("Púca : OK (taille de l'état %u o)\n", (unsigned)sizeof(puca_t));
    return 0;
}
