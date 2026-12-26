/*
 * puca_actor.h — le Púca animé : maillage selon la forme, pelages, poses
 * calculées (respiration, marche, galop, sommeil…), regard, accessoires.
 * Sert à l'écran principal et à la course.
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "puca3d.h"

typedef enum { AF_BABY, AF_TEEN, AF_HARE, AF_HORSE, AF_GOAT, AF_EGG, AF_COUNT } af_t;
typedef enum { ACT_IDLE, ACT_WALK, ACT_RUN, ACT_EAT, ACT_HAPPY, ACT_SLEEP, ACT_REFUSE, ACT_PET, ACT_JUMP, ACT_FALL } act_t;

/* éclairage de la scène : ambiance et lumière directe (0..1,5), contre-jour,
 * éclat propre des mèches lumineuses */
typedef struct { float amb[3], sun[3], rim[3], glow; } light3_t;

typedef struct {
    af_t form;
    const p3_mesh_t *mesh;
    uint8_t coat, acc;
    float x, y, z, yaw;                  /* monde ; yaw : 0 = vers la droite, −π/2 = vers nous */
    float phase;                         /* pas */
    float look_yaw, look_pitch;          /* regard voulu, par rapport au corps (rad) */
    bool  sick, sad;
    uint8_t white;                       /* 0..31 */
    float scale, spin, tilt;             /* tilt : penché sur le côté (œuf qui bascule) */
    act_t act;
    float act_t;                         /* temps dans l'action (s) */
    float blink, next_blink, t;
    p3_pose_t pose;
    p3_mat_t bone[P3_BONES];
    bool snap;                           /* pose appliquée d'un coup */
} actor_t;

bool  actor_set(actor_t *a, af_t form, int coat, int acc);    /* false : maillage absent */
void  actor_act(actor_t *a, act_t act);
void  actor_update(actor_t *a, float dt, float speed);        /* speed : unités/s (marche, course) */
void  actor_draw(actor_t *a, int shells);
float actor_height(const actor_t *a);
/* point du corps en monde : tête, bouche */
void  actor_head(const actor_t *a, float *x, float *y, float *z);
void  actor_mouth(const actor_t *a, float *x, float *y, float *z);

/* tables de couleurs (PSRAM ou RAM interne), refaites quand la lumière change */
bool  actor_palettes(int coat, const light3_t *l, int eye_kind);
const uint16_t *actor_props_lut(void);
uint32_t actor_coat_color(int coat);                          /* pastille de la garde-robe */
/* table d'objets fondue vers une couleur (brume), k 0..32 */
void  actor_fog_lut(uint16_t *dst, uint16_t fog, int k);
void  actor_free(void);
