/* puca_actor.c — voir puca_actor.h */
#include "puca_actor.h"
#include <math.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "puca_pack.h"

#define PI 3.14159265f
static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }

/* ------------------------------------------------------------------ couleurs */

/* pelages : ombre, corps, clair, pointe des mèches (lumineuse), corne, sabot, truffe */
typedef struct { uint32_t dark, body, light, tip, horn, iris; } coat_t;
static const coat_t COAT[] = {
    { 0x07060F, 0x2A2350, 0x7268B4, 0xA8D4FF, 0xD9C79E, 0xFFB020 },     /* Nuit */
    { 0x16181E, 0x767F92, 0xC3CCDA, 0xF2F8FF, 0x6B6770, 0x7FE0FF },     /* Brume */
    { 0x1A0703, 0xA8431A, 0xF0B070, 0xFFF0D8, 0x4A3A30, 0x9BE04A },     /* Renard */
    { 0x3A2A20, 0xCDB79A, 0xF6EBDA, 0xFFFFFF, 0x9A7F5E, 0x5AA0FF },     /* Lait */
    { 0x04120A, 0x2C6238, 0x8CC25A, 0xE8FF9A, 0xB48A52, 0xFFD84A },     /* Mousse */
    { 0x0A0420, 0x5A1F9A, 0x1FB8B0, 0xFF9AE8, 0xFFE0A0, 0xFF7AD0 },     /* Aurore */
};
#define NCOAT ((int)(sizeof COAT / sizeof COAT[0]))

static uint16_t *s_lut, *s_plut, *s_eye, *s_egg;

static inline uint16_t c565f(const float *c)
{
    int r = (int)(c[0] * 31 + 0.5f), g = (int)(c[1] * 63 + 0.5f), b = (int)(c[2] * 31 + 0.5f);
    r = r < 0 ? 0 : r > 31 ? 31 : r;
    g = g < 0 ? 0 : g > 63 ? 63 : g;
    b = b < 0 ? 0 : b > 31 ? 31 : b;
    return (uint16_t)(r << 11 | g << 5 | b);
}

static void rgbf(uint32_t c, float *o) { o[0] = (c >> 16 & 255) / 255.0f; o[1] = (c >> 8 & 255) / 255.0f; o[2] = (c & 255) / 255.0f; }

/* 64 niveaux de lumière pour une teinte ; e = part lumineuse par elle-même */
static void ramp(uint16_t *d, const float *alb, const light3_t *l, float e)
{
    for (int i = 0; i < 64; i++) {
        float v = i / 63.0f, s = v > 0.62f ? (v - 0.62f) * 1.15f : 0, o[3];
        for (int k = 0; k < 3; k++) {
            float lit = l->amb[k] + l->sun[k] * v * 1.9f;
            if (e > 0) lit += (1 - lit) * e * (lit < 1);
            o[k] = alb[k] * lit + s * l->rim[k];
        }
        d[i] = c565f(o);
    }
}

static void *fast(size_t n)
{
    void *p = heap_caps_malloc(n, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    return p ? p : heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}
static void *ps(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }

static void eye_texture(const coat_t *c, const light3_t *l, int kind)
{
    float iris[3];
    rgbf(c->iris, iris);
    float day = clampf(l->amb[1] + l->sun[1], 0.62f, 1.0f);       /* l'œil luit la nuit */
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            float u = (x + 0.5f) / 32 - 1, v = (y + 0.5f) / 32 - 1, r = sqrtf(u * u + v * v), a = atan2f(v, u), o[3];
            if (r < 0.82f) {
                float f = 0.84f + 0.16f * sinf(a * 29) * sinf(a * 11 + 2), k = r / 0.82f;
                float dn = 0.75f + 0.35f * clampf(v * 1.2f + 0.3f, 0, 1);       /* plus clair en bas */
                for (int i = 0; i < 3; i++) o[i] = iris[i] * f * dn * (k > 0.88f ? 0.32f : 1.08f - 0.25f * k) * day;
                float pr = kind == 1 ? fmaxf(fabsf(u) / 0.52f, fabsf(v) / 0.24f) : r / 0.43f;
                float q = clampf((1.06f - pr) * 9, 0, 1);
                for (int i = 0; i < 3; i++) o[i] = o[i] * (1 - q) + (i == 2 ? 0.05f : 0.015f) * q;
            } else { o[0] = 0.05f; o[1] = 0.04f; o[2] = 0.07f; }
            s_eye[y * 64 + x] = c565f(o);
        }
}

/* coquille crème mouchetée, spirales dorées */
static void egg_texture(const light3_t *l)
{
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            float o[3] = { 0.93f, 0.86f, 0.72f };
            float v = y / 64.0f, u = x / 64.0f;
            for (int k = 0; k < 12; k++) {
                uint32_t h = (uint32_t)(k + 3) * 2654435761u;
                float cx = (h & 255) / 256.0f, cy = 0.12f + (h >> 8 & 255) / 256.0f * 0.8f, rr = 0.035f + (h >> 16 & 15) / 400.0f;
                float dx = fabsf(u - cx);
                if (dx > 0.5f) dx = 1 - dx;
                float d = sqrtf(dx * dx * 4 + (v - cy) * (v - cy));
                if (d < rr) { float q = clampf((rr - d) * 60, 0, 1); o[0] += (0.36f - o[0]) * q; o[1] += (0.30f - o[1]) * q; o[2] += (0.62f - o[2]) * q; }
            }
            float s = sinf(v * 26 + sinf(u * 4 * PI) * 1.6f);
            if (s > 0.93f && v > 0.3f && v < 0.75f) { o[0] = 1.0f; o[1] = 0.74f; o[2] = 0.25f; }
            for (int i = 0; i < 3; i++) o[i] *= clampf(l->amb[i] + l->sun[i], 0.25f, 1.05f);
            s_egg[y * 64 + x] = c565f(o);
        }
}

bool actor_palettes(int coat, const light3_t *l, int eye_kind)
{
    if (!s_lut) s_lut = fast(8192);
    if (!s_plut) s_plut = ps(8192);
    if (!s_eye) s_eye = ps(8192);
    if (!s_egg) s_egg = ps(8192);
    if (!s_lut || !s_plut || !s_eye || !s_egg) return false;
    if (coat < 0 || coat >= NCOAT) coat = 0;
    const coat_t *c = &COAT[coat];
    static const uint8_t T[] = { 0, 3, 15, 29, 38 };
    float s[5][3], horn[3], k[3] = { 0.16f, 0.13f, 0.16f }, pink[3] = { 0.93f, 0.50f, 0.58f };
    rgbf(c->dark, s[1]); rgbf(c->body, s[2]); rgbf(c->light, s[3]); rgbf(c->tip, s[4]); rgbf(c->horn, horn);
    for (int i = 0; i < 3; i++) s[0][i] = s[1][i] * 0.4f;
    for (int t = 0; t < 64; t++) {
        float a[3], e = 0;
        if (t < 40) {
            int j = 0;
            while (j < 3 && T[j + 1] <= t) j++;
            float u = clampf((t - T[j]) / (float)(T[j + 1] - T[j]), 0, 1);
            for (int i = 0; i < 3; i++) a[i] = s[j][i] + (s[j + 1][i] - s[j][i]) * u;
            if (t > 27) e = l->glow * (t - 27) / 11.0f;
        } else if (t < 43) memcpy(a, k, sizeof a);
        else if (t < 49) for (int i = 0; i < 3; i++) a[i] = horn[i] * (0.72f + 0.06f * (t - 43));
        else memcpy(a, pink, sizeof a);
        ramp(s_lut + t * 64, a, l, e);
    }
    const uint8_t *pr = pk_props();
    if (!pr) return false;
    for (int t = 0; t < 64; t++) {
        float a[3] = { pr[t * 3] / 255.0f, pr[t * 3 + 1] / 255.0f, pr[t * 3 + 2] / 255.0f };
        ramp(s_plut + t * 64, a, l, t >= 49 && t <= 56 ? 0.8f : 0);
    }
    eye_texture(c, l, eye_kind);
    egg_texture(l);
    return true;
}

const uint16_t *actor_props_lut(void) { return s_plut; }
uint32_t actor_coat_color(int coat) { return coat >= 0 && coat < NCOAT ? COAT[coat].body : 0; }

void actor_fog_lut(uint16_t *d, uint16_t fog, int k)
{
    uint32_t f = (fog | (uint32_t)fog << 16) & 0x07E0F81F;
    for (int i = 0; i < 4096; i++) {
        uint32_t x = (s_plut[i] | (uint32_t)s_plut[i] << 16) & 0x07E0F81F;
        x = (x + ((f - x) * (uint32_t)k >> 5)) & 0x07E0F81F;
        d[i] = (uint16_t)(x | x >> 16);
    }
}

void actor_free(void)
{
    heap_caps_free(s_lut); heap_caps_free(s_plut); heap_caps_free(s_eye); heap_caps_free(s_egg);
    s_lut = s_plut = s_eye = s_egg = NULL;
}

/* ------------------------------------------------------------------ corps */
typedef struct {
    const char *mesh;
    float leg;                           /* longueur de patte : hauteur du corps couché */
    float stride;                        /* unités par cycle de marche */
    float neck[4], neck_r, neck_s;       /* x, z, inclinaison, épaisseur : collier, écharpe */
    float crown[3], crown_r;
    float mouth[2];                      /* x, z au repos */
    float eat;                           /* angle de l'encolure pour manger au sol */
} form_t;
static const form_t FORM[AF_COUNT] = {
    [AF_BABY]  = { "baby",  0.10f, 0.35f, { 0.06f, 0.36f, 0.10f }, 0.41f, 0.45f, { 0.03f, 0.95f, 0.05f }, 0.21f, { 0.46f, 0.50f }, 0.18f },
    [AF_TEEN]  = { "teen",  0.32f, 0.60f, { 0.20f, 0.75f, 0.30f }, 0.235f, 0.9f, { 0.27f, 1.25f, -0.05f }, 0.18f, { 0.66f, 0.90f }, 0.75f },
    [AF_HARE]  = { "hare",  0.24f, 0.90f, { 0.22f, 0.79f, 0.30f }, 0.205f, 0.9f, { 0.29f, 1.21f, 0.05f }, 0.15f, { 0.64f, 0.93f }, 0.80f },
    [AF_HORSE] = { "horse", 0.56f, 1.00f, { 0.38f, 1.14f, 0.55f }, 0.215f, 1.0f, { 0.50f, 1.62f, 0.15f }, 0.155f, { 0.98f, 1.24f }, 0.95f },
    [AF_GOAT]  = { "goat",  0.46f, 0.85f, { 0.30f, 0.97f, 0.50f }, 0.215f, 1.0f, { 0.42f, 1.37f, 0.10f }, 0.15f, { 0.78f, 1.06f }, 0.85f },
    [AF_EGG]   = { "egg",   0, 1, { 0 }, 0, 1, { 0 }, 0, { 0 }, 0 },
};

bool actor_set(actor_t *a, af_t form, int coat, int acc)
{
    const p3_mesh_t *m = pk_mesh(FORM[form].mesh);
    if (!m) return false;
    if (a->mesh != m) a->snap = true;
    a->mesh = m;
    a->form = form;
    a->coat = (uint8_t)coat;
    a->acc = (uint8_t)acc;
    if (a->scale == 0) a->scale = 1;
    return true;
}

void actor_act(actor_t *a, act_t act) { if (a->act != act) { a->act = act; a->act_t = 0; } }
float actor_height(const actor_t *a) { return a->mesh ? a->mesh->meta[0] / 1000.0f * a->scale * 1.1f : 1; }

static void body_point(const actor_t *a, int bone, float x, float z, float *o)
{
    const p3_mat_t *m = &a->bone[bone];
    for (int i = 0; i < 3; i++) o[i] = m->m[i][0] * x + m->m[i][2] * z + m->m[i][3];
}

void actor_head(const actor_t *a, float *x, float *y, float *z)
{
    float o[3];
    body_point(a, P3B_HEAD, FORM[a->form].crown[0], FORM[a->form].crown[1], o);
    *x = o[0]; *y = o[1]; *z = o[2];
}

void actor_mouth(const actor_t *a, float *x, float *y, float *z)
{
    float o[3];
    body_point(a, P3B_HEAD, FORM[a->form].mouth[0], FORM[a->form].mouth[1], o);
    *x = o[0]; *y = o[1]; *z = o[2];
}

/* pattes : balancement de la cuisse et pli du genou, phase 0..1 */
static void leg(p3_pose_t *p, int up, float ph, float amp, float fold, bool hind)
{
    float s = sinf(ph * 2 * PI), c = cosf(ph * 2 * PI);
    p->r[up][1] = -amp * s;                                     /* + = vers l'arrière */
    float lift = c > 0 ? c : 0;                                 /* repliée quand elle revient vers l'avant */
    p->r[up + 1][1] = (hind ? 1 : 1) * fold * lift;
    p->r[up][1] -= fold * lift * 0.35f;
}

void actor_update(actor_t *a, float dt, float speed)
{
    if (!a->mesh) return;
    const form_t *F = &FORM[a->form];
    a->t += dt;
    a->act_t += dt;
    float t = a->t, at = a->act_t;
    p3_pose_t g;                                                /* pose visée */
    p3_pose_reset(&g);
    float lid = -0.78f, ear = 0, rate = 12, bob = 0;
    const bool hare = a->form == AF_HARE, baby = a->form == AF_BABY;

    /* respiration, queue, oreilles qui bougent de temps en temps */
    float br = sinf(t * (a->act == ACT_SLEEP ? 1.4f : 2.3f));
    g.s[P3B_CHEST] = 1 + 0.012f * br;
    g.r[P3B_TAIL1][2] = 0.22f * sinf(t * 1.7f);
    g.r[P3B_TAIL2][2] = 0.30f * sinf(t * 1.7f - 0.8f);
    float tw = fmodf(t, 5.3f);
    if (tw < 0.35f) ear = 0.30f * sinf(tw * 36);
    float hy = clampf(a->look_yaw, -1.1f, 1.1f), hp = clampf(a->look_pitch, -0.6f, 0.6f);

    if (t > a->next_blink) { a->blink = t + 0.13f; a->next_blink = t + 1.6f + (esp_random() % 1000) * 0.0035f; }
    if (t < a->blink) lid = 1.3f;

    switch (a->act) {
    case ACT_WALK: case ACT_RUN: case ACT_JUMP: {
        bool run = a->act != ACT_WALK;
        float sp = speed / a->scale;
        a->phase += dt * (run ? 1.5f + sp * 0.12f : sp / F->stride);
        a->phase -= floorf(a->phase);
        float ph = a->phase;
        rate = run ? 26 : 18;
        if (a->act == ACT_JUMP) {                                /* pattes tendues dans le saut */
            g.r[P3B_FLU][1] = g.r[P3B_FRU][1] = -0.95f; g.r[P3B_FLL][1] = g.r[P3B_FRL][1] = 0.75f;
            g.r[P3B_BLU][1] = g.r[P3B_BRU][1] = 0.80f;
            g.r[P3B_NECK][1] = -0.12f;
            ear = -0.25f;
        } else if (run || hare) {                                /* galop, ou bonds du lièvre */
            float amp = run ? 0.85f : 0.45f, fo = run ? 1.0f : 0.5f;
            leg(&g, P3B_FLU, ph, amp, fo, false); leg(&g, P3B_FRU, ph + 0.10f, amp, fo, false);
            leg(&g, P3B_BLU, ph + 0.45f, amp * (hare ? 0.8f : 1), hare ? 0 : fo, true); leg(&g, P3B_BRU, ph + 0.55f, amp * (hare ? 0.8f : 1), hare ? 0 : fo, true);
            float w = sinf((ph + 0.05f) * 2 * PI);
            g.r[P3B_ROOT][1] = 0.13f * w * (run ? 1 : 0.7f);
            g.r[P3B_NECK][1] = -0.16f * w; g.r[P3B_HEAD][1] = 0.10f * w;
            bob = (run ? 0.11f : 0.07f) * (0.5f + 0.5f * cosf((ph + 0.30f) * 2 * PI));
            g.r[P3B_TAIL1][1] = 0.55f + 0.2f * w; ear = -0.30f + 0.1f * w;
        } else {                                                 /* pas : diagonales */
            float amp = baby ? 0.6f : 0.42f, fo = baby ? 0.3f : 0.55f;
            leg(&g, P3B_FLU, ph, amp, fo, false); leg(&g, P3B_BRU, ph + 0.08f, amp, fo, true);
            leg(&g, P3B_FRU, ph + 0.5f, amp, fo, false); leg(&g, P3B_BLU, ph + 0.58f, amp, fo, true);
            bob = 0.018f * cosf(ph * 4 * PI);
            g.r[P3B_NECK][1] = 0.05f * sinf(ph * 4 * PI);
            if (baby) g.r[P3B_ROOT][0] = 0.10f * sinf(ph * 2 * PI);     /* il se dandine */
        }
        break;
    }
    case ACT_EAT: {
        float k = clampf(at * 2.2f, 0, 1) * clampf((2.35f - at) * 2.5f, 0, 1);
        g.r[P3B_NECK][1] = F->eat * k;
        g.r[P3B_HEAD][1] = (baby ? 0.10f : 0.42f) * k + (at > 0.7f && at < 1.9f ? 0.10f * sinf(at * 22) : 0);
        g.r[P3B_CHEST][1] = 0.12f * k;
        g.r[P3B_JAW][1] = at > 0.7f && at < 1.9f ? 0.15f + 0.15f * sinf(at * 22) : 0;
        if (at > 1.0f && at < 2.1f) lid = 0.25f;
        g.r[P3B_TAIL1][2] = 0.6f * sinf(t * 9);
        hy = hp = 0;
        break;
    }
    case ACT_HAPPY: {
        float u = fmodf(at, 0.52f) / 0.52f;
        bob = 4 * u * (1 - u) * 0.38f;
        g.r[P3B_FLU][1] = g.r[P3B_FRU][1] = -0.7f * sinf(u * PI); g.r[P3B_FLL][1] = g.r[P3B_FRL][1] = 0.8f * sinf(u * PI);
        g.r[P3B_BLU][1] = g.r[P3B_BRU][1] = 0.5f * sinf(u * PI);
        g.r[P3B_ROOT][1] = -0.18f * sinf(u * PI);
        g.r[P3B_TAIL1][2] = 0.7f * sinf(t * 14); ear = 0.25f * sinf(t * 20);
        lid = 0.15f; rate = 24;
        break;
    }
    case ACT_SLEEP: {
        float dn = F->leg * 0.82f;
        bob = -dn + 0.008f * br;
        g.r[P3B_FLU][1] = g.r[P3B_FRU][1] = -1.35f; g.r[P3B_FLL][1] = g.r[P3B_FRL][1] = hare ? 0.0f : 0.15f;
        if (!hare) { g.r[P3B_BLU][1] = g.r[P3B_BRU][1] = -1.25f; g.r[P3B_BLL][1] = g.r[P3B_BRL][1] = 0.3f; }
        g.r[P3B_NECK][1] = baby ? 0.12f : F->eat * 0.62f; g.r[P3B_NECK][2] = baby ? 0 : 0.55f;
        g.r[P3B_HEAD][1] = baby ? 0.05f : -0.25f;
        g.r[P3B_TAIL1][2] = 0.9f; g.r[P3B_TAIL2][2] = 0.7f;
        ear = -0.45f + (tw < 0.35f ? ear : 0);
        lid = 1.35f; hy = hp = 0; rate = 3;
        break;
    }
    case ACT_REFUSE:
        hy = 0.55f * sinf(at * 15) * clampf(1.2f - at, 0, 1); hp = 0; lid = -0.2f; ear = -0.4f; rate = 22;
        break;
    case ACT_PET:
        g.r[P3B_ROOT][0] = 0.07f * sinf(t * 5); g.r[P3B_HEAD][0] = 0.22f * sinf(t * 2.5f);
        g.r[P3B_NECK][1] = -0.12f; lid = 1.15f; ear = -0.2f + 0.08f * sinf(t * 9);
        g.r[P3B_TAIL1][2] = 0.6f * sinf(t * 7);
        hp = -0.15f;
        break;
    case ACT_FALL:
        g.r[P3B_ROOT][0] = 1.35f * clampf(at * 3, 0, 1); bob = -F->leg * 0.55f * clampf(at * 3, 0, 1) + 0.12f;
        g.r[P3B_FLU][1] = -0.6f; g.r[P3B_FRU][1] = -0.2f; g.r[P3B_BLU][1] = 0.5f; g.r[P3B_BRU][1] = 0.2f;
        lid = 0.4f; hy = hp = 0;
        break;
    default:
        /* debout : il change d'appui, penche la tête */
        g.r[P3B_ROOT][0] = 0.02f * sinf(t * 0.7f);
        g.r[P3B_HEAD][0] = 0.10f * sinf(t * 0.43f) * (fmodf(t, 11) < 5 ? 1 : 0.2f);
        g.r[P3B_NECK][1] += 0.03f * br;
        break;
    }
    if (a->sick || a->sad) {
        if (a->act == ACT_IDLE || a->act == ACT_WALK) {
            g.r[P3B_NECK][1] += a->sick ? 0.42f : 0.28f; g.r[P3B_HEAD][1] += 0.1f; ear -= 0.6f; g.r[P3B_TAIL1][1] = -0.3f;
            if (lid < 0) lid = a->sick ? 0.20f : -0.25f;
        }
    }
    g.r[P3B_NECK][2] += hy * 0.45f; g.r[P3B_HEAD][2] += hy * 0.55f;
    g.r[P3B_HEAD][1] -= hp * 0.8f;
    g.r[P3B_EYEL][2] = g.r[P3B_EYER][2] = clampf(hy * 0.35f, -0.35f, 0.35f);
    g.r[P3B_EYEL][1] = g.r[P3B_EYER][1] = -clampf(hp * 0.4f, -0.25f, 0.25f);
    g.r[P3B_EARL][1] = ear; g.r[P3B_EARR][1] = ear * 0.8f;
    g.r[P3B_EARL][0] = -0.15f * ear; g.r[P3B_EARR][0] = 0.15f * ear;
    g.r[P3B_ROOT][0] += a->tilt;
    g.lift = bob;
    /* fondu vers la pose visée ; paupières plus vives */
    float k = a->snap ? 1 : 1 - expf(-rate * dt);
    for (int i = 0; i < P3_BONES; i++) {
        for (int j = 0; j < 3; j++) a->pose.r[i][j] += (g.r[i][j] - a->pose.r[i][j]) * k;
        a->pose.s[i] += (g.s[i] - a->pose.s[i]) * k;
    }
    a->pose.lift += (g.lift - a->pose.lift) * k;
    float kl = a->snap ? 1 : 1 - expf(-30 * dt);
    float l0 = a->pose.r[P3B_LIDL][1] + (lid - a->pose.r[P3B_LIDL][1]) * kl;
    a->pose.r[P3B_LIDL][1] = a->pose.r[P3B_LIDR][1] = l0;
    a->snap = false;

    p3_mat_t w;
    p3_trs(&w, a->x, a->y, a->z, 0, 0, a->yaw + a->spin, a->scale, a->scale, a->scale);
    p3_skin(a->bone, a->mesh, &a->pose, &w);
}

void actor_draw(actor_t *a, int shells)
{
    if (!a->mesh || !s_lut) return;
    const form_t *F = &FORM[a->form];
    if (a->form == AF_EGG) {
        p3_inst_t in = { .mesh = a->mesh, .bone = a->bone, .rigid = true, .lut = s_plut, .tex = s_egg, .white = a->white };
        p3_draw(&in);
        return;
    }
    p3_inst_t in = { .mesh = a->mesh, .bone = a->bone, .lut = s_lut, .tex = s_eye, .shells = (uint8_t)shells,
                     .fur = 0.085f * a->scale, .eye = true, .white = a->white };
    p3_draw(&in);
    if (!a->acc || a->white > 20) return;
    static const char *const ACC[] = { "", "scarf", "crown", "torc" };
    const p3_mesh_t *m = a->acc < 4 ? pk_mesh(ACC[a->acc]) : NULL;
    if (!m) return;
    p3_mat_t l, w;
    if (a->acc == 2) {
        p3_trs(&l, F->crown[0], 0, F->crown[1], 0, F->crown[2], 0, F->crown_r, F->crown_r, F->crown_r);
        p3_mul(&w, &a->bone[P3B_HEAD], &l);
    } else {
        p3_trs(&l, F->neck[0], 0, F->neck[1], 0, F->neck[2], 0, F->neck_r, F->neck_r, F->neck_r * (a->acc == 1 ? 1.5f * F->neck_s : F->neck_s));
        p3_mul(&w, &a->bone[P3B_NECK], &l);
    }
    p3_inst_t ac = { .mesh = m, .bone = &w, .rigid = true, .lut = s_plut };
    p3_draw(&ac);
}
