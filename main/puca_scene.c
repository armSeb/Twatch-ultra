/* puca_scene.c — voir puca_scene.h */
#include "puca_scene.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "board.h"
#include "puca_pack.h"

#define W  BOARD_LCD_W
#define H  BOARD_LCD_H
#define PI 3.14159265f
#define NT 128                           /* texture de nuages, raccordée */
#define NSTAR 70

static uint16_t *s_day, *s_night, *s_out;
static uint8_t *s_mask, *s_cloud;
static int s_id = -1, s_row;

/* ------------------------------------------------------------------ lumière selon l'heure */
typedef struct {
    float top[3], bot[3];                /* ciel */
    float mix;                           /* 0 = photo de nuit, 1 = photo de jour */
    float tint[3];                       /* teinte du relief */
    light3_t l;                          /* créature et objets */
} key_t_;

#define RGB(c) { ((c) >> 16 & 255) / 255.0f, ((c) >> 8 & 255) / 255.0f, ((c) & 255) / 255.0f }
static const key_t_ K_NIGHT = { RGB(0x050920), RGB(0x223064), 0.0f, { 1.0f, 1.0f, 1.0f },
    { { .15f, .18f, .32f }, { .42f, .50f, .80f }, { .70f, .85f, 1.3f }, .75f } };
static const key_t_ K_DAWN = { RGB(0x47549C), RGB(0xFFBE9A), 0.72f, { 1.0f, .82f, .84f },
    { { .30f, .27f, .38f }, { 1.0f, .70f, .56f }, { 1.2f, .85f, .7f }, .25f } };
static const key_t_ K_DAY = { RGB(0x2A7BD0), RGB(0xC2E2F6), 1.0f, { 1.0f, 1.0f, 1.0f },
    { { .32f, .36f, .44f }, { 1.02f, .97f, .88f }, { .8f, .85f, 1.0f }, .12f } };
static const key_t_ K_DUSK = { RGB(0x3B3478), RGB(0xFF8A52), 0.66f, { 1.05f, .74f, .64f },
    { { .29f, .23f, .35f }, { 1.05f, .60f, .38f }, { 1.4f, .8f, .5f }, .3f } };

static key_t_ s_k;                       /* état courant */
static scene_time_t s_t;
static uint32_t s_top, s_bot;
static bool s_isnight;
static int s_ax, s_ay;                   /* astre */
static float s_cover, s_drift;           /* couverture nuageuse du jour */
static uint8_t s_lr[32], s_lg[64], s_lb[32];

static uint32_t hash(uint32_t x)
{
    x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
    return x;
}
static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static uint32_t hex(const float *c)
{
    uint32_t o = 0;
    for (int i = 0; i < 3; i++) o = o << 8 | (uint32_t)(clampf(c[i], 0, 1) * 255 + 0.5f);
    return o;
}
static inline uint16_t mix565(uint16_t a, uint16_t b, uint32_t t /* 0..32 */)
{
    uint32_t x = (a | (uint32_t)a << 16) & 0x07E0F81F, y = (b | (uint32_t)b << 16) & 0x07E0F81F;
    x = (x + ((y - x) * t >> 5)) & 0x07E0F81F;
    return (uint16_t)(x | x >> 16);
}

/* fondu entre deux clés : la structure n'est faite que de nombres à virgule */
static void key_mix(key_t_ *o, const key_t_ *a, const key_t_ *b, float t)
{
    const float *x = (const float *)a, *y = (const float *)b;
    float *z = (float *)o;
    for (size_t i = 0; i < sizeof *o / sizeof(float); i++) z[i] = x[i] + (y[i] - x[i]) * t;
}

bool scene_time(const scene_time_t *t, bool force)
{
    const struct { float h; const key_t_ *k; } S[8] = {
        { 0, &K_NIGHT }, { t->rise - 1.0f, &K_NIGHT }, { t->rise, &K_DAWN }, { t->rise + 1.4f, &K_DAY },
        { t->set - 1.2f, &K_DAY }, { t->set, &K_DUSK }, { t->set + 1.1f, &K_NIGHT }, { 24.01f, &K_NIGHT },
    };
    int i = 0;
    while (i < 6 && t->hour >= S[i + 1].h) i++;
    key_t_ k;
    float d = S[i + 1].h - S[i].h;
    key_mix(&k, S[i].k, S[i + 1].k, d > 0 ? clampf((t->hour - S[i].h) / d, 0, 1) : 0);
    if (t->dark) {                                            /* nuit noire : lune, étoiles, yeux */
        for (int j = 0; j < 3; j++) { k.top[j] *= .55f; k.bot[j] *= .45f; k.tint[j] *= .62f; k.l.amb[j] *= .6f; k.l.sun[j] *= .7f; }
    } else if (t->lamp) {                                     /* lanterne : lumière chaude */
        key_t_ w = k;
        const float c[3] = { 1.35f, 1.05f, .72f };
        for (int j = 0; j < 3; j++) { w.tint[j] = c[j]; w.l.amb[j] = .30f * c[j]; w.l.sun[j] = .62f * c[j]; }
        w.mix = k.mix > .22f ? k.mix : .22f;
        k = w;
    }
    float dif = 0;
    for (size_t j = 0; j < sizeof k / sizeof(float); j++) dif = fmaxf(dif, fabsf(((float *)&k)[j] - ((float *)&s_k)[j]));
    bool ch = force || dif > 0.02f || s_t.yday != t->yday;
    s_t = *t;
    s_isnight = t->hour < t->rise - .5f || t->hour > t->set + .5f;
    float u;
    if (!s_isnight) u = (t->hour - t->rise) / (t->set - t->rise);
    else {
        float n = t->rise + 24 - t->set, h = t->hour < t->rise ? t->hour + 24 : t->hour;
        u = (h - t->set) / n;
    }
    u = clampf(u, 0, 1);
    s_ax = 50 + (int)(310 * u);
    s_ay = 212 - (int)(140 * sinf(PI * u));
    if (!ch) return false;
    s_k = k;
    s_top = hex(k.top); s_bot = hex(k.bot);
    s_cover = 0.30f + 0.45f * (hash((uint32_t)t->yday * 977 + 5) & 255) / 255.0f;
    for (int j = 0; j < 64; j++) {
        if (j < 32) {
            s_lr[j] = (uint8_t)clampf(j * k.tint[0] + .4f, 0, 31);
            s_lb[j] = (uint8_t)clampf(j * k.tint[2] + .4f, 0, 31);
        }
        s_lg[j] = (uint8_t)clampf(j * k.tint[1] + .4f, 0, 63);
    }
    return true;
}

const uint16_t *scene_px(void) { return s_out; }
const light3_t *scene_light(void) { return &s_k.l; }
bool scene_night(void) { return s_isnight; }
void scene_sky(uint32_t *top, uint32_t *bot) { *top = s_top; *bot = s_bot; }
void scene_sun_dir(float *x, float *y) { *x = clampf((s_ax - W / 2) / 190.0f, -.85f, .85f); *y = clampf((300 - s_ay) / 260.0f, .3f, .9f); }

/* ------------------------------------------------------------------ chargement */
static void *ps(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }

/* bruit doux raccordé (quatre octaves) */
static void make_clouds(uint8_t *d)
{
    for (int y = 0; y < NT; y++)
        for (int x = 0; x < NT; x++) {
            int sum = 0;
            for (int o = 0; o < 4; o++) {
                int c = 32 >> o, n = NT / c, i = x / c, j = y / c;
                float u = (float)(x % c) / c, v = (float)(y % c) / c;
                u = u * u * (3 - 2 * u); v = v * v * (3 - 2 * v);
                #define N(a, b) (float)(hash((uint32_t)(((b) % n) * 131 + ((a) % n) + o * 7919)) & 255)
                float p = N(i, j) + (N(i + 1, j) - N(i, j)) * u, q = N(i, j + 1) + (N(i + 1, j + 1) - N(i, j + 1)) * u;
                #undef N
                sum += (int)(p + (q - p) * v) << (3 - o);
            }
            d[y * NT + x] = (uint8_t)(sum / 15);
        }
}

int scene_load(int id, int step)
{
    static const char *const NAME[] = { "lande", "foret", "falaise" };
    char b[16];
    if (id < 0 || id > 2) id = 0;
    const size_t n = (size_t)W * H;
    if (step == 0 && id == s_id) return 0;
    switch (step) {
    case 0:
        s_id = -1;
        if (!s_day) s_day = ps(n * 2);
        if (!s_night) s_night = ps(n * 2);
        if (!s_out) s_out = ps(n * 2);
        if (!s_mask) s_mask = ps(n);
        if (!s_cloud && (s_cloud = ps(NT * NT))) make_clouds(s_cloud);
        if (!s_day || !s_night || !s_out || !s_mask || !s_cloud) { scene_free(); return -1; }
        return 1;
    case 1:
        snprintf(b, sizeof b, "%s-j", NAME[id]);
        return pk_photo(b, s_day, W, H) ? 2 : -1;
    case 2:
        snprintf(b, sizeof b, "%s-n", NAME[id]);
        return pk_photo(b, s_night, W, H) ? 3 : -1;
    default:
        snprintf(b, sizeof b, "%s-m", NAME[id]);
        if (!pk_mask(b, s_mask, (int)n)) return -1;
        s_id = id;
        s_row = 0;
        return 0;
    }
}

void scene_free(void)
{
    heap_caps_free(s_day); heap_caps_free(s_night); heap_caps_free(s_out); heap_caps_free(s_mask); heap_caps_free(s_cloud);
    s_day = s_night = s_out = NULL;
    s_mask = s_cloud = NULL;
    s_id = -1;
}

/* ------------------------------------------------------------------ une ligne du décor */
static const uint8_t BAY[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };

static void row(int y)
{
    uint16_t *o = s_out + (size_t)y * W;
    const uint16_t *dy_ = s_day + (size_t)y * W, *ni = s_night + (size_t)y * W;
    const uint8_t *mk = s_mask + (size_t)y * W;
    const int k32 = (int)(s_k.mix * 32 + .5f);
    /* couleur du ciel de la ligne */
    float ty = clampf(y / 230.0f, 0, 1), c[3], cl[3];
    ty = ty * (.55f + .45f * ty);
    for (int i = 0; i < 3; i++) {
        c[i] = (s_k.top[i] + (s_k.bot[i] - s_k.top[i]) * ty) * 255;
        cl[i] = s_isnight ? s_k.bot[i] * 255 * .8f + 14 : clampf(s_k.bot[i] * 1.06f + .06f, 0, 1) * 255;
    }
    const int cr = (int)c[0], cg = (int)c[1], cb = (int)c[2];
    /* nuages : aplatis, un peu plus serrés vers l'horizon */
    const float st = .15f + .16f * y / 230;
    int32_t u = (int32_t)(((-205) * st + 64 + s_drift) * 65536), du = (int32_t)(st * 65536);
    int32_t v = (int32_t)((y * .30f + y * y * .0011f + 8) * 65536);
    const uint8_t *n0 = s_cloud + (v >> 16 & (NT - 1)) * NT, *n1 = s_cloud + (((v >> 16) + 1) & (NT - 1)) * NT;
    const int vf = v >> 8 & 255, thr = (int)(190 - s_cover * 90);
    const int op = s_isnight ? 90 : 215;
    /* astre */
    const int R = s_isnight ? 19 : 20, gr = s_isnight ? 90 : 130, dy = y - s_ay;
    const bool halo = dy > -gr && dy < gr;
    const float ph = cosf(2 * PI * s_t.moon);
    const bool wax = s_t.moon < .5f;
    for (int x = 0; x < W; x++, u += du) {
        const int a = mk[x];
        uint16_t land = 0;
        if (a) {
            land = k32 >= 32 ? dy_[x] : k32 <= 0 ? ni[x] : mix565(ni[x], dy_[x], (uint32_t)k32);
            land = (uint16_t)(s_lr[land >> 11] << 11 | s_lg[land >> 5 & 63] << 5 | s_lb[land & 31]);
            if (a == 255) { o[x] = land; continue; }
        }
        int r = cr, g = cg, b = cb, dx = x - s_ax;
        if (halo && dx > -gr && dx < gr) {
            int d2 = dx * dx + dy * dy;
            if (d2 < gr * gr) {
                float d = sqrtf((float)d2), h = 1 - d / gr;
                h *= h * (s_isnight ? .30f * (1 - ph) * .5f : .65f);
                float e = clampf(R + .5f - d, 0, 1);
                if (s_isnight) {                               /* phase : terminateur elliptique */
                    if (e > 0) {
                        float w = sqrtf(fmaxf(0, 1 - (float)(dy * dy) / (R * R))) * R;
                        float lit = clampf((wax ? dx - ph * w : -dx - ph * w) * .6f + .5f, 0, 1);
                        int cr2 = s_cloud[((dy + 40) & 127) * NT + ((dx + 40) & 127)];      /* mers */
                        float m = (.80f + cr2 / 900.0f) * lit;
                        r += (int)((255 * m - r) * e * lit); g += (int)((247 * m - g) * e * lit); b += (int)((222 * m - b) * e * lit);
                    }
                    r += (int)((200 - r) * h); g += (int)((212 - g) * h); b += (int)((255 - b) * h);
                } else {
                    if (e > h) h = e;
                    r += (int)((255 - r) * h); g += (int)((244 - g) * h); b += (int)((205 - b) * h * .9f);
                }
            }
        }
        int ui = u >> 16, uf = u >> 8 & 255;
        int p = n0[ui & (NT - 1)] * (256 - uf) + n0[(ui + 1) & (NT - 1)] * uf, q = n1[ui & (NT - 1)] * (256 - uf) + n1[(ui + 1) & (NT - 1)] * uf;
        int nn = ((p >> 8) * (256 - vf) + (q >> 8) * vf) >> 8;
        int t = (nn - thr) * 5;
        if (t > 0) {
            if (t > 255) t = 255;
            t = t * op >> 8;
            int sh = nn - thr > 40 ? (nn - thr - 40) / 2 : 0;    /* cœur du nuage plus gris */
            r += ((int)cl[0] - sh - r) * t >> 8; g += ((int)cl[1] - sh - g) * t >> 8; b += ((int)cl[2] - sh / 2 - b) * t >> 8;
        }
        int th = BAY[y & 3][x & 3];
        r = (r + (th >> 1)) >> 3; g = (g + (th >> 2)) >> 2; b = (b + (th >> 1)) >> 3;
        r = r < 0 ? 0 : r > 31 ? 31 : r;
        g = g < 0 ? 0 : g > 63 ? 63 : g;
        b = b < 0 ? 0 : b > 31 ? 31 : b;
        uint16_t s = (uint16_t)(r << 11 | g << 5 | b);
        o[x] = a ? mix565(s, land, (uint32_t)(a + 4) >> 3) : s;
    }
    if (s_k.mix < .5f)
        for (int k = 0; k < NSTAR; k++) {
            uint32_t h = hash(0xa11ce + (uint32_t)k * 2654435761u);
            if (6 + (int)((h >> 10) % 215) != y) continue;
            int x = 6 + (int)(h % (W - 12));
            if (mk[x]) continue;
            uint32_t br = (uint32_t)((8 + (h >> 20 & 23)) * (1 - 2 * s_k.mix));
            o[x] = mix565(o[x], (h >> 24 & 1) ? 0xFFFF : 0xFF99, br);
            if (!(h >> 28 & 3)) { o[x + 1] = mix565(o[x + 1], 0xFFFF, br / 2); o[x - 1] = mix565(o[x - 1], 0xFFFF, br / 3); }
        }
}

void scene_work(int n, int *y0, int *y1)
{
    *y0 = *y1 = 0;
    if (s_id < 0) return;
    if (s_row >= H) { s_row = 0; s_drift += .35f; if (s_drift >= NT) s_drift -= NT; }
    *y0 = s_row;
    for (; n > 0 && s_row < H; n--, s_row++) row(s_row);
    *y1 = s_row;
}
