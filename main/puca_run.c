/* puca_run.c — voir puca_run.h */
#include "puca_run.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "board.h"
#include "i18n.h"
#include "ui_kit.h"
#include "puca_pack.h"
#include "src/misc/lv_area_private.h"   /* lv_area_intersect */

#define RW 205
#define RH 251
#define F   225.0f                       /* focale (pixels de l'image réduite) */
#define CX  102.5f
#define CY  66.0f                        /* horizon plat */
#define CAMH 2.05f
#define KC  0.0019f                      /* le monde s'arrondit : z baisse de KC·d² */
#define DP  4.1f                         /* distance du Púca à la caméra */
#define FAR 33.0f
#define LANE 1.05f
#define G    15.0f
#define NOBJ 40
#define NPART 26
#define PI  3.14159265f

enum { O_NONE, O_MENHIR, O_LOG, O_BUSH, O_SHROOM, O_WISP, O_GOLD, O_TREE, O_TUFT };
typedef struct { uint8_t type, var; float x, y, z; } obj_t;              /* y : le long du chemin (m) */
typedef struct { float x, y, z, vx, vy, vz, r, life; uint16_t col; } spark_t;

typedef struct {
    lv_obj_t *root, *dist, *bar, *wicon, *hint, *best;
    uint16_t *fb;
    uint16_t *sky, *lutg, *fog[4];
    uint8_t *noise;
    uint16_t hill[256];                  /* hauteur, 1/32 px */
    int hrow;                            /* première ligne de sol */
    float row_d[RH];
    run_cfg_t cfg;
    run_cb_t cb;
    actor_t a;
    obj_t o[NOBJ];
    spark_t p[NPART];
    float pos, next, side, sp, x, z, vz, up, t, over_t, bend, bend_to, head, shake, ghost, gauge, combo_t;
    int lane, wisps, golden, combo, shown, shells;
    bool over, told, past_best, wait;
    uint16_t fogc;
    lv_point_t t0;
    bool swiped;
    uint32_t press_ms;
} run_t;
static run_t *R;

static float rf(float a, float b) { return a + (b - a) * (float)(esp_random() & 0xFFFF) / 65535.0f; }
static int ri(int n) { return (int)(esp_random() % (uint32_t)n); }
static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static void *ps(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
static void *fast(size_t n)
{
    void *p = heap_caps_malloc(n, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    return p ? p : ps(n);
}
static inline uint16_t mix565(uint16_t a, uint16_t b, uint32_t t)
{
    uint32_t x = (a | (uint32_t)a << 16) & 0x07E0F81F, y = (b | (uint32_t)b << 16) & 0x07E0F81F;
    x = (x + ((y - x) * t >> 5)) & 0x07E0F81F;
    return (uint16_t)(x | x >> 16);
}
static uint16_t c565(float r, float g, float b)
{
    return (uint16_t)((int)clampf(r * 31 + .5f, 0, 31) << 11 | (int)clampf(g * 63 + .5f, 0, 63) << 5 | (int)clampf(b * 31 + .5f, 0, 31));
}
static uint32_t hash(uint32_t x)
{
    x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
    return x;
}

/* ------------------------------------------------------------------ paysage */
/* sol : 16 lumières de brume × 64 teintes (0–31 herbe, 32–55 chemin, 56–63 fleurs) */
static void make_ground(void)
{
    static const float GR[3][2][3] = {                         /* herbe : sombre, claire */
        { { .07f, .17f, .05f }, { .36f, .52f, .17f } },
        { { .04f, .13f, .07f }, { .20f, .42f, .20f } },
        { { .10f, .20f, .05f }, { .46f, .60f, .22f } } };
    static const float PA[3][3] = { { .52f, .42f, .28f }, { .34f, .27f, .20f }, { .66f, .57f, .40f } };
    static const float FL[3][3] = { { .74f, .40f, .86f }, { .35f, .95f, .85f }, { 1, .95f, .9f } };
    const int s = R->cfg.scene;
    float lum = R->cfg.night ? .34f : 1, tr = R->cfg.night ? .8f : 1, tb = R->cfg.night ? 1.5f : 1;
    float f[3] = { (R->fogc >> 11) / 31.0f, (R->fogc >> 5 & 63) / 63.0f, (R->fogc & 31) / 31.0f };
    for (int k = 0; k < 16; k++)
        for (int i = 0; i < 64; i++) {
            float c[3];
            for (int j = 0; j < 3; j++) {
                if (i < 32) c[j] = GR[s][0][j] + (GR[s][1][j] - GR[s][0][j]) * i / 31.0f;
                else if (i < 56) c[j] = PA[s][j] * (.62f + .5f * (i - 32) / 23.0f);
                else c[j] = FL[s][j];
                float g = i >= 56 && s == 1 && R->cfg.night ? .9f : lum;        /* mousse qui luit */
                c[j] *= g * (j == 0 ? tr : j == 2 ? tb : 1);
                c[j] += (f[j] - c[j]) * k / 15.0f;
            }
            R->lutg[k * 64 + i] = c565(c[0], c[1], c[2]);
        }
    /* bruit 64 × 64, raccordé : taches douces (4 bits du haut), brins (3 bits), fleurs (bit 0) */
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            float v = 0;
            for (int o = 0; o < 2; o++) {
                int c = 8 >> o, n = 64 / c, i = x / c, j = y / c;
                float p = (float)(x % c) / c, q = (float)(y % c) / c, k[4];
                p = p * p * (3 - 2 * p); q = q * q * (3 - 2 * q);
                for (int a = 0; a < 4; a++) k[a] = (hash((uint32_t)(((j + (a >> 1)) % n) * 64 + (i + (a & 1)) % n + o * 5000)) & 255) / 255.0f;
                v += (k[0] + (k[1] - k[0]) * p + (k[2] - k[0]) * q + (k[0] - k[1] - k[2] + k[3]) * p * q) * (o ? .35f : .65f);
            }
            uint32_t h = hash((uint32_t)(y * 64 + x) + 12345);
            R->noise[y * 64 + x] = (uint8_t)((int)clampf(v * 16, 0, 15) << 4 | (h & 7) << 1 | ((h >> 8 & 127) == 0));
        }
}

static void make_sky(void)
{
    static const uint8_t B[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
    uint32_t a = R->cfg.top, b = R->cfg.bot;
    for (int y = 0; y < RH; y++) {
        float t = clampf((float)y / (CY + 22), 0, 1);
        for (int x = 0; x < 4; x++) {
            int c[3];
            for (int i = 0; i < 3; i++) {
                int p = a >> (16 - 8 * i) & 255, q = b >> (16 - 8 * i) & 255;
                c[i] = (int)(p + (q - p) * t);
            }
            int th = B[y & 3][x];
            c[0] = (c[0] + (th >> 1)) >> 3; c[1] = (c[1] + (th >> 2)) >> 2; c[2] = (c[2] + (th >> 1)) >> 3;
            R->sky[y * 4 + x] = (uint16_t)((c[0] > 31 ? 31 : c[0]) << 11 | (c[1] > 63 ? 63 : c[1]) << 5 | (c[2] > 31 ? 31 : c[2]));
        }
    }
    float f[3] = { (b >> 16 & 255) / 255.0f, (b >> 8 & 255) / 255.0f, (b & 255) / 255.0f };
    if (R->cfg.scene == 1) { f[0] *= .62f; f[1] *= .86f; f[2] *= .74f; }       /* brume verte sous les arbres */
    R->fogc = c565(f[0] * .92f, f[1] * .95f, f[2] * .97f);
    for (int i = 0; i < 256; i++) {
        float u = i * 2 * PI / 256;
        R->hill[i] = (uint16_t)(32 * (13 + 7 * sinf(u * 2 + 1) + 4 * sinf(u * 5) + 1.6f * sinf(u * 13 + 2)));
    }
}

/* ligne d'écran → distance, sur un sol arrondi : y = F·(h/d + KC·d) */
static void make_rows(void)
{
    R->hrow = RH;
    for (int y = 0; y < RH; y++) {
        float a = y + .5f - CY, q = a * a - 4 * KC * F * F * CAMH;
        R->row_d[y] = a > 0 && q >= 0 ? (a - sqrtf(q)) / (2 * KC * F) : 0;
        if (R->row_d[y] > 0 && y < R->hrow) R->hrow = y;
    }
}

static float cam_x(void) { return R->x * .72f; }

static void bg(uint16_t *px, int x0, int y0, int w, int n, void *ctx)
{
    const int hrow = R->hrow;
    const int off = (int)(R->head * 40);
    const uint16_t hc = mix565(R->fogc, R->sky[0], 9);
    for (int j = 0; j < n; j++) {
        int y = LV_MAX(y0 + j - (int)R->up, 0);
        uint16_t *d = px + j * P3_TW;
        if (y < hrow) {
            const uint16_t *s = R->sky + y * 4;
            for (int x = 0; x < w; x++) {
                int h = (y - hrow) * 32 + R->hill[(x0 + x + off) & 255];       /* > 0 : dans la colline */
                uint16_t c = s[(x0 + x) & 3];
                if (h > -16) {
                    uint16_t l = mix565(hc, R->fogc, (uint32_t)clampf(h * .055f, 0, 32));
                    c = h >= 16 ? l : mix565(c, l, (uint32_t)(h + 16));           /* bord adouci */
                }
                d[x] = c;
            }
            if (R->cfg.night)
                for (int k = 0; k < 40; k++) {
                    uint32_t h = hash(777 + (uint32_t)k * 31);
                    int sx = (int)(h & 255) - (off & 255), sy = (int)(h >> 8) % (hrow - 24);
                    if (sx < 0) sx += 256;
                    if (sy == y && sx >= x0 && sx < x0 + w) d[sx - x0] = mix565(d[sx - x0], 0xFFFF, 10 + (h >> 24 & 15));
                }
            continue;
        }
        float dd = R->row_d[y], k = dd / F;
        float wx = (x0 + .5f - CX) * k + cam_x() - R->bend * dd * dd;
        float fg = clampf((dd - 7) / (FAR - 7), 0, 1) * 15;
        int fl = (int)(fg + ((y & 1) ? .25f : .75f));
        const uint16_t *lut = R->lutg + (fl > 15 ? 15 : fl) * 64;
        float along = R->pos + dd - DP;
        /* taches : 7 par mètre ; brins : 40 en largeur, 18 en longueur, effacés au loin */
        const uint8_t *n0 = R->noise + ((int32_t)(along * 7) & 63) * 64, *n1 = R->noise + ((int32_t)(along * 18) & 63) * 64;
        const int band = ((int32_t)floorf(along * .22f) & 1) * 2;
        const int amp = dd < 6 ? 4 : dd < 10 ? 3 : dd < 16 ? 2 : dd < 24 ? 1 : 0;
        const int mid = 4 * (4 - amp);
        int32_t u = (int32_t)(wx * 7 * 65536), du = (int32_t)(k * 7 * 65536);
        int32_t t = (int32_t)(wx * 40 * 65536), dt = (int32_t)(k * 40 * 65536);
        const int32_t edge = (int32_t)(LANE * 1.62f * 7 * 65536);
        for (int x = 0; x < w; x++, u += du, t += dt) {
            const int c0 = n0[u >> 16 & 63] >> 4, f0 = n1[t >> 16 & 63], g = (((f0 >> 1 & 7) * amp + mid) >> 2);
            const int ed = (((u < 0 ? -u : u) - edge) >> 13) + c0 * 2 - 16 + g;     /* 1/56 m, bord irrégulier */
            int c;
            if (ed < 0) {                                       /* terre : cailloux, bords et ornières plus sombres */
                c = 37 + (c0 >> 1) + g + band;
                if (ed > -10) c -= (ed + 10) >> 1;
                if (c < 32) c = 32;
                if (c > 55) c = 55;
            } else {
                c = 3 + c0 + g * 3 / 2 + band * 2;
                if (ed < 14) c -= (14 - ed) >> 1;
                if ((f0 & 1) && ed > 20 && dd < 15) c = 60;
                else c = c < 0 ? 0 : c > 31 ? 31 : c;
            }
            d[x] = lut[c];
        }
    }
}

/* ------------------------------------------------------------------ objets */
static void put(int type, int lane, float y, float z)
{
    for (int i = 0; i < NOBJ; i++)
        if (!R->o[i].type) {
            R->o[i] = (obj_t){ (uint8_t)type, (uint8_t)ri(256), lane * LANE, y, z };
            return;
        }
}

static void wisps(int lane, float y, int n, float gap, float arc)
{
    for (int i = 0; i < n; i++) put(O_WISP, lane, y + i * gap, .55f + arc * sinf(PI * (i + .5f) / n));
}

/* une « figure » ; laisse toujours un passage */
static void spawn(void)
{
    float y = R->next, d = R->pos;
    int l = ri(3) - 1, k = ri(100), l2 = l == 1 ? -1 : l + 1;
    float air = R->sp * .70f;                                   /* longueur d'un saut */
    if (d < 25) { wisps(l, y, 5, 1.3f, 0); R->next = y + 11; return; }
    if (k < 20) {                                               /* une pierre, des feux à côté */
        put(O_MENHIR, l, y, 0); wisps(l2, y - 2, 4, 1.3f, 0);
    } else if (k < 42) {                                        /* deux pierres : une seule voie */
        for (int i = -1; i <= 1; i++) if (i != l) put(d > 200 && ri(3) == 0 ? O_BUSH : O_MENHIR, i, y + rf(-.3f, .3f), 0);
        wisps(l, y - 1.5f, 3, 1.4f, 0);
    } else if (k < 62) {                                        /* tronc en travers : sauter */
        put(O_LOG, 0, y, 0); wisps(l, y - air / 2, 5, air / 4, 1.0f);
    } else if (k < 78) {                                        /* buissons bas et pierre */
        put(O_BUSH, l, y, 0); put(O_MENHIR, l2, y + 1, 0);
        wisps(l, y - air / 2, 4, air / 3, .9f);
        if (ri(100) < 9) put(O_GOLD, l, y, 1.55f);
    } else if (k < 88 && d > 120) {                             /* chicane */
        put(O_MENHIR, l, y, 0); put(O_MENHIR, 0, y + R->sp * .55f, 0);
        if (l) put(O_MENHIR, l, y + R->sp * 1.1f, 0);
        wisps(l ? -l : 1, y + R->sp * .3f, 4, 1.2f, 0);
        y += R->sp * 1.1f;
    } else {                                                    /* champignon : grand bond */
        put(O_SHROOM, l, y, 0); put(O_LOG, 0, y + R->sp * .62f, 0);
        wisps(l, y + 1.5f, 6, R->sp * 1.05f / 6, 2.1f);
        if (ri(100) < 22) put(O_GOLD, l, y + R->sp * .55f, 3.0f);
        y += R->sp * .7f;
    }
    float ease = clampf(1.35f - d / 1500, .80f, 1.35f);        /* de plus en plus serré */
    R->next = y + R->sp * ease + rf(0, 2);
}

static void spark(float x, float y, float z, float v, float r, float life, uint16_t col)
{
    for (int i = 0; i < NPART; i++)
        if (R->p[i].life <= 0) {
            R->p[i] = (spark_t){ x, y, z, rf(-v, v), rf(-v, v), rf(0, v), r, life, col };
            return;
        }
}

static void reset(void)
{
    memset(R->o, 0, sizeof R->o);
    memset(R->p, 0, sizeof R->p);
    R->pos = R->x = R->z = R->vz = R->up = R->t = R->bend = R->bend_to = R->head = R->shake = R->ghost = R->gauge = 0;
    R->over_t = R->combo_t = 0;
    R->next = 14; R->side = 0; R->sp = 6.5f;
    R->lane = R->wisps = R->golden = R->combo = 0;
    R->shown = -1;
    R->over = R->told = R->past_best = R->wait = R->swiped = false;
    actor_act(&R->a, ACT_RUN);
    R->a.white = 0; R->a.snap = true;
    lv_bar_set_value(R->bar, 0, LV_ANIM_OFF);
    lv_obj_remove_flag(R->dist, LV_OBJ_FLAG_HIDDEN); lv_obj_remove_flag(R->bar, LV_OBJ_FLAG_HIDDEN); lv_obj_remove_flag(R->wicon, LV_OBJ_FLAG_HIDDEN);
    if (R->cfg.hint) lv_obj_remove_flag(R->hint, LV_OBJ_FLAG_HIDDEN);
}

/* ------------------------------------------------------------------ gestes */
static void move(int d)
{
    if (R->over) return;
    int l = R->lane + d;
    if (l < -1 || l > 1) return;
    R->lane = l;
    R->cb.sfx(SFX_STEP);
}

static void jump(void)
{
    if (R->over || R->z > .06f) return;
    R->vz = 5.6f;
    actor_act(&R->a, ACT_JUMP);
    R->cb.sfx(SFX_JUMP);
}

static void touch_cb(lv_event_t *e)
{
    lv_indev_t *in = lv_indev_active();
    if (!R || !in) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    switch (lv_event_get_code(e)) {
    case LV_EVENT_PRESSED: R->t0 = p; R->swiped = false; R->press_ms = lv_tick_get(); break;
    case LV_EVENT_PRESSING: {                                   /* agit dès que le doigt a glissé */
        int dx = p.x - R->t0.x, dy = p.y - R->t0.y;
        if (LV_ABS(dx) < 30 && LV_ABS(dy) < 30) break;
        if (LV_ABS(dx) > LV_ABS(dy)) move(dx > 0 ? 1 : -1);
        else if (dy < 0) jump();
        else if (R->z > .1f) R->vz = -9;                        /* vers le bas : retombe vite */
        R->swiped = true;
        R->t0 = p;                                              /* un même geste peut en enchaîner plusieurs */
        break;
    }
    case LV_EVENT_RELEASED:
        if (!R->swiped && lv_tick_elaps(R->press_ms) < 350) { if (p.x < 130) move(-1); else if (p.x > BOARD_LCD_W - 130) move(1); else jump(); }
        break;
    default: break;
    }
}

/* ------------------------------------------------------------------ règles */
static void catch_wisp(obj_t *o)
{
    bool gold = o->type == O_GOLD;
    o->type = O_NONE;
    if (gold) { R->golden++; R->cb.sfx(SFX_CLOVER); R->cb.vibrate(); }
    else {
        R->combo = R->combo_t > 0 ? R->combo + 1 : 0;
        R->combo_t = .8f;
        R->wisps += R->ghost > 0 ? 2 : 1;
        R->cb.sfx((puca_sfx_t)(SFX_WISP0 + LV_MIN(R->combo, SFX_WISP_N - 1)));      /* la note monte avec la série */
        if (R->ghost <= 0) R->gauge += 1 / 36.0f;
    }
    for (int i = 0; i < (gold ? 10 : 3); i++) spark(o->x, o->y, o->z, 1.6f, gold ? .16f : .11f, .45f, gold ? 0xFE86 : 0x5F3F);
    if (R->gauge >= 1) {
        R->gauge = 1; R->ghost = 6;
        R->cb.sfx(SFX_GHOST); R->cb.vibrate();
        for (int i = 0; i < 14; i++) spark(R->x, R->pos, R->z + .7f, 3, .22f, .8f, 0x9EDF);
    }
}

static void crash(void)
{
    R->over = true; R->over_t = 0; R->shake = 1;
    actor_act(&R->a, ACT_FALL);
    R->cb.sfx(SFX_CRASH); R->cb.vibrate();
    lv_obj_add_flag(R->hint, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < 12; i++) spark(R->x, R->pos + .3f, .5f, 2.4f, .15f, .7f, 0xFFF0);
}

static void rules(float dt)
{
    const bool ghost = R->ghost > 0;
    for (int i = 0; i < NOBJ; i++) {
        obj_t *o = &R->o[i];
        if (!o->type) continue;
        float dy = o->y - R->pos;
        if (dy < -DP + .6f) { o->type = O_NONE; continue; }
        if (o->type >= O_TREE) continue;
        float dx = o->x - R->x;
        if (o->type == O_WISP || o->type == O_GOLD) {
            if (ghost && dy < 5) {                              /* le spectre les attire */
                o->x -= dx * clampf(dt * 9, 0, 1); o->z += (R->z + .6f - o->z) * clampf(dt * 9, 0, 1);
            }
            if (dy < .55f && dy > -.6f && fabsf(o->x - R->x) < .6f && fabsf(o->z - R->z - .6f) < .85f) catch_wisp(o);
            continue;
        }
        float reach = R->sp * dt * .5f + .38f;                  /* même à grande vitesse, rien n'est traversé */
        if (dy > reach || dy < -reach) continue;
        if (o->type == O_SHROOM) {
            if (fabsf(dx) < .6f && R->z < .5f && R->vz <= 0) {
                R->vz = 8.8f; actor_act(&R->a, ACT_JUMP); R->cb.sfx(SFX_BOUNCE);
                for (int k = 0; k < 6; k++) spark(o->x, o->y, .5f, 1.6f, .13f, .5f, 0xC59F);
            }
            continue;
        }
        bool hit = o->type == O_LOG ? R->z < .42f : fabsf(dx) < .62f && (o->type == O_MENHIR ? R->z < 1.4f : R->z < .42f);
        if (!hit) continue;
        if (ghost) {                                            /* il passe au travers : éclats */
            for (int k = 0; k < 6; k++) spark(o->x, o->y, .6f, 2.5f, .16f, .5f, 0x9EDF);
            o->type = O_NONE;
            R->cb.sfx(SFX_THROUGH);
            continue;
        }
#ifdef SIM_RUN_HIT
        SIM_RUN_HIT(o);
#endif
        crash();
        return;
    }
}

static void run_stop_ui(void)                                  /* place au bilan */
{
    R->told = true;
    lv_obj_t *const o[] = { R->dist, R->bar, R->wicon, R->best, R->hint };
    for (size_t i = 0; i < sizeof o / sizeof o[0]; i++) lv_obj_add_flag(o[i], LV_OBJ_FLAG_HIDDEN);
}

static void step(float dt)
{
    R->t += dt;
    if (R->over) {
        R->over_t += dt;
        R->sp *= 1 - clampf(dt * 5, 0, 1);
        R->shake *= 1 - clampf(dt * 6, 0, 1);
        if (R->over_t > .95f && !R->told) {
            run_stop_ui();
            R->cb.over((int)R->pos, R->wisps, R->golden);
        }
    } else {
        float top = 6.5f + 8.5f * (1 - expf(-R->pos / 520));     /* de 6,5 à 15 m/s */
        R->sp += (top * (R->ghost > 0 ? 1.25f : 1) - R->sp) * clampf(dt * 2, 0, 1);
    }
    R->pos += R->sp * dt;
    R->x += clampf(R->lane * LANE - R->x, -dt * 7.5f, dt * 7.5f);
    R->z += R->vz * dt; R->vz -= G * dt;
    if (R->z <= 0) {
        if (R->z < 0 && R->a.act == ACT_JUMP) { actor_act(&R->a, ACT_RUN); for (int i = 0; i < 3; i++) spark(R->x, R->pos, .1f, 1, .12f, .3f, 0x8C51); }
        R->z = R->vz = 0;
    }
    R->up += (clampf((R->z - .8f) * 30, 0, 62) - R->up) * clampf(dt * 9, 0, 1);      /* la vue suit les grands bonds */
    if (R->combo_t > 0) R->combo_t -= dt;
    if (R->ghost > 0) {
        R->ghost -= dt;
        R->gauge = clampf(R->ghost / 6, 0, 1);
        spark(R->x + rf(-.3f, .3f), R->pos - .5f, R->z + rf(.2f, 1), .5f, .20f, .4f, 0x7E5F);
    }
    /* le chemin serpente */
    if (fmodf(R->t, 5) < dt) R->bend_to = rf(-.0065f, .0065f);
    R->bend += (R->bend_to - R->bend) * clampf(dt * .7f, 0, 1);
    R->head += R->bend * R->sp * dt * 14;
    while (R->next < R->pos + FAR) spawn();
    /* bas-côtés : arbres, buissons, pierres ; ils laissent la place aux objets du chemin */
    while (R->side < R->pos + FAR) {
        int sd = ri(2) ? 1 : -1, n = 0;
        for (int i = 0; i < NOBJ; i++) n += R->o[i].type != 0;
        if (R->side > R->pos + 6 && n < NOBJ - 14) {
            int s = R->cfg.scene, t = s == 1 ? (ri(5) ? O_TREE : O_TUFT) : s == 2 ? O_TUFT : (ri(3) ? O_TUFT : O_TREE);
            put(t, 0, R->side, 0);
            for (int i = 0; i < NOBJ; i++) if (R->o[i].type == t && R->o[i].y == R->side) R->o[i].x = sd * rf(2.9f, 6.0f);
        }
        R->side += R->cfg.scene == 1 ? rf(1.6f, 3.2f) : rf(2.5f, 5);
    }
    if (!R->over) rules(dt);
    for (int i = 0; i < NPART; i++) {
        spark_t *p = &R->p[i];
        if (p->life <= 0) continue;
        p->life -= dt; p->x += p->vx * dt; p->y += p->vy * dt; p->z += p->vz * dt;
    }
}

/* ------------------------------------------------------------------ image */
static void place(float *x, float *y, float *z)                /* le long du chemin → monde de la caméra */
{
    float d = *y - R->pos + DP;
    *x += R->bend * d * d;
    *y = d;
    *z -= KC * d * d;
}

static void draw_obj(const obj_t *o)
{
    /* maillage et échelle (mètres du jeu par unité du modèle) */
    static const struct { const char *mesh; float s; } M[] = {
        [O_MENHIR] = { "menhir", 1.0f }, [O_LOG] = { "log", .62f }, [O_BUSH] = { "bush", .80f }, [O_SHROOM] = { "shroom", .72f },
        [O_GOLD] = { "clover", .50f }, [O_TREE] = { "tree", 1.35f }, [O_TUFT] = { "bush", .75f }, [O_WISP] = { "wisp", 1 },
    };
    float x = o->x, y = o->y, z = o->z, s = M[o->type].s, sx = 1, sy = 1, a = 0;
    if (y - R->pos > FAR - 1 || ((o->type == O_WISP || o->type == O_GOLD) && y - R->pos < -.9f)) return;
    place(&x, &y, &z);
    float v = o->var / 255.0f;
    if (o->type == O_WISP) {                                    /* petit feu : deux halos suffisent */
        z += .07f * sinf(R->t * 5 + o->y);
        p3_glow(x, y, z, .34f, R->ghost > 0 ? 0xCDFF : 0x1BB3);
        p3_glow(x, y, z, .13f, 0xEFFF);
        return;
    }
    switch (o->type) {
    case O_MENHIR: s *= .92f + .14f * v; sx = 1.2f; a = v * 6; break;
    case O_LOG:    a = PI / 2; sy = 2.3f; break;               /* toute la largeur du chemin */
    case O_BUSH:   a = v * 6; break;
    case O_TUFT:   s *= .7f + .8f * v; a = v * 6; break;
    case O_TREE:   s *= .9f + .5f * v; a = v * 6; break;
    case O_GOLD:   a = R->t * 3; p3_glow(x, y, z + .25f, .6f, 0xFC80); break;
    default: break;
    }
    const p3_mesh_t *m = pk_mesh(M[o->type].mesh);
    if (!m) return;
    p3_mat_t w;
    p3_trs(&w, x, y, z, 0, 0, a, s * sx, s * sy, s);
    int k = (int)(clampf((y - 9) / (FAR - 10), 0, 1) * 4);
    p3_inst_t in = { .mesh = m, .bone = &w, .rigid = true, .lut = k ? R->fog[LV_MIN(k, 4) - 1] : actor_props_lut() };
    if (o->type != O_SHROOM && o->type != O_GOLD) {             /* feuillage, mousse, grain de la pierre */
        in.shells = y < 9 ? 3 : y < 18 ? 2 : 1;
        in.fur = (o->type == O_MENHIR || o->type == O_LOG ? .10f : .17f) * s;
        in.coarse = o->type == O_MENHIR || o->type == O_LOG ? 1 : 2;
    }
    if (y < 14 && o->type != O_GOLD) p3_shadow(x, y, o->type == O_LOG ? 1.7f : .5f, .3f, .55f);
    p3_draw(&in);
}

static void render(void)
{
    float sh = R->shake * 7;
    p3_cam_t c = { cam_x(), 0, CAMH, 0, 0, 0, F, CX + sh * sinf(R->t * 70), CY + (float)(int)R->up + sh * sinf(R->t * 53), 1.1f };
    p3_begin(R->fb, RW, RH, &c, bg, NULL);
    /* du plus proche au plus lointain : ce qui est caché coûte moins */
    uint8_t id[NOBJ];
    int n = 0;
    for (int i = 0; i < NOBJ; i++) {
        if (!R->o[i].type) continue;
        int j = n++;
        for (; j > 0 && R->o[id[j - 1]].y > R->o[i].y; j--) id[j] = id[j - 1];
        id[j] = (uint8_t)i;
    }
    float x = R->x, y = R->pos, z = 0;
    place(&x, &y, &z);
    p3_shadow(x, y, .42f / (1 + R->z), .22f / (1 + R->z), .6f);
    R->a.x = x; R->a.y = y; R->a.z = z + R->z;
    actor_draw(&R->a, R->shells);
    for (int i = 0; i < n; i++) draw_obj(&R->o[id[i]]);
    if (R->ghost > 0) p3_glow(x, y - .3f, R->z + .6f, 1.1f + .1f * sinf(R->t * 9), 0x4A9F);
    for (int i = 0; i < NPART; i++) {
        const spark_t *p = &R->p[i];
        if (p->life <= 0) continue;
        float px = p->x, py = p->y, pz = p->z;
        place(&px, &py, &pz);
        p3_glow(px, py, pz, p->r * clampf(p->life * 3, 0, 1), p->col);
    }
    p3_end(0, 0, RW, RH);
    uint32_t us = p3_stats.us_geom + p3_stats.us_rast;
    if (us > 24000 && R->shells > 0) R->shells--;               /* trop lent : moins de poil */
    else if (us < 12000 && R->shells < 3) R->shells++;
}

/* agrandissement ×2 adouci, écrit directement dans la bande que LVGL remplit */
#define AVG(a, b) (uint16_t)(((a) & (b)) + ((((a) ^ (b)) & 0xF7DE) >> 1))
static void draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_draw_buf_t *db = layer->draw_buf;
    lv_area_t a;
    if (!R || !db || db->header.cf != LV_COLOR_FORMAT_RGB565 || !lv_area_intersect(&a, &layer->_clip_area, &layer->buf_area)) return;
    if (a.x1 < 0) a.x1 = 0;
    if (a.x2 >= BOARD_LCD_W) a.x2 = BOARD_LCD_W - 1;
    for (int32_t y = LV_MAX(a.y1, 0); y <= a.y2 && y < BOARD_LCD_H; y++) {
        uint16_t *d = (uint16_t *)(db->data + (size_t)(y - layer->buf_area.y1) * db->header.stride) - layer->buf_area.x1;
        int sy = (int)y >> 1;
        const uint16_t *s = R->fb + sy * RW, *q = (y & 1) && sy + 1 < RH ? s + RW : s;
        int x = a.x1;
        uint16_t c = AVG(s[x >> 1], q[x >> 1]);
        if (x & 1) { int i = LV_MIN((x >> 1) + 1, RW - 1); uint16_t n = AVG(s[i], q[i]); d[x++] = AVG(c, n); c = n; }
        for (; x < a.x2; x += 2) {
            int i = x >> 1, i1 = i + 1 < RW ? i + 1 : i;
            uint16_t n = AVG(s[i1], q[i1]);
            d[x] = c; d[x + 1] = AVG(c, n);
            c = n;
        }
        if (x == a.x2) d[x] = c;
    }
}

void run_tick(float dt)
{
    if (!R || R->told) return;
    dt = clampf(dt, .005f, .06f);
    step(dt);
    R->a.yaw = PI / 2 - clampf((R->lane * LANE - R->x) * .55f, -.6f, .6f);
    R->a.white = (uint8_t)(R->ghost > 1.2f ? 15 : R->ghost > 0 ? (int)(R->ghost * 12) % 2 * 12 : 0);   /* clignote avant la fin */
    actor_update(&R->a, dt, R->sp);
    render();
    if (R->t > 4.5f) lv_obj_add_flag(R->hint, LV_OBJ_FLAG_HIDDEN);
    int m = (int)R->pos;
    if (m != R->shown) {
        R->shown = m;
        lv_label_set_text_fmt(R->dist, "%d m", m);
        if (R->cfg.best >= 50 && !R->past_best && (uint32_t)m > R->cfg.best && !R->over) {
            R->past_best = true;
            lv_obj_remove_flag(R->best, LV_OBJ_FLAG_HIDDEN);
            R->cb.sfx(SFX_RIGHT);
            R->combo_t = 0;
        }
        if (R->past_best && (uint32_t)m > R->cfg.best + 25) lv_obj_add_flag(R->best, LV_OBJ_FLAG_HIDDEN);
    }
    lv_bar_set_value(R->bar, (int)(R->gauge * 100), LV_ANIM_OFF);
    lv_obj_set_style_bg_color(R->bar, lv_color_hex(R->ghost > 0 ? 0xFFFFFF : 0x6FE8FF), LV_PART_INDICATOR);
    lv_obj_invalidate(R->root);
}

/* ------------------------------------------------------------------ vue */
static lv_obj_t *shadowed(lv_obj_t *par, const lv_font_t *f, const char *txt)
{
    lv_obj_t *l = ui_label(par, f, lv_color_white(), txt);
    lv_obj_set_style_bg_color(l, lv_color_hex(0x0b0d14), 0);
    lv_obj_set_style_bg_opa(l, LV_OPA_50, 0);
    lv_obj_set_style_radius(l, 24, 0);
    lv_obj_set_style_pad_hor(l, 20, 0);
    lv_obj_set_style_pad_ver(l, 7, 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

bool run_open(lv_obj_t *parent, uint16_t *fb, const run_cfg_t *cfg, const run_cb_t *cb)
{
    run_close();
    R = heap_caps_calloc(1, sizeof *R, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!R) return false;
    R->fb = fb; R->cfg = *cfg; R->cb = *cb;
    if (R->cfg.scene < 0 || R->cfg.scene > 2) R->cfg.scene = 0;
    R->shells = 2;
    R->lutg = fast(16 * 64 * 2); R->noise = fast(4096); R->sky = fast(RH * 4 * 2);
    bool ok = R->lutg && R->noise && R->sky;
    for (int i = 0; i < 4; i++) ok = (R->fog[i] = ps(8192)) && ok;
    if (!ok || !actor_set(&R->a, (af_t)cfg->form, cfg->coat, cfg->acc)) { run_close(); return false; }
    R->a.scale = 1.28f / actor_height(&R->a);                   /* toutes les formes ont la même taille en course */
    make_sky();
    make_ground();
    make_rows();
    for (int i = 0; i < 4; i++) actor_fog_lut(R->fog[i], R->fogc, 5 + i * 8);

    R->root = lv_obj_create(parent);
    lv_obj_remove_style_all(R->root);
    lv_obj_set_size(R->root, BOARD_LCD_W, BOARD_LCD_H);
    lv_obj_add_flag(R->root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(R->root, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);     /* glisser = jouer */
    lv_obj_add_event_cb(R->root, draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(R->root, touch_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(R->root, touch_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(R->root, touch_cb, LV_EVENT_RELEASED, NULL);

    R->dist = shadowed(R->root, &font_title, "0 m");
    lv_obj_align(R->dist, LV_ALIGN_TOP_MID, 0, 30);
    lv_obj_t *w = R->wicon = lv_image_create(R->root);
    const lv_image_dsc_t *ic = pk_icon("wisp", 34);
    if (ic) lv_image_set_src(w, ic);
    lv_obj_align(w, LV_ALIGN_TOP_MID, -92, 88);
    R->bar = lv_bar_create(R->root);
    lv_obj_set_size(R->bar, 170, 14);
    lv_obj_align(R->bar, LV_ALIGN_TOP_MID, 14, 98);
    lv_obj_set_style_bg_color(R->bar, lv_color_hex(0x0b0d14), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(R->bar, LV_OPA_60, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(R->bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_remove_flag(R->bar, LV_OBJ_FLAG_CLICKABLE);
    R->best = shadowed(R->root, &font_text, _("Record battu !"));
    lv_obj_align(R->best, LV_ALIGN_TOP_MID, 0, 126);
    lv_obj_add_flag(R->best, LV_OBJ_FLAG_HIDDEN);
    R->hint = shadowed(R->root, &font_text, _("Glisse à gauche ou à droite\nVers le haut : saute"));
    lv_obj_align(R->hint, LV_ALIGN_TOP_MID, 0, 126);
    lv_obj_add_flag(R->hint, LV_OBJ_FLAG_HIDDEN);
    reset();
    return true;
}

void run_restart(uint32_t best)
{
    if (!R) return;
    R->cfg.best = best; R->cfg.hint = false;
    lv_obj_add_flag(R->best, LV_OBJ_FLAG_HIDDEN);
    reset();
}

void run_stop(void)
{
    if (!R || R->told) return;
    R->over = true;
    run_stop_ui();
    R->cb.over((int)R->pos, R->wisps, R->golden);
}

void run_close(void)
{
    if (!R) return;
    if (R->root) lv_obj_delete(R->root);
    heap_caps_free(R->lutg); heap_caps_free(R->noise); heap_caps_free(R->sky);
    for (int i = 0; i < 4; i++) heap_caps_free(R->fog[i]);
    heap_caps_free(R);
    R = NULL;
}
