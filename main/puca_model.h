/*
 * puca_model.h — vie du Púca (sans LVGL, testable sur PC).
 *
 * Rien ne tourne en tâche de fond : l'état est recalculé d'un bloc à chaque
 * ouverture de l'app, par pas de 5 minutes depuis la dernière visite (au plus
 * 7 jours). Les jauges vont de 0 à 1000.
 *
 *   œuf ──(6 touchers)──► bébé ──24 h──► jeune ──72 h──► adulte
 *                                                          lièvre  : bien soigné et grand marcheur
 *                                                          cheval  : bien soigné
 *                                                          bouc    : soins négligés
 *
 * Il dort de 22 h à 7 h (heure locale). Laissé à l'abandon (affamé et
 * malheureux) 48 h d'affilée, il retourne au tertre des fées : nouvel œuf.
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <time.h>

enum { PS_EGG = 0, PS_BABY, PS_TEEN, PS_ADULT, PS_GONE };
enum { PF_NONE = 0, PF_HARE, PF_HORSE, PF_GOAT };

/* événements à mettre en scène (puca_t.events, effacés par la vue) */
#define PE_EVOLVED  0x01        /* changement de stade pendant l'absence */
#define PE_GONE     0x02
#define PE_POOP     0x04        /* nouvelle crotte */
#define PE_SICK     0x08        /* vient de tomber malade */
#define PE_CLOVER   0x10        /* trèfles gagnés en marchant */
#define PE_LEVEL    0x20        /* niveau gagné */
#define PE_GIFT     0x40        /* cadeau du jour (gift = nombre de trèfles) */
#define PE_FIND     0x80        /* il a déterré quelque chose */

/* garde-robe : prix en trèfles et niveau minimal dans puca_shop() */
enum { PUCA_COATS = 6, PUCA_ACCS = 4, PUCA_SCENES = 3, PUCA_TREASURES = 12, PUCA_QUESTS = 3 };
enum { PK_COAT, PK_ACC, PK_SCENE, PK_FORM, PK_COUNT };

/* quêtes du jour (trois tirées chaque matin) */
enum { PQ_WALK, PQ_RUN, PQ_RUN_ONE, PQ_WISPS, PQ_FEED, PQ_PET, PQ_GUESS, PQ_COUNT };

#define PUCA_MAX    1000
#define PUCA_POOPS  4
#define PUCA_HATCH_TAPS 6

typedef struct {
    uint8_t  ver;
    uint8_t  stage, form, prev_stage;
    uint8_t  poops, sick, light_off, egg_taps;
    uint8_t  digest, treats, sound, events;
    uint16_t hunger, mood, energy;      /* satiété, humeur, énergie */
    uint16_t clovers;                   /* trèfles (pas, jeux) : friandises */
    uint16_t games, wins;
    uint32_t born, last;                /* UTC : éclosion, dernière mise à jour */
    uint32_t hungry_s, dirty_s, neglect_s, digest_s, treat_t;
    uint32_t care_sum, care_n;
    uint32_t steps_day, steps_seen, steps_total;
    uint32_t rng;
    uint32_t bed;                       /* couché tôt (UTC), 0 sinon ; v2 */
    /* v3 : progression */
    uint16_t xp, level;                 /* expérience dans le niveau, niveau (≥ 1) */
    uint8_t  own[PK_COUNT];             /* débloqués : un bit par objet */
    uint8_t  use[PK_COUNT];             /* portés ; forme : PF_*, 0 = la sienne */
    uint16_t treasures;                 /* collection : un bit par trésor */
    uint16_t streak;                    /* jours d'affilée */
    uint8_t  gift, find;                /* cadeau à annoncer ; trouvaille à ramasser */
    uint8_t  q_type[PUCA_QUESTS], q_claim;
    uint16_t q_prog[PUCA_QUESTS];
    uint16_t pets, run_clovers;         /* aujourd'hui */
    uint32_t day, find_t;
    uint32_t best, run_total;           /* course : record, total (mètres) */
} puca_t;
#define PUCA_V1_SIZE 76                 /* état v1 (sans « bed ») : relu tel quel */
#define PUCA_V2_SIZE 80                 /* état v2 (sans la progression) */
#define PUCA_VER     3

typedef enum {
    PR_OK = 0,
    PR_ASLEEP,      /* il dort */
    PR_FULL,        /* pas faim */
    PR_NO_CLOVER,   /* pas de trèfle */
    PR_TIRED,       /* trop fatigué pour jouer */
    PR_SICK,        /* malade : pas de jeu */
    PR_NOTHING,     /* rien à faire */
    PR_LOCKED,      /* niveau insuffisant */
    PR_TOO_EARLY,   /* pas encore la nuit : trop tôt pour le coucher */
} puca_res_t;

void       puca_new(puca_t *p);                          /* œuf neuf */
/* avance l'état jusqu'à now ; tz = décalage local (min) ; steps = pas du jour
 * (0 si compteur coupé) ; day = numéro du jour local */
void       puca_update(puca_t *p, time_t now, int32_t tz_min, uint32_t steps, uint32_t day);
bool       puca_asleep(const puca_t *p, time_t now, int32_t tz_min);
uint32_t   puca_age_h(const puca_t *p, time_t now);
bool       puca_egg_tap(puca_t *p, time_t now);           /* true = éclosion */
puca_res_t puca_feed(puca_t *p, time_t now, int32_t tz_min);
puca_res_t puca_treat(puca_t *p, time_t now, int32_t tz_min);
puca_res_t puca_play_ok(const puca_t *p, time_t now, int32_t tz_min);
void       puca_play_done(puca_t *p, int wins, int rounds);
puca_res_t puca_clean(puca_t *p);
puca_res_t puca_heal(puca_t *p);
/* bouton lune : le soir (dès le coucher du soleil) il le met au lit, lumière
 * éteinte ; endormi, il éteint ou rallume — rallumer avant 22 h le réveille */
puca_res_t puca_bedtime(puca_t *p, time_t now, int32_t tz_min);
bool       puca_evening(time_t now, int32_t tz_min);   /* soleil couché (ou ≥ 20 h) */
void       puca_light(puca_t *p);
uint32_t   puca_rand(puca_t *p);
int        puca_care_pct(const puca_t *p);               /* moyenne des soins, % */
/* lever et coucher du soleil en heures locales (centre de la France,
 * 46,5° N 2,5° E) : yday = jour de l'année (0 = 1er janvier), tz en minutes
 * (heure d'été comprise) ; précision de quelques minutes */
void       puca_sun(int yday, int32_t tz_min, float *rise, float *set);

/* ------------------------------------------------------------------ progression */
typedef struct { uint8_t price, level; } puca_item_t;
void       puca_upgrade(puca_t *p);                      /* état v1 ou v2 relu : complète la v3 */
int        puca_form(const puca_t *p);                   /* forme affichée (PF_*), adulte */
uint32_t   puca_xp_need(int level);
void       puca_xp(puca_t *p, int n);
puca_item_t puca_shop(int kind, int i);
int        puca_shop_count(int kind);
bool       puca_owned(const puca_t *p, int kind, int i);
/* achète si besoin, puis porte ; PR_NO_CLOVER, PR_LOCKED (niveau) */
puca_res_t puca_wear(puca_t *p, int kind, int i);
void       puca_pet(puca_t *p);                          /* caresse */
/* quêtes */
int        puca_quest_goal(int type);
int        puca_quest_reward(int type);                  /* trèfles */
void       puca_quest(puca_t *p, int type, int n);       /* avance (PQ_RUN_ONE : maximum) */
bool       puca_quest_done(const puca_t *p, int i);
bool       puca_quest_claimed(const puca_t *p, int i);
bool       puca_quest_ready(const puca_t *p);            /* une récompense attend */
/* récompense i ; quand les trois sont prises, renvoie un trésor (0..), sinon -1 */
int        puca_quest_claim(puca_t *p, int i);
/* ramasse la trouvaille : trésor nouveau (0..) ou -1 (trèfles : *clovers) */
int        puca_find_open(puca_t *p, time_t now, int *clovers);
/* fin d'une course : mètres et feux follets ; renvoie les trèfles gagnés */
int        puca_run_done(puca_t *p, int meters, int wisps, int bonus, bool *record);
