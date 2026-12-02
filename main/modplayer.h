/*
 * modplayer.h — lecteur de modules « tracker » (.mod, .xm, .s3m, .it) du
 * dossier MODS de la carte SD, sur le haut-parleur (libxmp-lite).
 *
 * Le module entier est chargé en PSRAM (la carte SD peut ensuite se mettre
 * au repos) puis mixé en mono 32 kHz par la tâche « mod » (pile en PSRAM).
 * La lecture continue écran éteint ; à la fin d'un module, on passe au
 * suivant selon le mode (dans l'ordre, en boucle, aléatoire).
 *
 * Tout se pilote depuis la tâche app ; l'état se lit par copie (mp_get),
 * avec ce qu'il faut pour les visuels : niveau par canal, lignes du motif
 * autour de la ligne jouée, dernier instrument frappé, échantillons récents.
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#define MP_DIR       "/sd/MODS"
#define MP_RATE      32000
#define MP_MAX_FILES 200
#define MP_VIS_CH    32          /* canaux suivis pour les visuels */
#define MP_PAT_CH    4           /* canaux de la vue motif */
#define MP_PAT_ROWS  9           /* lignes de la vue motif (la jouée au milieu) */
#define MP_SCOPE_N   512         /* échantillons récents (spectre) */

typedef enum { MP_FMT_MOD, MP_FMT_XM, MP_FMT_S3M, MP_FMT_IT } mp_fmt_t;

typedef struct {
    char    name[64];            /* nom dans MP_DIR */
    char    title[48];           /* titre interne (UTF-8), vide si aucun */
    uint8_t fmt;                 /* mp_fmt_t */
    uint32_t bytes;
} mp_file_t;

typedef enum { MP_STOPPED, MP_LOADING, MP_PLAYING, MP_PAUSED } mp_state_t;
typedef enum { MP_ORDER, MP_REPEAT_ONE, MP_SHUFFLE, MP_MODE_N } mp_mode_t;

typedef enum {
    MP_OK,
    MP_ERR_NO_SD,
    MP_ERR_READ,                 /* carte retirée ou fichier illisible */
    MP_ERR_TOO_BIG,              /* plus gros que la mémoire disponible */
    MP_ERR_FORMAT,               /* pas un module reconnu */
    MP_ERR_MEM,
    MP_ERR_AUDIO,                /* haut-parleur pris (radio…) */
} mp_err_t;

typedef struct {
    uint8_t note, ins;           /* note libxmp (0 = rien, 0x81.. = arrêt), instrument */
} mp_cell_t;

typedef struct {
    mp_state_t state;
    mp_err_t   err;              /* dernière erreur (remise à MP_OK au morceau suivant) */
    mp_mode_t  mode;
    int        idx;              /* fichier joué dans la liste, -1 = aucun */
    char       title[48];        /* titre du module, sinon nom du fichier */
    uint8_t    fmt;
    int        chn;              /* canaux du module */
    int        pos, len;         /* position dans l'ordre des motifs */
    int        row, rows;        /* ligne jouée, lignes du motif */
    int        bpm, speed;
    uint32_t   time_ms, total_ms;/* position, durée estimée */
    uint8_t    level[MP_VIS_CH]; /* niveau par canal 0..255 (décroît après la note) */
    mp_cell_t  pat[MP_PAT_ROWS][MP_PAT_CH];
    char       ins_name[32];     /* dernier instrument frappé (le plus fort) */
    uint32_t   ins_seq;          /* change à chaque nouvelle frappe affichée */
    uint32_t   seq;              /* change à chaque bloc mixé */
} mp_status_t;

/* Liste du dossier (tâche app, lit l'en-tête de chaque fichier) : triée par
 * nom ; renvoie le nombre de modules, -1 sans carte. Pendant une lecture, la
 * liste en cours est gardée telle quelle. */
int  mp_scan(void);
int  mp_count(void);
const mp_file_t *mp_file(int i);         /* NULL hors liste */

esp_err_t mp_play(int idx);              /* charge et joue le fichier idx */
void mp_toggle_pause(void);
void mp_next(void);
void mp_prev(void);                      /* début du morceau si > 3 s, sinon le précédent */
void mp_stop(void);                      /* arrête et libère tout */
void mp_set_mode(mp_mode_t m);
void mp_get(mp_status_t *out);
bool mp_active(void);
bool mp_alive(void);                     /* module chargé (lecture, pause ou chargement) */                    /* lecture ou chargement (pas en pause) */
/* copie les MP_SCOPE_N derniers échantillons mixés (avant le volume) */
void mp_scope(int16_t *out);
