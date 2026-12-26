/*
 * puca_sfx.c — effets sonores du Púca, voir puca_sfx.h.
 *
 * Une tâche mélange jusqu'à six sons ADPCM lus directement en flash et les
 * écrit dans un flux à réserve courte (sound_stream_open_low). Elle passe
 * avant la tâche app : le calcul de la 3D ne retarde pas le son.
 */
#include "puca_sfx.h"
#include <string.h>
#include "puca_pack.h"
#include "sound.h"
#include "task_psram.h"
#include "esp_attr.h"

#define RATE   24000
#define CHUNK  96                          /* 4 ms, un tampon DMA */
#define VOICES 6
#define QLEN   8
#define FADE   192                         /* voix volée : 8 ms */

/* nom dans le pack, hauteur au hasard en ± ‰ (gestes répétés) */
static const struct { const char *name; int vary; } SND[SFX_WISP0 + 1] = {
    [SFX_TAP] = { "tap", 20 }, [SFX_HATCH] = { "hatch", 0 }, [SFX_EAT] = { "eat", 40 }, [SFX_TREAT] = { "treat", 0 },
    [SFX_HAPPY] = { "happy", 0 }, [SFX_REFUSE] = { "refuse", 0 }, [SFX_CLEAN] = { "clean", 20 }, [SFX_HEAL] = { "heal", 0 },
    [SFX_EVOLVE] = { "evolve", 0 }, [SFX_WIN] = { "win", 0 }, [SFX_LOSE] = { "lose", 0 }, [SFX_RIGHT] = { "right", 0 },
    [SFX_WRONG] = { "wrong", 0 }, [SFX_CLOVER] = { "clover", 0 }, [SFX_LIGHT] = { "light", 0 }, [SFX_LEVEL] = { "level", 0 },
    [SFX_TREASURE] = { "treasure", 0 }, [SFX_PURR] = { "purr", 50 }, [SFX_STEP] = { "step", 80 }, [SFX_JUMP] = { "jump", 40 },
    [SFX_BOUNCE] = { "bounce", 20 }, [SFX_CRASH] = { "crash", 0 }, [SFX_GHOST] = { "ghost", 0 }, [SFX_THROUGH] = { "through", 50 },
    [SFX_WISP0] = { "wisp", 0 },
};
/* feux follets : gamme pentatonique de ré, rapports de fréquence en Q16 */
static const uint32_t SCALE[SFX_WISP_N] = { 65536, 73562, 82570, 98193, 110218, 131072, 147123, 165140, 196386, 220436 };

static const int16_t STEP[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143,
    157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411,
    1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493,
    10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767,
};

typedef struct {
    const uint8_t *d;                      /* NULL : voix libre */
    uint32_t n, pos;                       /* échantillons : total, prochain à décoder */
    uint32_t frac, step;                   /* Q16 */
    int32_t cur, next;                     /* interpolation ; next = prédicteur ADPCM */
    int ix, fade;                          /* fade > 0 : en extinction */
    uint32_t age;
} voice_t;

typedef struct { uint8_t s; uint32_t step; } cmd_t;

EXT_RAM_BSS_ATTR static voice_t s_v[VOICES];
static uint32_t s_age, s_rnd = 0x1D872B41;
static cmd_t s_q[QLEN];
static int s_qn;                           /* sous s_mux, comme s_run */
static bool s_run;
static volatile bool s_hold;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

static void decode(voice_t *v)
{
    v->cur = v->next;
    if (v->pos >= v->n) { v->pos++; v->next = 0; return; }
    int c = v->d[v->pos >> 1] >> (v->pos & 1 ? 4 : 0) & 15, s = STEP[v->ix], e = s >> 3;
    v->pos++;
    if (c & 4) e += s;
    if (c & 2) e += s >> 1;
    if (c & 1) e += s >> 2;
    int32_t p = c & 8 ? v->next - e : v->next + e;
    v->next = p > 32767 ? 32767 : p < -32768 ? -32768 : p;
    int ix = v->ix + (c & 4 ? 2 * (c & 3) + 2 : -1);
    v->ix = ix < 0 ? 0 : ix > 88 ? 88 : ix;
}

static void voice_start(const cmd_t *c)
{
    uint32_t len;
    const uint8_t *d = pk_sound(SND[c->s].name, &len);
    if (!d || !len) return;
    voice_t *v = &s_v[0];
    for (int i = 0; i < VOICES; i++) {
        if (!s_v[i].d) { v = &s_v[i]; break; }
        if (s_v[i].age < v->age) v = &s_v[i];                   /* sinon la plus ancienne */
    }
    *v = (voice_t){ .d = d, .n = len * 2, .step = c->step, .age = ++s_age };
    /* la voix d'avant s'éteint en douceur dès qu'il n'en reste qu'une de libre */
    int used = 0;
    voice_t *old = NULL;
    for (int i = 0; i < VOICES; i++)
        if (s_v[i].d && !s_v[i].fade) { used++; if (!old || s_v[i].age < old->age) old = &s_v[i]; }
    if (used >= VOICES) old->fade = FADE;
}

/* ajoute toutes les voix ; renvoie le nombre de voix encore actives */
static int mix(int16_t *out, int n)
{
    int32_t acc[CHUNK] = { 0 };
    int live = 0;
    for (int i = 0; i < VOICES; i++) {
        voice_t *v = &s_v[i];
        for (int k = 0; v->d && k < n; k++) {
            int32_t x = v->cur + (int32_t)(((v->next - v->cur) * (int32_t)(v->frac >> 2)) >> 14);
            if (v->fade) {
                x = x * v->fade / FADE;
                if (!--v->fade) { v->d = NULL; break; }
            }
            acc[k] += x;
            v->frac += v->step;
            for (; v->frac >= 65536; v->frac -= 65536) decode(v);
            if (v->pos > v->n + 1) v->d = NULL;
        }
        live += v->d != NULL;
    }
    for (int k = 0; k < n; k++) out[k] = (int16_t)(acc[k] > 32767 ? 32767 : acc[k] < -32768 ? -32768 : acc[k]);
    return live;
}

static void sfx_task(void *arg)
{
    int16_t buf[CHUNK];
    bool again;
    do {
        bool open = sound_stream_open_low(RATE) == ESP_OK;
        memset(s_v, 0, sizeof s_v);
        for (int tail = 0; open && tail < 12;) {                /* 12 blocs de silence : vide le DMA */
            cmd_t c[QLEN];
            taskENTER_CRITICAL(&s_mux);
            int n = s_qn;
            memcpy(c, s_q, sizeof c);
            s_qn = 0;
            taskEXIT_CRITICAL(&s_mux);
            for (int i = 0; i < n; i++) voice_start(&c[i]);
            int live = mix(buf, CHUNK);
            sound_stream_write(live ? buf : NULL, CHUNK, 4096);
            if (sound_stream_wanted() || sound_muted()) break;             /* le prochain son rouvrira */
            else tail = live || s_hold ? 0 : tail + 1;
        }
        if (open) sound_stream_close();
        /* un son demandé pendant la fermeture : on rouvre ; haut-parleur pris : on l'oublie */
        taskENTER_CRITICAL(&s_mux);
        if (!open) s_qn = 0;
        again = s_qn > 0;
        if (!again) s_run = false;
        taskEXIT_CRITICAL(&s_mux);
    } while (again);
    task_psram_exit();
}

/* met un son en file (s < 0 : ouvre seulement) et lance la tâche au besoin */
static void post(int s, uint32_t step)
{
    taskENTER_CRITICAL(&s_mux);
    if (s >= 0 && s_qn < QLEN) s_q[s_qn++] = (cmd_t){ (uint8_t)s, step };
    bool go = !s_run;
    s_run = true;
    taskEXIT_CRITICAL(&s_mux);
    if (go && task_psram(sfx_task, "pucasfx", 3584, NULL, 6, NULL, 1) != pdPASS) {
        taskENTER_CRITICAL(&s_mux);
        s_run = false;
        s_qn = 0;
        taskEXIT_CRITICAL(&s_mux);
    }
}

void puca_sfx(puca_sfx_t s)
{
    if ((int)s < 0 || s >= SFX_COUNT || sound_muted()) return;
    if (s >= SFX_WISP0) { post(SFX_WISP0, SCALE[s - SFX_WISP0]); return; }
    s_rnd ^= s_rnd << 13; s_rnd ^= s_rnd >> 17; s_rnd ^= s_rnd << 5;
    int v = SND[s].vary;
    post(s, 65536 + (v ? ((int)(s_rnd % (uint32_t)(2 * v + 1)) - v) * 65536 / 1000 : 0));
}

void puca_sfx_session(bool on)
{
    s_hold = on && !sound_muted();
    if (s_hold) post(-1, 0);
}
