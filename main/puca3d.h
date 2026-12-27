/*
 * puca3d.h — petit moteur 3D logiciel du Púca (sans LVGL, testable sur PC).
 *
 * Triangles avec tampon de profondeur, squelette à deux os par sommet,
 * éclairage par « matcap » (une table indexée par la normale vue de la
 * caméra), pelage en coquilles : la peau est redessinée plusieurs fois, de
 * plus en plus gonflée, en ne gardant que les pixels où un poil dépasse.
 *
 * L'image est calculée par tuiles de 206×16 pixels en RAM interne, réparties
 * entre les deux cœurs (p3_worker), puis recopiée dans l'image en PSRAM.
 *
 * Une image : p3_begin(), p3_shadow() / p3_draw() / p3_glow()…, p3_end().
 * Repère du monde : X vers la droite, Y vers le fond, Z vers le haut.
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

/* os (mêmes numéros que tools/puca3d/mesh.py) */
enum {
    P3B_ROOT, P3B_CHEST, P3B_NECK, P3B_HEAD, P3B_JAW, P3B_EARL, P3B_EARR, P3B_TAIL1, P3B_TAIL2,
    P3B_FLU, P3B_FLL, P3B_FRU, P3B_FRL, P3B_BLU, P3B_BLL, P3B_BRU, P3B_BRL,
    P3B_LIDL, P3B_LIDR, P3B_EYEL, P3B_EYER, P3_BONES
};

typedef struct {                         /* sommet : 16 octets */
    int16_t p[3];                        /* 1/8192 d'unité */
    int8_t  n[3];
    uint8_t tone;                        /* ligne de la table de couleurs, ×4 */
    uint8_t b[2], w;                     /* deux os, poids du premier */
    uint8_t fur;                         /* longueur du poil, 0..255 */
    uint8_t uv[2];
} p3_vtx_t;

typedef struct {                         /* maillage : entête du fichier .msh */
    char     magic[4];                   /* "PM3D" */
    uint16_t nv, nt[3], rsv[2];          /* triangles : poil, dur, texturé */
    int16_t  meta[8];                    /* hauteur, z du corps, z de la tête, type d'œil… */
    int16_t  joint[P3_BONES][3], pad;
    p3_vtx_t v[];                        /* puis les indices uint16_t */
} p3_mesh_t;

typedef struct { float m[3][4]; } p3_mat_t;

typedef struct {
    const p3_mesh_t *mesh;
    const p3_mat_t *bone;                /* une matrice par os, ou une seule (rigid) */
    bool rigid;
    const uint16_t *lut;                 /* 64 teintes × 64 niveaux de lumière, RGB565 */
    const uint16_t *tex;                 /* 64×64 : œil ou œuf ; NULL sinon */
    uint8_t shells;                      /* coquilles de poil (0..P3_SHELLS) */
    float   fur;                         /* longueur du poil (unités) */
    uint8_t coarse;                      /* mèches 2^n fois plus larges (feuillage) */
    bool    eye;                         /* texture d'œil : reflet, peu d'ombre */
    uint8_t white;                       /* 0..31 : fondu vers le blanc (métamorphose) */
} p3_inst_t;

typedef struct {
    float ex, ey, ez;                    /* position */
    float pitch;                         /* vers le bas (rad) */
    float yaw, roll;
    float f;                             /* focale en pixels */
    float cx, cy;                        /* centre optique à l'écran */
    float znear;
} p3_cam_t;

#define P3_SHELLS 6
#define P3_TW 206                        /* tuile */
#define P3_TH 16

/* remplit une tuile avec le fond (n lignes de w pixels, pas = P3_TW) */
typedef void (*p3_bg_fn)(uint16_t *px, int x, int y, int w, int n, void *ctx);

bool p3_init(void);                      /* tampons ; false : mémoire insuffisante */
void p3_free(void);
void p3_worker(bool on);                 /* seconde moitié du calcul sur l'autre cœur */
/* lumière : direction dans le repère de la caméra (x droite, y haut, z vers
 * nous), part de contre-jour 0..1 */
void p3_light(float lx, float ly, float lz, float rim);

void p3_begin(uint16_t *fb, int fb_w, int fb_h, const p3_cam_t *cam, p3_bg_fn bg, void *ctx);
bool p3_draw(const p3_inst_t *in);
void p3_shadow(float wx, float wy, float rx, float ry, float k);        /* ellipse au sol, k 0..1 */
void p3_glow(float wx, float wy, float wz, float r, uint16_t col);      /* halo additif */
void p3_glow2d(float x, float y, float r, uint16_t col);
/* calcule la zone [x0, x1[ × [y0, y1[ */
void p3_end(int x0, int y0, int x1, int y1);
/* boîte à l'écran de ce qui a été dessiné depuis p3_begin */
void p3_bounds(int *x0, int *y0, int *x1, int *y1);
bool p3_project(float x, float y, float z, float *sx, float *sy, float *w);

typedef struct { uint32_t tris, us_geom, us_rast, pixels; } p3_stats_t;
extern p3_stats_t p3_stats;

/* matrices */
void p3_ident(p3_mat_t *m);
void p3_mul(p3_mat_t *o, const p3_mat_t *a, const p3_mat_t *b);          /* o ≠ a, b */
void p3_trs(p3_mat_t *m, float x, float y, float z, float rx, float ry, float rz, float sx, float sy, float sz);
/* squelette : rotations (rad) x, y, z et échelle par os, dans le repère du
 * modèle au repos ; out[b] transforme un sommet au repos en monde */
typedef struct { float r[P3_BONES][3]; float s[P3_BONES]; float lift; } p3_pose_t;
void p3_pose_reset(p3_pose_t *p);
void p3_skin(p3_mat_t out[P3_BONES], const p3_mesh_t *m, const p3_pose_t *p, const p3_mat_t *world);
