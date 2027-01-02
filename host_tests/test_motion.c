/* Décisions du capteur de mouvement : poignet levé, baissé, retourné, activité. */
#include <stdio.h>
#include <stdlib.h>
#include "motion_logic.h"
#define CHECK(c) do { if (!(c)) { printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); exit(1); } } while (0)
#define S(n) ((uint64_t)(n) * MACT_TICKS)

int main(void)
{
    const pose_conf_t c = { 600, 200, 100, 700 };
    pose_t p = { 0 };
    int64_t t = 1000, ok = 0;
    /* bras qui monte pendant 300 ms puis se pose : accepté 100 ms après */
    for (int i = 0; i < 40 && !ok; i++, t += 20) {
        int z = i < 15 ? i * 60 : 900;
        if (pose_step(&p, &c, 1000 - z, 100, z, t)) ok = t;
    }
    CHECK(ok && ok - 1000 <= 440);
    /* écran vers le bas, ou bras balancé : jamais */
    p = (pose_t){ 0 };
    for (int i = 0; i < 40; i++) CHECK(!pose_step(&p, &c, 0, 0, -1000, i * 20));
    p = (pose_t){ 0 };
    for (int i = 0; i < 40; i++) CHECK(!pose_step(&p, &c, (i & 1) ? 400 : -400, 0, 800, i * 20));

    /* sens de Z inconnu : accepté dans les deux sens ; appris au toucher */
    CHECK(face_z(0, -900) == 900 && face_z(0, 900) == 900);
    int votes = 0;
    for (int i = 0; i < 20; i++) votes = face_learn(votes, -950);
    CHECK(votes == -8 && face_z(votes, -950) == 950 && face_z(votes, 950) == -950);
    for (int i = 0; i < 20; i++) votes = face_learn(votes, 100);   /* penchée : n'apprend rien */
    CHECK(votes == -8);
    for (int i = 0; i < 16; i++) votes = face_learn(votes, 900);
    CHECK(votes == 8 && face_z(votes, -900) == -900);

    view_t v; view_ev_t e = VIEW_NONE;
    /* lecture puis bras baissé */
    view_reset(&v); t = 5000;
    for (int i = 0; i < 20; i++, t += 150) CHECK(view_step(&v, 850, t) == VIEW_NONE);
    int64_t t1 = t;
    while (!(e = view_step(&v, 50, t)) && t < t1 + 3000) t += 150;
    CHECK(e == VIEW_LOWERED && t - t1 >= 600 && t - t1 <= 900);
    /* jamais regardée (lecture allongé) : on n'éteint pas */
    view_reset(&v);
    for (int i = 0; i < 50; i++, t += 150) CHECK(view_step(&v, 100, t) == VIEW_NONE);
    /* secousse brève sous le seuil : rien */
    view_reset(&v);
    for (int i = 0; i < 60; i++, t += 150) CHECK(view_step(&v, i % 6 == 5 ? 0 : 800, t) == VIEW_NONE);
    /* retournée */
    view_reset(&v); e = VIEW_NONE;
    view_step(&v, 300, t);
    for (int i = 0; i < 4 && !e; i++) e = view_step(&v, -950, t += 150);
    CHECK(e == VIEW_FLIPPED);
    /* déjà à l'envers au réveil : rien */
    view_reset(&v);
    for (int i = 0; i < 20; i++) CHECK(view_step(&v, -950, t += 150) == VIEW_NONE);

    mact_t a = { 0 };
    act_event(&a, 0x0200, S(100));                       /* marche */
    act_event(&a, 0x0200, S(110));                       /* doublon */
    act_event(&a, 0x0402, S(160));                       /* marche -> course */
    CHECK(act_seconds(&a, MACT_WALK) == 60 && a.cur == 1 << MACT_RUN);
    act_split(&a, S(200));
    act_event(&a, 0x0004, S(190));                       /* fin livrée en retard */
    CHECK(act_seconds(&a, MACT_RUN) == 30 && a.cur == 0);
    act_event(&a, 0x0008, S(300));                       /* fin sans début */
    CHECK(act_seconds(&a, MACT_BIKE) == 0);
    act_event(&a, 0x1000, S(400000));
    act_split(&a, S(5));                                 /* horloge repartie de zéro */
    CHECK(act_seconds(&a, MACT_CAR) == 0);
    puts("motion : ok");
    return 0;
}
