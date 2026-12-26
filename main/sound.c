/*
 * sound.c — voir sound.h. Une tâche éphémère crée le canal I2S, joue, puis le
 * détruit et remet les broches à 0 (état de repos de power.c).
 */
#include <math.h>
#include "task_psram.h"
#include <string.h>
#include "sound.h"
#include "driver/i2s_std.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "axp2101.h"
#include "board.h"

#define TAG "sound"
#define RATE 16000
#define AMPL 13000               /* ~ -8 dBFS : bien audible, sans saturer */
#define PIN_BCK BOARD_I2S_BCLK
#define PIN_WS  BOARD_I2S_WCLK
#define PIN_DO  BOARD_I2S_DOUT

typedef struct { int n, freq, on_ms, off_ms; } beeps_t;
static volatile int s_last_err;          /* 0 = joué, sinon code esp_err_t */
static volatile bool s_busy;
static beeps_t s_req;
static volatile int s_master = 4096;     /* volume général, Q12 (4096 = ×1) */
static volatile bool s_fixed;            /* flux hors volume général */

/* Courbe quadratique : l'oreille perçoit le volume en logarithme, une
 * pente linéaire tasserait tout l'intérêt dans le bas du curseur.
 * 50 % ≈ -12 dB, 20 % ≈ -28 dB, 100 % = niveau d'origine. */
void sound_set_master(int pct, bool muted)
{
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    s_master = muted ? 0 : (4096 * pct * pct + 5000) / 10000;
    if (!muted && pct > 0 && s_master == 0) s_master = 1;
}

bool sound_muted(void) { return s_master == 0; }

static void write_tone(i2s_chan_handle_t ch, int freq, int ms)
{
    const float amp = (float)AMPL * s_master / 4096.0f;
    int16_t buf[2 * 128];                        /* stéréo : même échantillon à gauche et à droite */
    int total = RATE * ms / 1000, done = 0;
    float ph = 0, step = freq ? 2.0f * (float)M_PI * freq / RATE : 0;
    int ramp = RATE / 200;                       /* 5 ms de fondu : pas de clic */
    while (done < total) {
        int k = total - done < 128 ? total - done : 128;
        for (int i = 0; i < k; i++) {
            int t = done + i;
            float env = 1.0f;
            if (t < ramp) env = (float)t / ramp;
            else if (total - t < ramp) env = (float)(total - t) / ramp;
            int16_t v = freq ? (int16_t)(amp * env * sinf(ph)) : 0;
            buf[2 * i] = buf[2 * i + 1] = v;
            ph += step;
            if (ph > 2.0f * (float)M_PI) ph -= 2.0f * (float)M_PI;
        }
        size_t w;
        i2s_channel_write(ch, buf, 2 * k * sizeof(int16_t), &w, pdMS_TO_TICKS(500));
        done += k;
    }
}

/* L'ampli MAX98357A est seul sur BLDO2, coupé au repos : allumé le temps
 * du son (les LDO de l'AXP2101 démarrent en douceur d'eux-mêmes). */
static void amp_on(void)
{
    axp_rail(AXP_RAIL_SPEAKER, true);
    vTaskDelay(pdMS_TO_TICKS(20));               /* démarrage de l'ampli */
}

static esp_err_t i2s_open(int rate, bool low, i2s_chan_handle_t *out)
{
    i2s_chan_handle_t tx = NULL;
    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);   /* I2S0 : micro PDM (recorder.c) */
    cc.auto_clear = true;                        /* tampon vide : silence, pas de bouclage */
    if (low) { cc.dma_desc_num = 4; cc.dma_frame_num = 96; }     /* 6 × 240 par défaut */
    i2s_std_config_t sc = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(rate),
        /* stéréo explicite : le MAX98357A mixe (G+D)/2 selon son câblage
         * SD_MODE ; le même échantillon des deux côtés convient à tous */
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED, .bclk = PIN_BCK, .ws = PIN_WS,
            .dout = PIN_DO, .din = I2S_GPIO_UNUSED,
        },
    };
    esp_err_t e = i2s_new_channel(&cc, &tx, NULL);
    if (e == ESP_OK) e = i2s_channel_init_std_mode(tx, &sc);
    if (e == ESP_OK) e = i2s_channel_enable(tx);
    if (e != ESP_OK && tx) { i2s_del_channel(tx); tx = NULL; }
    *out = tx;
    return e;
}

/* broches en haute impédance (état de repos de power.c), puis ampli coupé :
 * aucune E/S ne nourrit l'ampli sans alimentation */
static void amp_off(i2s_chan_handle_t tx)
{
    if (tx) {
        i2s_channel_disable(tx);
        i2s_del_channel(tx);
    }
    const gpio_num_t pins[] = { PIN_BCK, PIN_WS, PIN_DO };
    for (int i = 0; i < 3; i++) {
        gpio_reset_pin(pins[i]);
        gpio_set_pull_mode(pins[i], GPIO_FLOATING);
        gpio_set_direction(pins[i], GPIO_MODE_DISABLE);
    }
    axp_rail(AXP_RAIL_SPEAKER, false);
}

static void sound_task(void *arg)
{
    beeps_t r = s_req;
    i2s_chan_handle_t tx = NULL;
    amp_on();
    esp_err_t e = i2s_open(RATE, false, &tx);
    s_last_err = e;
    if (e == ESP_OK) {
        for (int i = 0; i < r.n; i++) {
            write_tone(tx, r.freq, r.on_ms);
            write_tone(tx, 0, i + 1 < r.n ? r.off_ms : 40);   /* silence final : vide le DMA */
        }
    } else {
        ESP_LOGW(TAG, "I2S indisponible : %s", esp_err_to_name(e));
    }
    amp_off(tx);
    s_busy = false;
    task_psram_exit();
}

/* ------------------------------------------------------------------ */
/* Flux continu (WebRX)                                                 */
/* ------------------------------------------------------------------ */
static i2s_chan_handle_t s_stream;
static volatile bool s_low, s_want;      /* flux d'effets ouvert ; un vrai flux attend la place */

/* bips mélangés au flux d'effets (écrits par la tâche du flux seule) */
static volatile bool s_mix_req;
static struct { beeps_t b; int rate, pos, end; float ph; } s_mix;

static int32_t mix_beep(void)
{
    if (s_mix.pos >= s_mix.end) return 0;
    int on = s_mix.rate * s_mix.b.on_ms / 1000, per = on + s_mix.rate * s_mix.b.off_ms / 1000, t = s_mix.pos++ % per;
    if (t >= on) return 0;
    int ramp = s_mix.rate / 200, k = t < ramp ? t : on - t < ramp ? on - t : ramp;
    s_mix.ph += 2 * (float)M_PI * s_mix.b.freq / s_mix.rate;
    if (s_mix.ph > 2 * (float)M_PI) s_mix.ph -= 2 * (float)M_PI;
    return (int32_t)((float)AMPL * s_master / 4096 * k / ramp * sinf(s_mix.ph));
}

/* Protection du haut-parleur : le petit HP ne rend rien sous ~300 Hz, mais
 * le grave et l'infra-grave lui font faire de grandes excursions qui
 * saturent (et mangent la marge avant le limiteur). Passe-haut Butterworth
 * d'ordre 4 (deux biquads RBJ, Q 0,54 et 1,31) à SPK_HP_HZ, -24 dB/octave,
 * sur tous les flux du volume général (radio, WebRX, démo, jeux). */
#define SPK_HP_HZ 250.0f
typedef struct { float b0, b1, b2, a1, a2, z1, z2; } spk_bq_t;
static spk_bq_t s_hp[2];
static bool s_hp_on;

static void hp_init(spk_bq_t *q, float f, float Q, int rate)
{
    float w = 2 * (float)M_PI * f / rate, c = cosf(w), al = sinf(w) / (2 * Q), a0 = 1 + al;
    q->b0 = q->b2 = (1 + c) / 2 / a0;
    q->b1 = -(1 + c) / a0;
    q->a1 = -2 * c / a0;
    q->a2 = (1 - al) / a0;
    q->z1 = q->z2 = 0;
}

static inline float hp_run(spk_bq_t *q, float v)      /* forme directe II transposée */
{
    float y = q->b0 * v + q->z1;
    q->z1 = q->b1 * v - q->a1 * y + q->z2;
    q->z2 = q->b2 * v - q->a2 * y;
    return y;
}

static esp_err_t stream_open(int rate, bool fixed, bool low)
{
    if (low && s_busy) return ESP_ERR_INVALID_STATE;
    if (s_low) {                                 /* les effets cèdent la place */
        s_want = true;
        for (int i = 0; s_low && i < 50; i++) vTaskDelay(pdMS_TO_TICKS(10));
        s_want = false;
        if (s_low) return ESP_ERR_INVALID_STATE;
    }
    if (s_stream) return ESP_OK;
    for (int i = 0; s_busy && i < 100; i++) vTaskDelay(pdMS_TO_TICKS(20));   /* bip en cours */
    if (s_busy) return ESP_ERR_INVALID_STATE;
    s_busy = true;
    amp_on();
    esp_err_t e = i2s_open(rate, low, &s_stream);
    s_last_err = e;
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "flux I2S indisponible : %s (RAM DMA libre %u o, plus grand bloc %u o)", esp_err_to_name(e),
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
        amp_off(NULL);
        s_stream = NULL;
        s_busy = false;
    } else {
        s_fixed = fixed;
        s_low = low;
        s_mix.rate = rate;
        s_mix.pos = s_mix.end = 0;
        s_mix_req = false;
        /* flux « fixe » (tonalité de relais) : signal exact, sans filtre */
        s_hp_on = !fixed;
        hp_init(&s_hp[0], SPK_HP_HZ, 0.5412f, rate);
        hp_init(&s_hp[1], SPK_HP_HZ, 1.3066f, rate);
    }
    return e;
}

esp_err_t sound_stream_open(int rate) { return stream_open(rate, false, false); }
esp_err_t sound_stream_open_fixed(int rate) { return stream_open(rate, true, false); }
esp_err_t sound_stream_open_low(int rate) { return stream_open(rate, false, true); }
bool sound_stream_wanted(void) { return s_want; }

/* Limiteur doux : linéaire jusqu'à KNEE, puis courbe qui tend vers la
 * pleine échelle sans jamais l'atteindre. Permet un gain élevé sur la
 * radio sans l'écrêtage dur qui grésille sur les crêtes. */
#define KNEE 22000
static inline int16_t soft_clip(int32_t v)
{
    int32_t a = v < 0 ? -v : v;
    if (a > KNEE) {
        const int32_t room = 32767 - KNEE;
        int32_t over = a - KNEE;
        a = KNEE + (int32_t)((int64_t)over * room / (over + room));
    }
    return (int16_t)(v < 0 ? -a : a);
}

void sound_stream_write(const int16_t *mono, int n, int gain_q12)
{
    if (!s_stream) return;
    int16_t buf[2 * 128];
    /* volume général appliqué ici, une fois pour tous les flux : le gain
     * d'une app peut dépasser ×1 (radio jusqu'à ×4, jeux), le limiteur doux
     * garde les crêtes sous la pleine échelle */
    if (!s_fixed) gain_q12 = (int)(((int64_t)gain_q12 * s_master) >> 12);
    if (gain_q12 == 0) mono = NULL;                 /* silencieux : garde le rythme */
    const float g = gain_q12 / 4096.0f;
    if (s_mix_req) {
        s_mix.b = s_req;
        s_mix.pos = 0;
        s_mix.end = s_mix.rate * (s_mix.b.on_ms + s_mix.b.off_ms) / 1000 * s_mix.b.n;
        s_mix_req = false;
    }
    while (n > 0) {
        int k = n < 128 ? n : 128;
        for (int i = 0; i < k; i++) {
            float x = mono ? (float)mono[i] : 0.0f;
            if (s_hp_on) x = hp_run(&s_hp[1], hp_run(&s_hp[0], x));   /* silence : la traîne s'éteint */
            float v = x * g;
            if (v > 1e6f) v = 1e6f;                 /* borne avant conversion entière */
            if (v < -1e6f) v = -1e6f;
            buf[2 * i] = buf[2 * i + 1] = soft_clip((int32_t)v + (s_low ? mix_beep() : 0));
        }
        size_t w;
        i2s_channel_write(s_stream, buf, 2 * k * sizeof(int16_t), &w, pdMS_TO_TICKS(500));
        if (mono) mono += k;
        n -= k;
    }
}

void sound_stream_close(void)
{
    if (!s_stream) return;
    amp_off(s_stream);
    s_stream = NULL;
    s_fixed = false;
    s_hp_on = false;
    s_low = false;
    s_busy = false;
}

bool sound_busy(void) { return s_busy; }
int  sound_last_error(void) { return s_last_err; }

void sound_beeps(int n, int freq_hz, int on_ms, int off_ms)
{
    if (n <= 0 || on_ms <= 0 || s_master == 0) return;
    if (s_low && !s_mix_req) {
        s_req = (beeps_t){ n, freq_hz, on_ms, off_ms };
        s_mix_req = true;
        return;
    }
    if (s_busy) return;    /* silencieux : ampli laissé coupé */
    s_busy = true;
    s_req = (beeps_t){ n, freq_hz, on_ms, off_ms };
    if (task_psram(sound_task, "sound", 3072, NULL, 3, NULL, tskNO_AFFINITY) != pdPASS) s_busy = false;
}
