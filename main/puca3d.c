/* puca3d.c — voir puca3d.h */
#include "puca3d.h"
#include <math.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_timer.h"
#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#endif

#define MAXV   9000                      /* sommets par image */
#define MAXI   48                        /* objets par image */
#define MAXT   9000                      /* triangles visibles par image */
#define MAXREF 26000                     /* références triangle → tuile */
#define TCOLS  2
#define TROWS  32
#define NT     (TCOLS * TROWS)
#define NGLOW  72
#define NSHAD  24

typedef struct { int16_t x, y; uint16_t z; uint8_t nx, ny; int16_t fx, fy; } tv_t;  /* 1/16 px ; f* : bout du poil */
typedef struct { uint16_t a, b, c; uint8_t inst, mat : 2, shell : 1, back : 1; } tri_t;   /* indices relatifs à l'objet */
typedef struct { p3_inst_t in; const p3_vtx_t *v; tv_t *t; } obj_t;
typedef struct { float x, y, r; uint16_t col, z; } glow_t;
typedef struct { float x, y, rx, ry, k; } shad_t;

static tv_t *s_tv;
static tri_t *s_tri;
static uint16_t *s_ref;
static uint32_t *s_bin0;                 /* début de chaque tuile dans s_ref */
static uint8_t *s_noise;                 /* 32×32×32 : hauteur du poil */
static uint8_t *s_mat;                   /* matcap 64×64 */
static uint16_t *s_tpx[2], *s_tz[2];     /* tuile de chaque cœur */
static obj_t *s_obj;
static glow_t *s_glow;
static shad_t *s_shad;
static int s_nv, s_nt, s_no, s_ng, s_ns;
static float s_lx, s_ly;                 /* reflet dans l'œil */

static uint16_t *F;
static int FW, FH;
static p3_cam_t C;
static float R[3][3];                    /* rotation monde → caméra */
static p3_bg_fn s_bg;
static void *s_bgctx;
static int B0x, B0y, B1x, B1y;
static int Z0x, Z0y, Z1x, Z1y;           /* zone calculée */
p3_stats_t p3_stats;

#define ZK 40000.0f                      /* profondeur : ZK · znear / distance (plus grand = plus près) */

/* ------------------------------------------------------------------ matrices */
void p3_ident(p3_mat_t *m) { memset(m, 0, sizeof *m); m->m[0][0] = m->m[1][1] = m->m[2][2] = 1; }

void p3_mul(p3_mat_t *o, const p3_mat_t *a, const p3_mat_t *b)
{
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 4; j++)
            o->m[i][j] = a->m[i][0] * b->m[0][j] + a->m[i][1] * b->m[1][j] + a->m[i][2] * b->m[2][j];
        o->m[i][3] += a->m[i][3];
    }
}

/* T · Rz · Ry · Rx · S */
void p3_trs(p3_mat_t *m, float x, float y, float z, float rx, float ry, float rz, float sx, float sy, float sz)
{
    float a = cosf(rx), b = sinf(rx), c = cosf(ry), d = sinf(ry), e = cosf(rz), f = sinf(rz);
    *m = (p3_mat_t){ {
        { e * c * sx, (e * d * b - f * a) * sy, (e * d * a + f * b) * sz, x },
        { f * c * sx, (f * d * b + e * a) * sy, (f * d * a - e * b) * sz, y },
        { -d * sx, c * b * sy, c * a * sz, z } } };
}

void p3_pose_reset(p3_pose_t *p)
{
    memset(p, 0, sizeof *p);
    for (int i = 0; i < P3_BONES; i++) p->s[i] = 1;
}

static const int8_t PAR[P3_BONES] = { -1, 0, 1, 2, 3, 3, 3, 0, 7, 1, 9, 1, 11, 0, 13, 0, 15, 3, 3, 3, 3 };

void p3_skin(p3_mat_t out[P3_BONES], const p3_mesh_t *m, const p3_pose_t *p, const p3_mat_t *world)
{
    p3_mat_t g[P3_BONES];                /* repère de chaque os */
    for (int i = 0; i < P3_BONES; i++) {
        const int16_t *j = m->joint[i];
        float jx = j[0] / 8192.0f, jy = j[1] / 8192.0f, jz = j[2] / 8192.0f;
        float px = 0, py = 0, pz = 0;
        if (PAR[i] >= 0) { const int16_t *q = m->joint[PAR[i]]; px = q[0] / 8192.0f; py = q[1] / 8192.0f; pz = q[2] / 8192.0f; }
        p3_mat_t l;
        p3_trs(&l, jx - px, jy - py, jz - pz + (i ? 0 : p->lift), p->r[i][0], p->r[i][1], p->r[i][2], p->s[i], p->s[i], p->s[i]);
        if (i == P3B_LIDL || i == P3B_LIDR) {                 /* la paupière tourne autour de l'axe de son œil */
            float a = m->meta[i == P3B_LIDL ? 4 : 6] * 0.0174533f;
            p3_mat_t b;
            p3_trs(&l, jx - px, jy - py, jz - pz, 0, p->r[i][1], a, 1, 1, 1);
            p3_trs(&b, 0, 0, 0, 0, 0, -a, 1, 1, 1);
            p3_mat_t c = l;
            p3_mul(&l, &c, &b);
        }
        p3_mul(&g[i], PAR[i] >= 0 ? &g[PAR[i]] : world, &l);
        out[i] = g[i];
        for (int k = 0; k < 3; k++)
            out[i].m[k][3] -= g[i].m[k][0] * jx + g[i].m[k][1] * jy + g[i].m[k][2] * jz;
    }
}

/* ------------------------------------------------------------------ mémoire */
static void *ps(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
static void *fast(size_t n)
{
    void *p = heap_caps_malloc(n, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    return p ? p : ps(n);
}

/* bruit du pelage : aléatoire étiré le long de X et vers le bas (mèches),
 * puis égalisé pour que chaque hauteur soit aussi fréquente */
static bool make_noise(void)
{
    uint8_t *a = ps(32768);
    s_noise = ps(32768);
    if (!a || !s_noise) { heap_caps_free(a); return false; }
    uint32_t r = 0x2545F491;
    for (int i = 0; i < 32768; i++) { r ^= r << 13; r ^= r >> 17; r ^= r << 5; a[i] = r >> 24; }
    static uint16_t hist[256];
    memset(hist, 0, sizeof hist);
    for (int z = 0; z < 32; z++)
        for (int y = 0; y < 32; y++)
            for (int x = 0; x < 32; x++) {
                int s = 0;
                for (int k = 0; k < 6; k++) s += a[((z - k * 2 / 3) & 31) << 10 | y << 5 | ((x + k) & 31)];
                s_noise[z << 10 | y << 5 | x] = (uint8_t)(s /= 6);
                hist[s]++;
            }
    uint32_t c = 0;
    uint8_t eq[256];
    for (int i = 0; i < 256; i++) { eq[i] = (uint8_t)(c * 255 / 32768); c += hist[i]; }
    for (int i = 0; i < 32768; i++) s_noise[i] = eq[s_noise[i]];
    heap_caps_free(a);
    return true;
}

bool p3_init(void)
{
    if (s_tv) return true;
    s_tv = ps(MAXV * sizeof(tv_t));
    s_tri = ps(MAXT * sizeof(tri_t));
    s_ref = ps(MAXREF * 2);
    s_bin0 = fast((NT + 1) * 4);
    s_mat = fast(4096);
    s_obj = ps(MAXI * sizeof(obj_t));
    s_glow = ps(NGLOW * sizeof(glow_t));
    s_shad = ps(NSHAD * sizeof(shad_t));
    for (int i = 0; i < 2; i++) { s_tpx[i] = fast(P3_TW * P3_TH * 2); s_tz[i] = fast(P3_TW * P3_TH * 2); }
    if (!s_tv || !s_tri || !s_ref || !s_bin0 || !s_mat || !s_obj || !s_glow || !s_shad ||
        !s_tpx[0] || !s_tz[0] || !s_tpx[1] || !s_tz[1] || !make_noise()) { p3_free(); return false; }
    p3_light(-0.4f, 0.75f, 0.5f, 0.6f);
    return true;
}

void p3_free(void)
{
    p3_worker(false);
    void **all[] = { (void **)&s_tv, (void **)&s_tri, (void **)&s_ref, (void **)&s_bin0, (void **)&s_noise, (void **)&s_mat,
                     (void **)&s_obj, (void **)&s_glow, (void **)&s_shad, (void **)&s_tpx[0], (void **)&s_tpx[1], (void **)&s_tz[0], (void **)&s_tz[1] };
    for (unsigned i = 0; i < sizeof all / sizeof all[0]; i++) { heap_caps_free(*all[i]); *all[i] = NULL; }
}

void p3_light(float lx, float ly, float lz, float rim)
{
    if (!s_mat) return;
    float l = sqrtf(lx * lx + ly * ly + lz * lz) + 1e-6f;
    lx /= l; ly /= l; lz /= l;
    s_lx = lx; s_ly = ly;
    for (int j = 0; j < 64; j++)
        for (int i = 0; i < 64; i++) {
            float x = (i + 0.5f) / 32 - 1, y = (j + 0.5f) / 32 - 1, z2 = 1 - x * x - y * y;
            float z = z2 > 0 ? sqrtf(z2) : 0;
            if (z2 < 0) { float k = 1 / sqrtf(x * x + y * y); x *= k; y *= k; }
            float d = x * lx + y * ly + z * lz;
            float half = d * 0.5f + 0.5f;                       /* diffus enveloppant : pelage */
            float v = 0.12f + 0.62f * half * half + 0.08f * (y * 0.5f + 0.5f);
            float fr = 1 - z;                                   /* contre-jour sur les bords, côté lumière */
            v += rim * 0.75f * fr * fr * fr * (0.35f + 0.65f * half);
            float hx = lx, hy = ly, hz = lz + 1, hl = sqrtf(hx * hx + hy * hy + hz * hz);
            float sp = (x * hx + y * hy + z * hz) / hl;         /* lustre */
            sp = sp > 0 ? sp * sp : 0; sp *= sp; sp *= sp; sp *= sp;
            v += 0.16f * sp;
            s_mat[j << 6 | i] = (uint8_t)(v < 0 ? 0 : v > 0.98f ? 250 : v * 255);
        }
}

/* ------------------------------------------------------------------ géométrie */
void p3_begin(uint16_t *fb, int fb_w, int fb_h, const p3_cam_t *cam, p3_bg_fn bg, void *ctx)
{
    F = fb; FW = fb_w; FH = fb_h; C = *cam; s_bg = bg; s_bgctx = ctx;
    s_nv = s_nt = s_no = s_ng = s_ns = 0;
    B0x = B0y = 32000; B1x = B1y = -32000;
    float cp = cosf(C.pitch), sp = sinf(C.pitch), cw = cosf(C.yaw), sw = sinf(C.yaw), cr = cosf(C.roll), sr = sinf(C.roll);
    /* axes de la caméra : droite, haut, vers l'avant */
    float rt[3] = { cw, -sw, 0 }, fw[3] = { sw * cp, cw * cp, -sp }, up[3] = { sw * sp, cw * sp, cp };
    for (int i = 0; i < 3; i++) {
        R[0][i] = rt[i] * cr + up[i] * sr;
        R[1][i] = up[i] * cr - rt[i] * sr;
        R[2][i] = fw[i];
    }
}

bool p3_project(float x, float y, float z, float *sx, float *sy, float *w)
{
    x -= C.ex; y -= C.ey; z -= C.ez;
    float d = R[2][0] * x + R[2][1] * y + R[2][2] * z;
    if (d < C.znear) return false;
    *sx = C.cx + C.f * (R[0][0] * x + R[0][1] * y + R[0][2] * z) / d;
    *sy = C.cy - C.f * (R[1][0] * x + R[1][1] * y + R[1][2] * z) / d;
    *w = d;
    return true;
}

static void grow(int x, int y, int m)
{
    if (x - m < B0x) B0x = x - m;
    if (y - m < B0y) B0y = y - m;
    if (x + m > B1x) B1x = x + m;
    if (y + m > B1y) B1y = y + m;
}

/* matrice monde → caméra composée avec celle de l'objet */
static void to_cam(p3_mat_t *o, const p3_mat_t *w)
{
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 4; j++) o->m[i][j] = R[i][0] * w->m[0][j] + R[i][1] * w->m[1][j] + R[i][2] * w->m[2][j];
        o->m[i][3] -= R[i][0] * C.ex + R[i][1] * C.ey + R[i][2] * C.ez;
    }
}

/* 0 de face … 15376 de profil */
static inline int edge2(const tv_t *t)
{
    int x = t->nx - 128, y = t->ny - 128;
    return x * x + y * y;
}

bool p3_draw(const p3_inst_t *in)
{
    const p3_mesh_t *m = in->mesh;
    if (!m || s_no >= MAXI || s_nv + m->nv > MAXV) return false;
    obj_t *o = &s_obj[s_no];
    o->in = *in;
    if (o->in.shells > P3_SHELLS) o->in.shells = P3_SHELLS;
    o->v = m->v;
    o->t = s_tv + s_nv;

    p3_mat_t cm[P3_BONES];
    int nb = in->rigid ? 1 : P3_BONES;
    for (int i = 0; i < nb; i++) to_cam(&cm[i], &in->bone[i]);
    const float k8 = 1 / 8192.0f, f = C.f;
    const float fl = in->shells ? in->fur : 0;
    /* rigide : la normale garde la même longueur, au facteur d'échelle près */
    float is = 1;
    if (in->rigid) {
        const p3_mat_t *q = &cm[0];
        is = 1 / sqrtf(q->m[0][0] * q->m[0][0] + q->m[1][0] * q->m[1][0] + q->m[2][0] * q->m[2][0] + 1e-9f);
    }
    int minx = 32000, miny = 32000, maxx = -32000, maxy = -32000;
    for (int i = 0; i < m->nv; i++) {
        const p3_vtx_t *v = &m->v[i];
        tv_t *t = &o->t[i];
        float px = v->p[0] * k8, py = v->p[1] * k8, pz = v->p[2] * k8;
        float nx = v->n[0] / 127.0f, ny = v->n[1] / 127.0f, nz = v->n[2] / 127.0f;
        const p3_mat_t *a = &cm[in->rigid ? 0 : v->b[0]];
        p3_mat_t bl;
        if (!in->rigid && v->w < 250 && v->b[1] != v->b[0]) {
            float w = v->w * (1 / 255.0f), u = 1 - w;
            const p3_mat_t *b = &cm[v->b[1]];
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 4; c++) bl.m[r][c] = a->m[r][c] * w + b->m[r][c] * u;
            a = &bl;
        }
        float x = a->m[0][0] * px + a->m[0][1] * py + a->m[0][2] * pz + a->m[0][3];
        float y = a->m[1][0] * px + a->m[1][1] * py + a->m[1][2] * pz + a->m[1][3];
        float z = a->m[2][0] * px + a->m[2][1] * py + a->m[2][2] * pz + a->m[2][3];
        if (z < C.znear) { t->z = 0; continue; }          /* derrière la caméra : triangle ignoré */
        float mx = (a->m[0][0] * nx + a->m[0][1] * ny + a->m[0][2] * nz) * is;
        float my = (a->m[1][0] * nx + a->m[1][1] * ny + a->m[1][2] * nz) * is;
        float iz = 1 / z, p = f * iz;
        float sx = C.cx + x * p, sy = C.cy - y * p;
        if (sx < -900 || sx > 1300 || sy < -900 || sy > 1400) { t->z = 0; continue; }
        t->x = (int16_t)(sx * 16); t->y = (int16_t)(sy * 16);
        float zz = ZK * C.znear * iz;
        t->z = (uint16_t)(zz < 1 ? 1 : zz);
        int ix = (int)(mx * 124 + 128), iy = (int)(my * 124 + 128);
        t->nx = (uint8_t)(ix < 3 ? 3 : ix > 252 ? 252 : ix);
        t->ny = (uint8_t)(iy < 3 ? 3 : iy > 252 ? 252 : iy);
        if (fl > 0 && v->fur) {                           /* bout du poil : normale, couché vers le bas */
            float L = fl * v->fur * (1 / 255.0f) * p * 16;
            t->fx = (int16_t)(mx * L);
            t->fy = (int16_t)(-(my - 0.45f) * L);
        } else t->fx = t->fy = 0;
        int X = (int)sx, Y = (int)sy;
        if (X < minx) minx = X;
        if (X > maxx) maxx = X;
        if (Y < miny) miny = Y;
        if (Y > maxy) maxy = Y;
    }
    if (maxx < 0 || minx >= FW || maxy < 0 || miny >= FH) return true;      /* hors de l'écran */
    int mg = fl > 0 ? 14 : 2;
    grow(minx, miny, mg);
    grow(maxx, maxy, mg);
    s_nv += m->nv;

    const uint16_t *ix = (const uint16_t *)(m->v + m->nv);
    for (int mat = 0; mat < 3; mat++) {
        int n = m->nt[mat];
        for (int i = 0; i < n; i++, ix += 3) {
            const tv_t *a = &o->t[ix[0]], *b = &o->t[ix[1]], *c = &o->t[ix[2]];
            if (!a->z || !b->z || !c->z) continue;
            /* faces arrière ; le poil de bord dépasse : on garde celles presque de profil */
            int32_t ar = (int32_t)(b->x - a->x) * (c->y - a->y) - (int32_t)(b->y - a->y) * (c->x - a->x);
            bool shell = !mat && fl > 0 && (a->fx | a->fy | b->fx | b->fy | c->fx | c->fy);
            if (ar >= 0 && !shell) continue;
            if (shell) {
                /* de face, la texture de la peau suffit */
                int e = edge2(a), e1 = edge2(b), e2 = edge2(c);
                if (e1 > e) e = e1;
                if (e2 > e) e = e2;
                int len = m->v[ix[0]].fur + m->v[ix[1]].fur + m->v[ix[2]].fur;
                shell = e > (len > 600 ? 3000 : 8600);
                if (ar >= 0) {                                 /* arrière : gardée si le poil dépasse */
                    int32_t a2 = (int32_t)(b->x + b->fx - a->x - a->fx) * (c->y + c->fy - a->y - a->fy) -
                                 (int32_t)(b->y + b->fy - a->y - a->fy) * (c->x + c->fx - a->x - a->fx);
                    if (a2 >= 0) continue;
                }
            }
            if (s_nt >= MAXT) break;
            s_tri[s_nt++] = (tri_t){ ix[0], ix[1], ix[2], (uint8_t)s_no, (uint8_t)mat, shell, ar >= 0 };
        }
        ix = (const uint16_t *)(m->v + m->nv) + 3 * (m->nt[0] + (mat ? m->nt[1] : 0));
    }
    s_no++;
    return true;
}

void p3_shadow(float wx, float wy, float rx, float ry, float k)
{
    float x, y, w, x2, y2, w2;
    if (s_ns >= NSHAD || !p3_project(wx, wy, 0, &x, &y, &w) || !p3_project(wx, wy + ry, 0, &x2, &y2, &w2)) return;
    shad_t *s = &s_shad[s_ns++];
    *s = (shad_t){ x, y, rx * C.f / w, fabsf(y2 - y) + 1, k };
    grow((int)(x - s->rx), (int)(y - s->ry), 1);
    grow((int)(x + s->rx), (int)(y + s->ry), 1);
}

static void glow_add(float x, float y, float r, uint16_t col, uint16_t z)
{
    if (s_ng >= NGLOW || r < 0.7f || x + r < 0 || y + r < 0 || x - r >= FW || y - r >= FH) return;
    s_glow[s_ng++] = (glow_t){ x, y, r, col, z };
    grow((int)x, (int)y, (int)r + 2);
}

void p3_glow(float wx, float wy, float wz, float r, uint16_t col)
{
    float x, y, w;
    if (!p3_project(wx, wy, wz, &x, &y, &w)) return;
    float z = ZK * C.znear / w;
    glow_add(x, y, r * C.f / w, col, (uint16_t)z);
}

void p3_glow2d(float x, float y, float r, uint16_t col) { glow_add(x, y, r, col, 65535); }

void p3_bounds(int *x0, int *y0, int *x1, int *y1) { *x0 = B0x; *y0 = B0y; *x1 = B1x; *y1 = B1y; }

/* ------------------------------------------------------------------ remplissage */
typedef struct { uint16_t *px, *z; int x0, y0, w, h; } tile_t;
static const uint8_t BAY[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };

static inline uint16_t mix565(uint16_t a, uint16_t b, uint32_t t /* 0..32 */)
{
    uint32_t x = (a | (uint32_t)a << 16) & 0x07E0F81F, y = (b | (uint32_t)b << 16) & 0x07E0F81F;
    x = (x + ((y - x) * t >> 5)) & 0x07E0F81F;
    return (uint16_t)(x | x >> 16);
}

/* attributs du triangle, deux par mot : z | nx,ny | rx,ry (ou u,v) | rz,teinte ;
 * valeur au centre du pixel (0, 0) de la tuile, pas en x et en y. Les champs
 * se suivent dans un entier : une retenue ne change que le bit le plus faible. */
typedef struct { uint32_t w0[4], wx[4], wy[4]; } grad_t;

static bool gradients(const tile_t *T, const obj_t *o, const tri_t *tr, grad_t *g)
{
    const tv_t *t[3] = { &o->t[tr->a], &o->t[tr->b], &o->t[tr->c] };
    const p3_vtx_t *v[3] = { &o->v[tr->a], &o->v[tr->b], &o->v[tr->c] };
    float x0 = t[0]->x * (1 / 16.0f) - T->x0 - 0.5f, y0 = t[0]->y * (1 / 16.0f) - T->y0 - 0.5f;
    float dx1 = (t[1]->x - t[0]->x) * (1 / 16.0f), dy1 = (t[1]->y - t[0]->y) * (1 / 16.0f);
    float dx2 = (t[2]->x - t[0]->x) * (1 / 16.0f), dy2 = (t[2]->y - t[0]->y) * (1 / 16.0f);
    float det = dx1 * dy2 - dx2 * dy1;
    if (det > -0.05f && det < 0.05f) return false;
    float id = 1 / det;
    float ax = dy2 * id, bx = -dy1 * id, ay = -dx2 * id, by = dx1 * id;
#define G(k, sc, a0, a1, a2) \
    float p##k = (float)(a0) * (sc), d1##k = (float)((a1) - (a0)) * (sc), d2##k = (float)((a2) - (a0)) * (sc); \
    float gx##k = d1##k * ax + d2##k * bx, gy##k = d1##k * ay + d2##k * by; \
    p##k -= gx##k * x0 + gy##k * y0
#define PUT(i, h, l) \
    g->w0[i] = ((uint32_t)(int32_t)p##h << 16) + (uint32_t)(int32_t)p##l; \
    g->wx[i] = ((uint32_t)(int32_t)gx##h << 16) + (uint32_t)(int32_t)gx##l; \
    g->wy[i] = ((uint32_t)(int32_t)gy##h << 16) + (uint32_t)(int32_t)gy##l
    G(0, 1024.0f, (int)t[0]->z, (int)t[1]->z, (int)t[2]->z);
    g->w0[0] = (uint32_t)(int32_t)p0; g->wx[0] = (uint32_t)(int32_t)gx0; g->wy[0] = (uint32_t)(int32_t)gy0;
    G(1, 256.0f, t[0]->nx, t[1]->nx, t[2]->nx);
    G(2, 256.0f, t[0]->ny, t[1]->ny, t[2]->ny);
    PUT(1, 1, 2);
    if (tr->mat == 2) {
        G(3, 256.0f, v[0]->uv[0], v[1]->uv[0], v[2]->uv[0]);
        G(4, 256.0f, v[0]->uv[1], v[1]->uv[1], v[2]->uv[1]);
        PUT(2, 3, 4);
    } else {
        if (tr->mat == 0) {
            G(3, 1.0f, v[0]->p[0], v[1]->p[0], v[2]->p[0]);
            G(4, 1.0f, v[0]->p[1], v[1]->p[1], v[2]->p[1]);
            PUT(2, 3, 4);
        }
        G(5, 1.0f, v[0]->p[2], v[1]->p[2], v[2]->p[2]);
        G(6, 256.0f, v[0]->tone, v[1]->tone, v[2]->tone);
        PUT(3, 5, 6);
    }
#undef G
#undef PUT
    return true;
}

/* teinte du poil : aux bords des triangles, l'interpolation peut déborder sur les sabots */
static inline uint32_t furtone(uint32_t q) { uint32_t t = q >> 10 & 63; return t > 39 ? 39 : t; }

/* couche : 0 = peau, 1..n = coquilles de poil */
static void raster(const tile_t *T, const obj_t *o, const tri_t *tr, const grad_t *g, int layer)
{
    const uint16_t id[3] = { tr->a, tr->b, tr->c };
    const int ns = o->in.shells;
    const int fk = layer ? layer * 256 / ns : 0;
    int X[3], Y[3];                                            /* 1/16 px dans la tuile */
    int ox = 0, oy = 0;
    for (int i = 0; i < 3; i++) {
        const tv_t *t = &o->t[id[i]];
        X[i] = t->x - T->x0 * 16; Y[i] = t->y - T->y0 * 16;
        if (layer) {
            int fx = t->fx * fk >> 8, fy = t->fy * fk >> 8;
            X[i] += fx; Y[i] += fy; ox += fx; oy += fy;
        }
    }
    int ymin = Y[0] < Y[1] ? Y[0] : Y[1], ymax = Y[0] > Y[1] ? Y[0] : Y[1];
    if (Y[2] < ymin) ymin = Y[2];
    if (Y[2] > ymax) ymax = Y[2];
    int y0 = (ymin + 7) >> 4, y1 = (ymax + 7) >> 4;            /* [y0, y1[ : lignes dont le centre est couvert */
    if (y0 < 0) y0 = 0;
    if (y1 > T->h) y1 = T->h;
    if (y0 >= y1) return;
    int xmin = X[0] < X[1] ? X[0] : X[1], xmax = X[0] > X[1] ? X[0] : X[1];
    if (X[2] < xmin) xmin = X[2];
    if (X[2] > xmax) xmax = X[2];
    if (xmax < 0 || xmin >= T->w * 16) return;
    if ((X[1] - X[0]) * (Y[2] - Y[0]) - (X[2] - X[0]) * (Y[1] - Y[0]) >= 0) return;      /* face arrière */

    /* arêtes en 16.16 : abscisse au centre de la ligne y0 ; une ou deux par côté */
    int32_t ex[2][2], es[2][2];
    int eh[2][2], el[2][2], cn[2] = { 0, 0 };
    for (int i = 0; i < 3; i++) {
        int j = i == 2 ? 0 : i + 1, dy = Y[j] - Y[i];
        if (!dy) continue;
        int sd = dy < 0;                                       /* 0 = gauche, 1 = droite */
        int a = ((sd ? Y[j] : Y[i]) + 7) >> 4, b = ((sd ? Y[i] : Y[j]) + 7) >> 4;
        if (b <= y0 || a >= y1 || a >= b) continue;
        float sl = (float)(X[j] - X[i]) / (float)dy;
        int k = cn[sd]++;
        if (k > 1) return;
        if (k && a < el[sd][0]) {                              /* celle du haut d'abord */
            ex[sd][1] = ex[sd][0]; es[sd][1] = es[sd][0]; eh[sd][1] = eh[sd][0]; el[sd][1] = el[sd][0];
            k = 0;
        }
        if (a < y0) a = y0;
        el[sd][k] = a; eh[sd][k] = b;
        es[sd][k] = (int32_t)(sl * 65536.0f);
        ex[sd][k] = (int32_t)((X[i] + (a * 16 + 8 - Y[i]) * sl) * 4096.0f) + 32767;       /* +½ : premier centre */
    }
    if (!cn[0] || !cn[1]) return;
    int il = 0, ir = 0;
    int32_t xl = ex[0][0], xr = ex[1][0], sl = es[0][0], sr = es[1][0];
    const int32_t wmax = T->w << 16;
    const uint16_t *lut = o->in.lut, *tx = o->in.tex;
    const uint8_t *mc = s_mat, *nz = s_noise;
    const int white = o->in.white;
    const bool fur = tr->mat == 0 && ns;
    const int s0 = 7 + o->in.coarse, s1 = 23 + o->in.coarse;   /* maille du bruit */
    const int thr = 20 + layer * 205 / (ns + 1);
    const int dark = layer ? 26 - layer * 44 / ns : 22;        /* pied du poil sombre, pointe claire */
    const uint32_t wx0 = g->wx[0], wx1 = g->wx[1], wx2 = g->wx[2], wx3 = g->wx[3];
    int lx = (int)(s_lx * 60 + 128), ly = (int)(s_ly * 60 + 128);
    ox = ox >= 0 ? (ox + 24) / 48 : -((24 - ox) / 48);         /* le motif suit le poil */
    oy = oy >= 0 ? (oy + 24) / 48 : -((24 - oy) / 48);
    for (int y = y0; y < y1; y++) {
        if (y >= eh[0][il] && il + 1 < cn[0]) { il = 1; xl = ex[0][1]; sl = es[0][1]; }
        if (y >= eh[1][ir] && ir + 1 < cn[1]) { ir = 1; xr = ex[1][1]; sr = es[1][1]; }
        int a = (xl > 0 ? xl : 0) >> 16, b = (xr < wmax ? xr : wmax) >> 16;
        xl += sl; xr += sr;
        if (a >= b) continue;
        uint32_t qx = (uint32_t)(a - ox), qy = (uint32_t)(y - oy);
        uint32_t z = g->w0[0] + g->wy[0] * qy + wx0 * qx, n = g->w0[1] + g->wy[1] * qy + wx1 * qx;
        uint16_t *d = T->px + y * P3_TW + a, *e = d + (b - a);
        uint16_t *zb = T->z + y * P3_TW + a;
        if (tr->mat == 2) {
            uint32_t p = g->w0[2] + g->wy[2] * qy + wx2 * qx;
            for (; d < e; d++, zb++, z += wx0, n += wx1, p += wx2) {
                uint32_t zz = z >> 10;
                if (zz < *zb) continue;
                *zb = (uint16_t)zz;
                uint16_t c = tx[(p >> 4 & 0xFC0) | (p >> 26 & 63)];
                int nx = n >> 24, ny = n >> 8 & 255;
                if (o->in.eye) {
                    /* reflet net du ciel, petit reflet opposé, ombre de la paupière */
                    int ax = nx - lx, ay = ny - ly, h = ax * ax + ay * ay;
                    int bx = nx - (256 - lx), bb = ny - (256 - ly);
                    if (h < 330) c = mix565(c, 0xFFFF, h < 200 ? 32 : (330 - h) >> 2);
                    else if (bx * bx + bb * bb < 160) c = mix565(c, 0xFFFF, 10);
                    else if (ny > 176) c = mix565(c, 0, (ny - 176) >> 2);
                } else {
                    int L = mc[(ny >> 2) << 6 | nx >> 2];
                    c = mix565(0x0004, c, (uint32_t)(L > 160 ? 32 : 6 + L * 26 / 160));
                    if (L > 160) c = mix565(c, 0xFFFF, (L - 160) >> 3);
                }
                *d = white ? mix565(c, 0xFFFF, white) : c;
            }
            continue;
        }
        uint32_t q = g->w0[3] + g->wy[3] * qy + wx3 * qx;
        if (!fur) {
            const uint8_t *by = BAY[(y + T->y0) & 3];
            for (; d < e; d++, zb++, z += wx0, n += wx1, q += wx3) {
                uint32_t zz = z >> 10;
                if (zz < *zb) continue;
                *zb = (uint16_t)zz;
                int L = mc[(n >> 10 & 63) << 6 | n >> 26] + (by[(d - T->px) & 3] >> 2);
                uint16_t c = lut[(q >> 10 & 63) << 6 | (L > 255 ? 63 : L >> 2)];
                *d = white ? mix565(c, 0xFFFF, white) : c;
            }
            continue;
        }
        uint32_t p = g->w0[2] + g->wy[2] * qy + wx2 * qx;
        if (!layer) {
            for (; d < e; d++, zb++, z += wx0, n += wx1, p += wx2, q += wx3) {
                uint32_t zz = z >> 10;
                if (zz < *zb) continue;
                *zb = (uint16_t)zz;
                int h = nz[(q >> s1 & 31) << 10 | (p >> s0 & 31) << 5 | (p >> s1 & 31)];
                int L = mc[(n >> 10 & 63) << 6 | n >> 26] - dark + (h >> 3);
                uint16_t c = lut[furtone(q) << 6 | (L < 0 ? 0 : L > 255 ? 63 : L >> 2)];
                *d = white ? mix565(c, 0xFFFF, white) : c;
            }
        } else {
            for (; d < e; d++, zb++, z += wx0, n += wx1, p += wx2, q += wx3) {
                uint32_t zz = (z >> 10) + 20;                 /* devant la peau, malgré les arrondis */
                if (zz < *zb) continue;
                int h = nz[(q >> s1 & 31) << 10 | (p >> s0 & 31) << 5 | (p >> s1 & 31)];
                if (h < thr) continue;
                *zb = (uint16_t)zz;
                int L = mc[(n >> 10 & 63) << 6 | n >> 26] - dark + (h >> 4);
                uint16_t c = lut[furtone(q) << 6 | (L < 0 ? 0 : L > 255 ? 63 : L >> 2)];
                c = mix565(*d, c, h < thr + 40 ? 10 : h < thr + 90 ? 18 : 25);   /* pointe translucide */
                *d = white ? mix565(c, 0xFFFF, white) : c;
            }
        }
    }
}

static void tile_shadow(const tile_t *T, const shad_t *s)
{
    int y0 = (int)(s->y - s->ry), y1 = (int)(s->y + s->ry) + 1;
    if (y0 < T->y0) y0 = T->y0;
    if (y1 > T->y0 + T->h) y1 = T->y0 + T->h;
    for (int y = y0; y < y1; y++) {
        float v = (y + 0.5f - s->y) / s->ry, u2 = 1 - v * v;
        if (u2 <= 0) continue;
        float hw = s->rx * sqrtf(u2);
        int x0 = (int)(s->x - hw), x1 = (int)(s->x + hw);
        if (x0 < T->x0) x0 = T->x0;
        if (x1 > T->x0 + T->w) x1 = T->x0 + T->w;
        uint16_t *d = T->px + (y - T->y0) * P3_TW - T->x0;
        float ir = 1 / s->rx;
        for (int x = x0; x < x1; x++) {
            float u = (x + 0.5f - s->x) * ir, r = u2 - u * u;
            if (r <= 0) continue;
            float k = r * (2 - r) * s->k * 32 + BAY[y & 3][x & 3] * (1 / 16.0f);
            d[x] = mix565(d[x], 0x0021, (uint32_t)k);
        }
    }
}

static void tile_glow(const tile_t *T, const glow_t *g)
{
    int x0 = (int)(g->x - g->r), x1 = (int)(g->x + g->r) + 1, y0 = (int)(g->y - g->r), y1 = (int)(g->y + g->r) + 1;
    if (x0 < T->x0) x0 = T->x0;
    if (y0 < T->y0) y0 = T->y0;
    if (x1 > T->x0 + T->w) x1 = T->x0 + T->w;
    if (y1 > T->y0 + T->h) y1 = T->y0 + T->h;
    float ir2 = 1 / (g->r * g->r);
    int cr = g->col >> 11, cg = g->col >> 5 & 63, cb = g->col & 31;
    for (int y = y0; y < y1; y++) {
        uint16_t *d = T->px + (y - T->y0) * P3_TW - T->x0;
        const uint16_t *z = T->z + (y - T->y0) * P3_TW - T->x0;
        float dy = y + 0.5f - g->y;
        for (int x = x0; x < x1; x++) {
            if (z[x] > g->z) continue;
            float dx = x + 0.5f - g->x, k = 1 - (dx * dx + dy * dy) * ir2;
            if (k <= 0) continue;
            int t = (int)(k * k * k * 256), b = BAY[y & 3][x & 3] << 4;
            int r = (d[x] >> 11) + ((cr * t + b) >> 8), gg = (d[x] >> 5 & 63) + ((cg * t + b) >> 8), bb = (d[x] & 31) + ((cb * t + b) >> 8);
            d[x] = (uint16_t)((r > 31 ? 31 : r) << 11 | (gg > 63 ? 63 : gg) << 5 | (bb > 31 ? 31 : bb));
        }
    }
}

static void do_tile(int k, int core)
{
    tile_t T = { s_tpx[core], s_tz[core], (k % TCOLS) * P3_TW, (k / TCOLS) * P3_TH, P3_TW, P3_TH };
    int x1 = T.x0 + T.w, y1 = T.y0 + T.h;
    if (x1 > FW) x1 = FW;
    if (y1 > FH) y1 = FH;
    T.w = x1 - T.x0; T.h = y1 - T.y0;
    if (T.x0 >= Z1x || x1 <= Z0x || T.y0 >= Z1y || y1 <= Z0y) return;
    s_bg(T.px, T.x0, T.y0, T.w, T.h, s_bgctx);
    memset(T.z, 0, P3_TW * T.h * 2);
    for (int i = 0; i < s_ns; i++) tile_shadow(&T, &s_shad[i]);
    const uint16_t *r0 = s_ref + s_bin0[k], *r1 = s_ref + s_bin0[k + 1];
    grad_t g;
    for (const uint16_t *r = r0; r < r1; r++) {
        const tri_t *t = &s_tri[*r];
        if (!t->back && gradients(&T, &s_obj[t->inst], t, &g)) raster(&T, &s_obj[t->inst], t, &g, 0);
    }
    /* pelage en volume : là où il se voit, sur les contours et les longues mèches */
    for (const uint16_t *r = r0; r < r1; r++) {
        const tri_t *t = &s_tri[*r];
        const obj_t *o = &s_obj[t->inst];
        if (!t->shell || !gradients(&T, o, t, &g)) continue;
        for (int l = 1; l <= o->in.shells; l++) raster(&T, o, t, &g, l);
    }
    for (int i = 0; i < s_ng; i++) tile_glow(&T, &s_glow[i]);
    /* recopie dans l'image */
    int a = T.x0 > Z0x ? T.x0 : Z0x, b = x1 < Z1x ? x1 : Z1x;
    for (int y = T.y0 > Z0y ? T.y0 : Z0y; y < y1 && y < Z1y; y++)
        memcpy(F + y * FW + a, T.px + (y - T.y0) * P3_TW + (a - T.x0), (size_t)(b - a) * 2);
}

/* ------------------------------------------------------------------ deux cœurs */
#ifdef ESP_PLATFORM
static int s_next;                       /* prochaine tuile (atomique) */
static TaskHandle_t s_task;
static SemaphoreHandle_t s_go, s_done;
static volatile bool s_quit;

static void run_tiles(int core)
{
    for (;;) {
        int k = __atomic_fetch_add(&s_next, 1, __ATOMIC_RELAXED);
        if (k >= NT) return;
        do_tile(k, core);
    }
}

static void worker(void *arg)
{
    for (;;) {
        xSemaphoreTake(s_go, portMAX_DELAY);
        if (s_quit) break;
        run_tiles(1);
        xSemaphoreGive(s_done);
    }
    xSemaphoreGive(s_done);
    vTaskDelete(NULL);
}

void p3_worker(bool on)
{
    if (on == (s_task != NULL)) return;
    if (on) {
        if (!s_go) s_go = xSemaphoreCreateBinary();
        if (!s_done) s_done = xSemaphoreCreateBinary();
        s_quit = false;
        if (!s_go || !s_done || xTaskCreatePinnedToCore(worker, "puca3d", 3584, NULL, 2, &s_task, 0) != pdPASS) s_task = NULL;
    } else {
        s_quit = true;
        xSemaphoreGive(s_go);
        xSemaphoreTake(s_done, portMAX_DELAY);
        s_task = NULL;
    }
}

static void run_all(void)
{
    __atomic_store_n(&s_next, 0, __ATOMIC_RELEASE);
    if (s_task) xSemaphoreGive(s_go);
    run_tiles(0);
    if (s_task) xSemaphoreTake(s_done, portMAX_DELAY);
}
#else
void p3_worker(bool on) { (void)on; }
static void run_all(void) { for (int k = 0; k < NT; k++) do_tile(k, 0); }
#endif

void p3_end(int x0, int y0, int x1, int y1)
{
    Z0x = x0 < 0 ? 0 : x0; Z0y = y0 < 0 ? 0 : y0;
    Z1x = x1 > FW ? FW : x1; Z1y = y1 > FH ? FH : y1;
    if (Z0x >= Z1x || Z0y >= Z1y) return;
    int64_t t0 = esp_timer_get_time();
    /* range les triangles par tuile, en deux passes (compte, puis remplit) */
    static uint16_t cnt[NT];
    uint32_t tot = 0;
    for (int pass = 0; pass < 2; pass++) {
        if (!pass) memset(cnt, 0, sizeof cnt);
        else {
            for (int k = 0; k < NT; k++) { s_bin0[k] = tot; tot += cnt[k]; cnt[k] = 0; }
            s_bin0[NT] = tot;
            if (tot > MAXREF) { for (int k = 0; k <= NT; k++) s_bin0[k] = 0; break; }   /* ne devrait pas arriver */
        }
        for (int i = 0; i < s_nt; i++) {
            const tri_t *t = &s_tri[i];
            const tv_t *v = s_obj[t->inst].t;
            int mnx = 32767, mny = 32767, mxx = -32768, mxy = -32768;
            const uint16_t id[3] = { t->a, t->b, t->c };
            for (int j = 0; j < 3; j++) {
                const tv_t *p = &v[id[j]];
                int xa = p->x, xb = p->x + p->fx, ya = p->y, yb = p->y + p->fy;
                if (xa > xb) { int s = xa; xa = xb; xb = s; }
                if (ya > yb) { int s = ya; ya = yb; yb = s; }
                if (xa < mnx) mnx = xa;
                if (xb > mxx) mxx = xb;
                if (ya < mny) mny = ya;
                if (yb > mxy) mxy = yb;
            }
            mnx >>= 4; mxx >>= 4; mny >>= 4; mxy >>= 4;
            if (mxx < Z0x || mnx >= Z1x || mxy < Z0y || mny >= Z1y) continue;
            int r0 = mny < 0 ? 0 : mny / P3_TH, r1 = mxy / P3_TH;
            if (r1 >= TROWS) r1 = TROWS - 1;
            int c0 = mnx >= P3_TW, c1 = mxx >= P3_TW;
            for (int r = r0; r <= r1; r++)
                for (int c = c0; c <= c1; c++) {
                    int k = r * TCOLS + c;
                    if (pass) s_ref[s_bin0[k] + cnt[k]] = (uint16_t)i;
                    cnt[k]++;
                }
        }
    }
    int64_t t1 = esp_timer_get_time();
    run_all();
    p3_stats.tris = (uint32_t)s_nt;
    p3_stats.us_geom = (uint32_t)(t1 - t0);
    p3_stats.us_rast = (uint32_t)(esp_timer_get_time() - t1);
}
