/*
 * voice.h — lancement d'appli à la voix, par empreintes vocales personnelles.
 *
 * Pas de modèle de langue : on enregistre deux fois le nom de chaque appli
 * (apprentissage), puis une phrase entendue est comparée à ces exemples.
 * Marche donc en français (ou n'importe quelle langue), pour la voix de
 * celui qui a appris les noms.
 *
 *   capture  : micro PDM (I2S0) à 16 kHz, uniquement à la demande (bouton
 *              BOOT ou bouton de l'app) ; rien n'écoute au repos.
 *   détection: début et fin de la parole par l'énergie (bruit de fond
 *              estimé au départ), 3 s de parole au plus.
 *   empreinte: 13 coefficients cepstraux (MFCC) toutes les 10 ms, moyenne
 *              retirée (indépendant du volume et du micro).
 *   comparaison : alignement temporel dynamique (DTW) avec chaque exemple.
 *
 * Mémoire : tout en PSRAM (pile de la tâche, calcul, exemples) ; seuls les
 * tampons DMA de l'I2S (≈ 2 Ko) sont en RAM interne, le temps de l'écoute.
 * Exemples gardés dans /mc/voice.bin (FAT interne), chargés seulement
 * quand l'app Voix est ouverte.
 *
 * Toutes les fonctions sauf voice_state/voice_level s'appellent depuis la
 * tâche app.
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#define VOICE_DIM       13          /* coefficients par trame */
#define VOICE_PER_APP   3           /* exemples gardés par appli */
#define VOICE_TRAIN_N   2           /* exemples demandés à l'apprentissage */
#define VOICE_NAME_MAX  24

typedef enum {
    VOICE_IDLE,
    VOICE_STARTING,     /* micro en route */
    VOICE_WAITING,      /* on attend la parole */
    VOICE_HEARING,      /* parole en cours */
    VOICE_DONE,         /* résultat prêt (voice_take) */
    VOICE_FAILED,       /* voir voice_error() */
} voice_state_t;

typedef enum {
    VOICE_OK,
    VOICE_ERR_SILENCE,  /* rien entendu */
    VOICE_ERR_MIC,      /* micro indisponible */
    VOICE_ERR_MEM,
    VOICE_ERR_BUSY,     /* magnétophone en cours */
} voice_err_t;

/* une phrase : n trames de VOICE_DIM flottants (PSRAM) */
typedef struct {
    int    n;
    float *f;
} voice_utt_t;

esp_err_t     voice_listen(void);       /* démarre une écoute (VOICE_STARTING) */
void          voice_cancel(void);       /* non bloquant */
voice_state_t voice_state(void);
voice_err_t   voice_error(void);
uint8_t       voice_level(void);        /* 0..100, pour l'affichage */
bool          voice_busy(void);         /* micro pris par la voix */
/* VOICE_DONE : prend la phrase (à libérer par voice_utt_free) et repasse
 * à VOICE_IDLE */
bool          voice_take(voice_utt_t *out);
void          voice_utt_free(voice_utt_t *u);

/* ---- exemples appris (chargés en PSRAM) ---- */
bool voice_db_load(void);               /* idempotent ; false si FAT absente */
void voice_db_unload(void);
int  voice_db_count(const char *name);  /* exemples de cette appli */
int  voice_db_total(void);              /* applis avec au moins un exemple */
bool voice_db_add(const char *name, const voice_utt_t *u);   /* enregistre aussitôt */
bool voice_db_forget(const char *name);

/* reconnaissance : meilleure appli (NULL si aucun exemple) ; sure = assez
 * nette pour lancer sans demander */
typedef struct {
    const char *name;       /* pointe dans la base (valide jusqu'au prochain changement) */
    float       dist, dist2, thr;
    bool        sure;
    bool        maybe;      /* pas sûre mais plausible : proposer */
} voice_match_t;
void voice_match(const voice_utt_t *u, voice_match_t *out);
/* distance entre deux phrases (diagnostic de l'apprentissage) */
float voice_dist(const voice_utt_t *a, const voice_utt_t *b);

/* bouton BOOT (GPIO0) : appui = écouter ; réveille l'écran */
void voice_button_init(void);
void voice_button_rearm(void);          /* après traitement de l'appui */
