/*
 * voice.c — voir voice.h.
 */
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "voice.h"
#include "app.h"
#include "app_events.h"
#include "board.h"
#include "power.h"
#include "sdcard.h"
#include "recorder.h"
#include "task_psram.h"
#include "driver/i2s_pdm.h"
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_log.h"

#define TAG "voice"

#define RATE        16000
#define WIN         400             /* 25 ms */
#define HOP         160             /* 10 ms */
#define NFFT        512
#define NMEL        26
#define MAX_FRAMES  800             /* 5 s d'attente + 3 s de parole */
#define WAIT_FRAMES 500             /* 5 s sans parole : abandon */
#define MAX_SPEECH  300             /* 3 s */
#define MIN_SPEECH  15              /* 150 ms : en dessous, un bruit */
#define WARM_FRAMES 15              /* micro et filtre PDM en route : jetés */
#define FLOOR_FRAMES 10             /* bruit de fond mesuré ensuite */
#define ON_DB       10.0f           /* parole : bruit de fond + 10 dB… */
#define ON_RUN      4               /* …sur 4 trames de suite */
#define OFF_DB      6.0f            /* silence : sous bruit de fond + 6 dB… */
#define OFF_RUN     40              /* …pendant 400 ms */
#define PREROLL     8               /* trames gardées avant le début détecté */

#define DB_PATH     "/mc/voice.bin"
#define DB_TMP      "/mc/voice.tmp"
#define DB_MAGIC    0x31584F56u     /* « VOX1 » */
#define DB_MAX      64              /* exemples au total */
#define Q_SCALE     64.0f           /* stockage int16 : valeur × 64 */

/* ------------------------------------------------------------------ */
/* État partagé tâche ↔ app                                            */
/* ------------------------------------------------------------------ */
static volatile voice_state_t s_state = VOICE_IDLE;
static volatile voice_err_t   s_err;
static volatile bool          s_stop;
static volatile uint8_t       s_level;
static voice_utt_t            s_result;     /* VOICE_DONE : rempli par la tâche */

/* ------------------------------------------------------------------ */
/* Calcul des MFCC (tables et tampons en PSRAM, alloués par écoute)    */
/* ------------------------------------------------------------------ */
typedef struct {
    float win[WIN];
    float cosw[NFFT / 2], sinw[NFFT / 2];
    float re[NFFT], im[NFFT];
    float mel[NMEL];
    float dct[VOICE_DIM][NMEL];
    int   edge[NMEL + 2];               /* bornes des filtres, en bins */
    float feat[MAX_FRAMES][VOICE_DIM];
    float energy[MAX_FRAMES];
    int16_t pcm[WIN];                   /* trame glissante */
} work_t;

static float hz2mel(float f) { return 2595.0f * log10f(1.0f + f / 700.0f); }
static float mel2hz(float m) { return 700.0f * (powf(10.0f, m / 2595.0f) - 1.0f); }

static void work_init(work_t *w)
{
    for (int i = 0; i < WIN; i++) w->win[i] = 0.54f - 0.46f * cosf(2.0f * (float)M_PI * i / (WIN - 1));
    for (int i = 0; i < NFFT / 2; i++) {
        w->cosw[i] = cosf(2.0f * (float)M_PI * i / NFFT);
        w->sinw[i] = -sinf(2.0f * (float)M_PI * i / NFFT);
    }
    float m0 = hz2mel(100.0f), m1 = hz2mel(7000.0f);
    for (int i = 0; i < NMEL + 2; i++) {
        float hz = mel2hz(m0 + (m1 - m0) * i / (NMEL + 1));
        w->edge[i] = (int)floorf(hz * NFFT / RATE + 0.5f);
    }
    for (int k = 0; k < VOICE_DIM; k++)
        for (int m = 0; m < NMEL; m++)
            w->dct[k][m] = cosf((float)M_PI * k * (m + 0.5f) / NMEL) * sqrtf(2.0f / NMEL);
}

/* FFT complexe en place, radix 2 */
static void fft(work_t *w)
{
    float *re = w->re, *im = w->im;
    for (int i = 1, j = 0; i < NFFT; i++) {
        int bit = NFFT >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            float t = re[i]; re[i] = re[j]; re[j] = t;
            t = im[i]; im[i] = im[j]; im[j] = t;
        }
    }
    for (int len = 2; len <= NFFT; len <<= 1) {
        int half = len >> 1, step = NFFT / len;
        for (int i = 0; i < NFFT; i += len) {
            for (int k = 0; k < half; k++) {
                float wr = w->cosw[k * step], wi = w->sinw[k * step];
                int a = i + k, b = a + half;
                float xr = re[b] * wr - im[b] * wi;
                float xi = re[b] * wi + im[b] * wr;
                re[b] = re[a] - xr; im[b] = im[a] - xi;
                re[a] += xr;        im[a] += xi;
            }
        }
    }
}

/* une trame (w->pcm) → coefficients ; renvoie l'énergie en dB */
static float frame_features(work_t *w, float *out)
{
    float e = 0, prev = w->pcm[0];
    for (int i = 0; i < WIN; i++) {
        float x = w->pcm[i];
        e += x * x;
        w->re[i] = (x - 0.97f * prev) * w->win[i];   /* pré-accentuation */
        prev = x;
        w->im[i] = 0;
    }
    for (int i = WIN; i < NFFT; i++) w->re[i] = w->im[i] = 0;
    fft(w);
    for (int m = 0; m < NMEL; m++) {
        int a = w->edge[m], c = w->edge[m + 1], b = w->edge[m + 2];
        float s = 0;
        for (int k = a; k < b; k++) {
            float p = w->re[k] * w->re[k] + w->im[k] * w->im[k];
            float g = k < c ? (c > a ? (float)(k - a) / (c - a) : 1.0f)
                            : (b > c ? (float)(b - k) / (b - c) : 1.0f);
            s += g * p;
        }
        w->mel[m] = logf(s + 1.0f);
    }
    for (int k = 0; k < VOICE_DIM; k++) {
        float s = 0;
        for (int m = 0; m < NMEL; m++) s += w->dct[k][m] * w->mel[m];
        out[k] = s;
    }
    return 10.0f * log10f(e / WIN + 1.0f);
}

/* ------------------------------------------------------------------ */
/* Tâche d'écoute (pile en PSRAM : aucun accès à la flash)             */
/* ------------------------------------------------------------------ */
static void mic_pins_idle(void)
{
    const gpio_num_t pins[] = { BOARD_MIC_CLK, BOARD_MIC_DAT };
    for (int i = 0; i < 2; i++) {
        gpio_reset_pin(pins[i]);
        gpio_set_pull_mode(pins[i], GPIO_FLOATING);
        gpio_set_direction(pins[i], GPIO_MODE_DISABLE);
    }
    gpio_set_pull_mode(BOARD_MIC_CLK, GPIO_PULLDOWN_ONLY);
}

static void finish(voice_state_t st, voice_err_t e)
{
    s_err = e;
    s_level = 0;
    s_state = st;
}

static void listen_task(void *arg)
{
    work_t *w = heap_caps_calloc(1, sizeof(work_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!w) {
        finish(VOICE_FAILED, VOICE_ERR_MEM);
        power_hold_active(false);
        task_psram_exit();
        return;
    }
    work_init(w);

    i2s_chan_handle_t rx = NULL;
    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    cc.dma_desc_num = 4;
    cc.dma_frame_num = HOP;                 /* 4 × 320 o de RAM DMA */
    i2s_pdm_rx_config_t pc = {
        .clk_cfg = I2S_PDM_RX_CLK_DEFAULT_CONFIG(RATE),
        .slot_cfg = I2S_PDM_RX_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = { .clk = BOARD_MIC_CLK, .din = BOARD_MIC_DAT },
    };
    pc.clk_cfg.dn_sample_mode = I2S_PDM_DSR_16S;   /* horloge PDM 2 MHz, comme le magnétophone */
    esp_err_t e = i2s_new_channel(&cc, NULL, &rx);
    if (e == ESP_OK) e = i2s_channel_init_pdm_rx_mode(rx, &pc);
    if (e == ESP_OK) e = i2s_channel_enable(rx);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "micro : %s", esp_err_to_name(e));
        if (rx) i2s_del_channel(rx);
        mic_pins_idle();
        heap_caps_free(w);
        finish(VOICE_FAILED, VOICE_ERR_MIC);
        power_hold_active(false);
        task_psram_exit();
        return;
    }
    s_state = VOICE_STARTING;

    int16_t hop[HOP];
    float x1 = 0, y1 = 0;                   /* passe-haut (continu du PDM) */
    const float hp = expf(-2.0f * (float)M_PI * 60.0f / RATE);
    int nf = 0, warm = 0, start = -1, end = -1, on_run = 0, off_run = 0;
    float floor_db = 0;
    voice_err_t err = VOICE_ERR_SILENCE;
    int read_fail = 0;

    while (!s_stop) {
        size_t got = 0;
        esp_err_t re = i2s_channel_read(rx, hop, sizeof hop, &got, pdMS_TO_TICKS(300));
        if (re != ESP_OK || got != sizeof hop) {
            if (++read_fail > 3) { err = VOICE_ERR_MIC; break; }
            continue;
        }
        read_fail = 0;
        for (int i = 0; i < HOP; i++) {
            float x = hop[i];
            float y = hp * (y1 + x - x1);
            x1 = x; y1 = y;
            hop[i] = (int16_t)(y > 32767.f ? 32767.f : y < -32768.f ? -32768.f : y);
        }
        memmove(w->pcm, w->pcm + HOP, (WIN - HOP) * sizeof(int16_t));
        memcpy(w->pcm + WIN - HOP, hop, sizeof hop);
        if (warm < WARM_FRAMES) { warm++; continue; }

        float edb = frame_features(w, w->feat[nf]);
        w->energy[nf] = edb;
        int i = nf++;

        if (i < FLOOR_FRAMES) {             /* bruit de fond : la trame la plus calme */
            floor_db = i == 0 ? edb : fminf(floor_db, edb);
            if (i == FLOOR_FRAMES - 1) {
                s_state = VOICE_WAITING;
                ESP_LOGI(TAG, "bruit de fond %.1f dB", floor_db);
            }
            continue;
        }
        float lv = (edb - floor_db) * 100.0f / 40.0f;
        s_level = lv < 0 ? 0 : lv > 100 ? 100 : (uint8_t)lv;

        if (start < 0) {
            if (edb > floor_db + ON_DB) {
                if (++on_run >= ON_RUN) {
                    start = i - ON_RUN - PREROLL + 1;
                    if (start < FLOOR_FRAMES) start = FLOOR_FRAMES;
                    off_run = 0;
                    s_state = VOICE_HEARING;
                }
            } else {
                on_run = 0;
                if (edb < floor_db + 3.0f) floor_db += 0.05f * (edb - floor_db);   /* suit le fond */
            }
            if (i >= WAIT_FRAMES) break;    /* rien entendu */
        } else {
            if (edb < floor_db + OFF_DB) off_run++;
            else off_run = 0;
            if (off_run >= OFF_RUN) {
                end = i - OFF_RUN + 6;
                if (end - start < MIN_SPEECH + PREROLL) {   /* un bruit bref : on attend encore */
                    start = end = -1;
                    on_run = 0;
                    s_state = VOICE_WAITING;
                    if (i >= WAIT_FRAMES) break;
                    continue;
                }
                break;
            }
            if (i - start >= MAX_SPEECH || nf >= MAX_FRAMES) { end = i + 1; break; }
        }
        if (nf >= MAX_FRAMES) break;
    }
    i2s_channel_disable(rx);
    i2s_del_channel(rx);
    mic_pins_idle();

    if (s_stop) {
        heap_caps_free(w);
        finish(VOICE_IDLE, VOICE_OK);
    } else if (start >= 0 && end > start) {
        int n = end - start;
        float *f = heap_caps_malloc((size_t)n * VOICE_DIM * sizeof(float), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!f) {
            heap_caps_free(w);
            finish(VOICE_FAILED, VOICE_ERR_MEM);
        } else {
            /* moyenne retirée : indépendant du gain et du timbre du micro */
            float mean[VOICE_DIM] = { 0 };
            for (int t = start; t < end; t++)
                for (int k = 0; k < VOICE_DIM; k++) mean[k] += w->feat[t][k];
            for (int k = 0; k < VOICE_DIM; k++) mean[k] /= n;
            for (int t = 0; t < n; t++)
                for (int k = 0; k < VOICE_DIM; k++) {
                    float v = w->feat[start + t][k] - mean[k];
                    f[t * VOICE_DIM + k] = k == 0 ? v * 0.5f : v;   /* l'énergie compte moins */
                }
            heap_caps_free(w);
            s_result.n = n;
            s_result.f = f;
            ESP_LOGI(TAG, "parole : %d trames", n);
            finish(VOICE_DONE, VOICE_OK);
        }
    } else {
        heap_caps_free(w);
        finish(VOICE_FAILED, err);
    }
    power_hold_active(false);
    task_psram_exit();
}

esp_err_t voice_listen(void)
{
    if (s_state != VOICE_IDLE && s_state != VOICE_DONE && s_state != VOICE_FAILED) return ESP_ERR_INVALID_STATE;
    voice_utt_free(&s_result);
    if (rec_active()) {
        finish(VOICE_FAILED, VOICE_ERR_BUSY);
        return ESP_ERR_INVALID_STATE;
    }
    s_stop = false;
    s_level = 0;
    s_err = VOICE_OK;
    s_state = VOICE_STARTING;
    power_hold_active(true);                /* horloge I2S et calcul : pas de light sleep */
    if (task_psram(listen_task, "voice", 6144, NULL, 5, NULL, tskNO_AFFINITY) != pdPASS) {
        power_hold_active(false);
        finish(VOICE_FAILED, VOICE_ERR_MEM);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void voice_cancel(void) { if (s_state != VOICE_IDLE && s_state != VOICE_DONE && s_state != VOICE_FAILED) s_stop = true; }
voice_state_t voice_state(void) { return s_state; }
voice_err_t voice_error(void) { return s_err; }
uint8_t voice_level(void) { return s_level; }
bool voice_busy(void) { return s_state == VOICE_STARTING || s_state == VOICE_WAITING || s_state == VOICE_HEARING; }

bool voice_take(voice_utt_t *out)
{
    if (s_state != VOICE_DONE) return false;
    *out = s_result;
    s_result.f = NULL;
    s_result.n = 0;
    s_state = VOICE_IDLE;
    return true;
}

void voice_utt_free(voice_utt_t *u)
{
    if (u && u->f) heap_caps_free(u->f);
    if (u) { u->f = NULL; u->n = 0; }
}

/* ------------------------------------------------------------------ */
/* DTW                                                                  */
/* ------------------------------------------------------------------ */
typedef struct {
    char     name[VOICE_NAME_MAX];
    uint16_t n;
    int16_t *q;                 /* n × VOICE_DIM, PSRAM */
} tmpl_t;

static tmpl_t *s_db;            /* DB_MAX entrées, PSRAM */
static int     s_db_n;
static bool    s_db_loaded;

static inline float frame_dist(const float *a, const float *b)
{
    float s = 0;
    for (int k = 0; k < VOICE_DIM; k++) { float d = a[k] - b[k]; s += d * d; }
    return sqrtf(s);
}

/* b fourni en flottants (déjà décodé) ; renvoie INFINITY si trop différents en durée */
static float dtw(const float *a, int na, const float *b, int nb, float *row)
{
    if (na < 2 || nb < 2 || na > 2 * nb + 10 || nb > 2 * na + 10) return INFINITY;
    float *prev = row, *cur = row + nb;
    int band = (na > nb ? na : nb) / 3 + 8;
    for (int j = 0; j < nb; j++) prev[j] = INFINITY;
    for (int i = 0; i < na; i++) {
        int c = (int)((float)i * nb / na);
        int j0 = c - band < 0 ? 0 : c - band, j1 = c + band >= nb ? nb - 1 : c + band;
        for (int j = 0; j < nb; j++) cur[j] = INFINITY;
        for (int j = j0; j <= j1; j++) {
            float d = frame_dist(a + i * VOICE_DIM, b + j * VOICE_DIM);
            float best;
            if (i == 0 && j == 0) {
                best = 2 * d;
            } else {
                best = INFINITY;
                if (i > 0) best = prev[j] + d;                                      /* vertical */
                if (j > 0 && cur[j - 1] + d < best) best = cur[j - 1] + d;          /* horizontal */
                if (i > 0 && j > 0 && prev[j - 1] + 2 * d < best) best = prev[j - 1] + 2 * d;
            }
            cur[j] = best;
        }
        float *t = prev; prev = cur; cur = t;
    }
    return prev[nb - 1] / (na + nb);
}

static float *decode(const tmpl_t *t)
{
    float *f = heap_caps_malloc((size_t)t->n * VOICE_DIM * sizeof(float), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (f)
        for (int i = 0; i < t->n * VOICE_DIM; i++) f[i] = t->q[i] / Q_SCALE;
    return f;
}

float voice_dist(const voice_utt_t *a, const voice_utt_t *b)
{
    if (!a->f || !b->f) return INFINITY;
    float *row = heap_caps_malloc(2 * (size_t)b->n * sizeof(float), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!row) return INFINITY;
    float d = dtw(a->f, a->n, b->f, b->n, row);
    heap_caps_free(row);
    return d;
}

/* ------------------------------------------------------------------ */
/* Base d'exemples (/mc/voice.bin)                                      */
/* ------------------------------------------------------------------ */
bool mc_fs_mount(void);         /* components/meshcore/shim/fs.cpp */

static bool fs_ready(void)
{
    fat_mount_lock();
    bool ok = mc_fs_mount();
    fat_mount_unlock();
    return ok;
}

static void db_clear(void)
{
    if (!s_db) return;
    for (int i = 0; i < s_db_n; i++) heap_caps_free(s_db[i].q);
    s_db_n = 0;
}

bool voice_db_load(void)
{
    if (s_db_loaded) return true;
    if (!s_db) s_db = heap_caps_calloc(DB_MAX, sizeof(tmpl_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_db) return false;
    db_clear();
    if (!fs_ready()) return false;
    s_db_loaded = true;
    FILE *fp = fopen(DB_PATH, "rb");
    if (!fp) return true;                   /* rien d'appris */
    uint32_t magic = 0;
    uint16_t cnt = 0;
    if (fread(&magic, 4, 1, fp) != 1 || magic != DB_MAGIC || fread(&cnt, 2, 1, fp) != 1) cnt = 0;
    for (int i = 0; i < cnt && s_db_n < DB_MAX; i++) {
        tmpl_t t = { 0 };
        if (fread(t.name, VOICE_NAME_MAX, 1, fp) != 1 || fread(&t.n, 2, 1, fp) != 1) break;
        t.name[VOICE_NAME_MAX - 1] = 0;
        if (t.n < 2 || t.n > MAX_SPEECH + PREROLL + 8) break;
        size_t sz = (size_t)t.n * VOICE_DIM * sizeof(int16_t);
        t.q = heap_caps_malloc(sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!t.q) break;
        if (fread(t.q, sz, 1, fp) != 1) { heap_caps_free(t.q); break; }
        s_db[s_db_n++] = t;
    }
    fclose(fp);
    ESP_LOGI(TAG, "%d exemples chargés", s_db_n);
    return true;
}

void voice_db_unload(void)
{
    db_clear();
    heap_caps_free(s_db);
    s_db = NULL;
    s_db_loaded = false;
}

static bool db_save(void)
{
    if (!fs_ready()) return false;
    FILE *fp = fopen(DB_TMP, "wb");
    if (!fp) return false;
    uint32_t magic = DB_MAGIC;
    uint16_t cnt = (uint16_t)s_db_n;
    bool ok = fwrite(&magic, 4, 1, fp) == 1 && fwrite(&cnt, 2, 1, fp) == 1;
    for (int i = 0; ok && i < s_db_n; i++) {
        ok = fwrite(s_db[i].name, VOICE_NAME_MAX, 1, fp) == 1 && fwrite(&s_db[i].n, 2, 1, fp) == 1 &&
             fwrite(s_db[i].q, (size_t)s_db[i].n * VOICE_DIM * sizeof(int16_t), 1, fp) == 1;
    }
    if (fclose(fp) != 0) ok = false;
    if (!ok) { remove(DB_TMP); return false; }
    remove(DB_PATH);
    return rename(DB_TMP, DB_PATH) == 0;
}

int voice_db_count(const char *name)
{
    int c = 0;
    for (int i = 0; i < s_db_n; i++) c += !strcmp(s_db[i].name, name);
    return c;
}

int voice_db_total(void)
{
    int c = 0;
    for (int i = 0; i < s_db_n; i++) {
        bool first = true;
        for (int j = 0; j < i; j++) if (!strcmp(s_db[i].name, s_db[j].name)) { first = false; break; }
        c += first;
    }
    return c;
}

bool voice_db_add(const char *name, const voice_utt_t *u)
{
    if (!s_db_loaded || !u->f || u->n < 2 || u->n > 0xFFFF) return false;
    /* au-delà de VOICE_PER_APP, le plus ancien de l'appli part */
    if (voice_db_count(name) >= VOICE_PER_APP) {
        for (int i = 0; i < s_db_n; i++) {
            if (strcmp(s_db[i].name, name)) continue;
            heap_caps_free(s_db[i].q);
            memmove(&s_db[i], &s_db[i + 1], (s_db_n - i - 1) * sizeof(tmpl_t));
            s_db_n--;
            break;
        }
    }
    if (s_db_n >= DB_MAX) return false;
    tmpl_t t = { 0 };
    strlcpy(t.name, name, sizeof t.name);
    t.n = (uint16_t)u->n;
    t.q = heap_caps_malloc((size_t)t.n * VOICE_DIM * sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!t.q) return false;
    for (int i = 0; i < t.n * VOICE_DIM; i++) {
        float v = u->f[i] * Q_SCALE;
        t.q[i] = (int16_t)(v > 32767.f ? 32767.f : v < -32767.f ? -32767.f : lrintf(v));
    }
    s_db[s_db_n++] = t;
    return db_save();
}

bool voice_db_forget(const char *name)
{
    int w = 0;
    for (int i = 0; i < s_db_n; i++) {
        if (!strcmp(s_db[i].name, name)) heap_caps_free(s_db[i].q);
        else s_db[w++] = s_db[i];
    }
    s_db_n = w;
    return db_save();
}

/* ------------------------------------------------------------------ */
/* Reconnaissance                                                       */
/* ------------------------------------------------------------------ */
#define MATCH_APPS 32

void voice_match(const voice_utt_t *u, voice_match_t *out)
{
    memset(out, 0, sizeof *out);
    out->dist = out->dist2 = INFINITY;
    if (!s_db_n || !u->f) return;
    int maxn = 0;
    for (int i = 0; i < s_db_n; i++) if (s_db[i].n > maxn) maxn = s_db[i].n;
    float *row = heap_caps_malloc(2 * (size_t)maxn * sizeof(float), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    float **dec = heap_caps_calloc(s_db_n, sizeof(float *), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!row || !dec) { heap_caps_free(row); heap_caps_free(dec); return; }
    for (int i = 0; i < s_db_n; i++) dec[i] = decode(&s_db[i]);

    /* meilleure distance par appli, et écart entre ses propres exemples */
    const char *names[MATCH_APPS];
    float best[MATCH_APPS], intra[MATCH_APPS];
    int pairs[MATCH_APPS], na = 0;
    for (int i = 0; i < s_db_n; i++) {
        if (!dec[i]) continue;
        int a;
        for (a = 0; a < na; a++) if (!strcmp(names[a], s_db[i].name)) break;
        if (a == na) {
            if (na == MATCH_APPS) continue;
            names[na] = s_db[i].name; best[na] = INFINITY; intra[na] = 0; pairs[na] = 0; na++;
        }
        float d = dtw(u->f, u->n, dec[i], s_db[i].n, row);
        if (d < best[a]) best[a] = d;
        for (int j = 0; j < i; j++) {           /* exemples de la même appli */
            if (!dec[j] || strcmp(s_db[j].name, s_db[i].name)) continue;
            float dj = dtw(dec[j], s_db[j].n, dec[i], s_db[i].n, row);
            if (isfinite(dj)) { intra[a] += dj; pairs[a]++; }
        }
    }
    for (int i = 0; i < s_db_n; i++) heap_caps_free(dec[i]);
    heap_caps_free(dec);
    heap_caps_free(row);

    float intra_all = 0;
    int intra_n = 0;
    for (int a = 0; a < na; a++)
        if (pairs[a]) { intra[a] /= pairs[a]; intra_all += intra[a]; intra_n++; }
    if (intra_n) intra_all /= intra_n;

    int b1 = -1;
    for (int a = 0; a < na; a++) if (isfinite(best[a]) && (b1 < 0 || best[a] < best[b1])) b1 = a;
    if (b1 < 0) return;
    for (int a = 0; a < na; a++) if (a != b1 && best[a] < out->dist2) out->dist2 = best[a];
    out->name = names[b1];
    out->dist = best[b1];
    /* seuil : 1,6 × l'écart habituel entre deux exemples de cette appli
     * (sinon la moyenne des autres) ; et nettement devant la 2e */
    float ref = pairs[b1] ? intra[b1] : intra_all;
    if (pairs[b1] && intra_all > 0 && ref < intra_all * 0.6f) ref = intra_all * 0.6f;
    out->thr = ref > 0 ? ref * 1.6f : INFINITY;
    bool margin = !isfinite(out->dist2) || out->dist2 > out->dist * 1.08f;
    out->sure = out->dist <= out->thr && margin;
    out->maybe = !out->sure && out->dist <= out->thr * 1.4f;
    ESP_LOGI(TAG, "« %s » d=%.2f seuil=%.2f 2e=%.2f -> %s", out->name, out->dist, out->thr, out->dist2,
             out->sure ? "lancé" : out->maybe ? "proposé" : "rejeté");
}

/* ------------------------------------------------------------------ */
/* Bouton BOOT                                                          */
/* ------------------------------------------------------------------ */
extern const app_t app_voice;
static int s_voice_idx = -1;
static esp_timer_handle_t s_rearm_t;
static int s_up_cnt;

static void IRAM_ATTR boot_isr(void *arg)
{
    gpio_intr_disable(BOARD_BOOT_BTN);      /* niveau bas : une seule fois par appui */
    BaseType_t hp = pdFALSE;
    app_event_t ev = { .type = EV_APP, .a = (s_voice_idx << 16) | 1, .t = 0 };
    app_post_from_isr(&ev, &hp);
    if (hp) portYIELD_FROM_ISR();
}

static void rearm_cb(void *arg)
{
    if (gpio_get_level(BOARD_BOOT_BTN)) {
        if (++s_up_cnt >= 2) {              /* relâché depuis 60 ms */
            esp_timer_stop(s_rearm_t);
            gpio_intr_enable(BOARD_BOOT_BTN);
        }
    } else {
        s_up_cnt = 0;
    }
}

void voice_button_rearm(void)
{
    if (!s_rearm_t) return;
    s_up_cnt = 0;
    esp_timer_stop(s_rearm_t);
    esp_timer_start_periodic(s_rearm_t, 30000);
}

void voice_button_init(void)
{
    for (int i = 0; i < g_app_count; i++) if (g_apps[i] == &app_voice) s_voice_idx = i;
    if (s_voice_idx < 0) return;
    const esp_timer_create_args_t ta = { .callback = rearm_cb, .name = "voicebtn" };
    if (esp_timer_create(&ta, &s_rearm_t) != ESP_OK) return;
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << BOARD_BOOT_BTN,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,   /* 10 k sur la carte ; renfort interne */
        .intr_type = GPIO_INTR_LOW_LEVEL,
    };
    gpio_config(&io);
    gpio_isr_handler_add(BOARD_BOOT_BTN, boot_isr, NULL);
    gpio_wakeup_enable(BOARD_BOOT_BTN, GPIO_INTR_LOW_LEVEL);   /* réveille le light sleep */
    /* appuyé au démarrage (téléchargement) : attendre qu'il soit relâché */
    if (!gpio_get_level(BOARD_BOOT_BTN)) {
        gpio_intr_disable(BOARD_BOOT_BTN);
        voice_button_rearm();
    }
}
