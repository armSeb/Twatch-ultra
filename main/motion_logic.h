/*
 * motion_logic.h — décisions prises sur l'accéléromètre et les événements
 * d'activité du BHI260AP. Sans matériel ni ESP-IDF : testé sur PC
 * (host_tests/test_motion.c). Échelle : 1024 = 1 g, Z > 0 écran vers le haut.
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

/* ---- poignet levé : l'écran regarde vers le haut et la montre reste dans
 * une petite boîte pendant hold_ms. On attend que le bras se pose au lieu de
 * juger à un instant fixe : accepte plus vite, et pardonne un geste lent. */
typedef struct { int zmin, box, hold_ms, timeout_ms; } pose_conf_t;
typedef struct { bool in; int x, y, z; int64_t t0; } pose_t;
bool pose_step(pose_t *p, const pose_conf_t *c, int x, int y, int z, int64_t t_ms);

/* ---- sens de Z : selon le montage de la puce, Z est positif ou négatif écran
 * vers le haut. On l'apprend quand on touche l'écran (on le voit, donc il est
 * vers le haut) ; avant, seule l'inclinaison compte, pas le sens. */
#define FACE_KNOWN 3
int  face_learn(int votes, int z);            /* à chaque relevé écran touché ; rend les votes */
int  face_z(int votes, int z);                /* z > 0 écran vers le haut ; |z| tant qu'on ne sait pas */

/* ---- écran allumé : poignet baissé ou montre retournée. Rien tant que la
 * montre n'a pas été regardée (armement), pour ne pas gêner une lecture
 * allongé ou la montre tenue autrement. */
typedef enum { VIEW_NONE, VIEW_LOWERED, VIEW_FLIPPED } view_ev_t;
typedef struct { bool armed, up; int64_t seen, low, flip; } view_t;   /* instants : 0 = non */
void      view_reset(view_t *v);
view_ev_t view_step(view_t *v, int z, int64_t t_ms);

/* ---- activité du jour (capteur virtuel Bosch, événements début / fin) */
typedef enum { MACT_WALK, MACT_RUN, MACT_BIKE, MACT_CAR, MACT_N } mact_kind_t;
#define MACT_TICKS 64000                       /* horloge du capteur, par seconde */
typedef struct {
    int64_t  tot[MACT_N];                      /* tics */
    uint64_t t0[MACT_N];
    uint8_t  cur;                             /* bit k = activité k en cours */
} mact_t;
void     act_event(mact_t *a, uint16_t bits, uint64_t ts);
void     act_split(mact_t *a, uint64_t now);   /* compte les activités en cours jusqu'à now */
void     act_stop(mact_t *a);                  /* capteur coupé : plus rien en cours */
uint32_t act_seconds(const mact_t *a, mact_kind_t k);
