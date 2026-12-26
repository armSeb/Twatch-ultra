/*
 * puca_sfx.c — petits airs « 8 bits » du Púca (onde carrée, enveloppe courte).
 *
 * Une tâche brève par air : ouvre le flux I2S, joue la suite de notes, ferme.
 * Un air demandé pendant qu'un autre joue est ignoré (pas de file d'attente).
 */
#include "puca_sfx.h"
#include "task_psram.h"
#include <stdbool.h>
#include "sound.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define RATE  16000
#define CHUNK 160
#define AMP   11000                        /* carré : déjà riche en harmoniques, reste agréable */

typedef struct { uint16_t hz; uint16_t ms; } note_t;     /* hz 0 = silence ; ms 0 = fin */

/* notes */
#define C5 523
#define D5 587
#define E5 659
#define F5 698
#define G5 784
#define A5 880
#define B5 988
#define C6 1047
#define D6 1175
#define E6 1319
#define G6 1568
#define C4 262
#define G4 392
#define A4 440
#define E4 330

static const note_t S_TAP[]    = { { G5, 35 }, { 0, 0 } };
static const note_t S_HATCH[]  = { { C5, 90 }, { E5, 90 }, { G5, 90 }, { C6, 150 }, { 0, 40 }, { G5, 70 }, { C6, 220 }, { 0, 0 } };
static const note_t S_EAT[]    = { { E5, 45 }, { 0, 70 }, { E5, 45 }, { 0, 70 }, { G5, 60 }, { 0, 0 } };
static const note_t S_TREAT[]  = { { C6, 60 }, { E6, 60 }, { G6, 120 }, { 0, 0 } };
static const note_t S_HAPPY[]  = { { C5, 60 }, { E5, 60 }, { G5, 60 }, { C6, 110 }, { 0, 0 } };
static const note_t S_REFUSE[] = { { E4, 110 }, { 0, 40 }, { C4, 170 }, { 0, 0 } };
static const note_t S_CLEAN[]  = { { C5, 40 }, { D5, 40 }, { E5, 40 }, { F5, 40 }, { G5, 40 }, { A5, 40 }, { B5, 40 }, { C6, 80 }, { 0, 0 } };
static const note_t S_HEAL[]   = { { G5, 70 }, { 0, 30 }, { C6, 70 }, { 0, 30 }, { E6, 140 }, { 0, 0 } };
static const note_t S_EVOLVE[] = { { G4, 120 }, { C5, 120 }, { E5, 120 }, { G5, 120 }, { 0, 60 }, { E5, 90 }, { G5, 90 }, { C6, 300 }, { 0, 0 } };
static const note_t S_WIN[]    = { { E5, 70 }, { G5, 70 }, { E6, 70 }, { C6, 70 }, { D6, 70 }, { G6, 180 }, { 0, 0 } };
static const note_t S_LOSE[]   = { { G4, 120 }, { E4, 120 }, { C4, 240 }, { 0, 0 } };
static const note_t S_RIGHT[]  = { { C6, 50 }, { G6, 90 }, { 0, 0 } };
static const note_t S_WRONG[]  = { { A4, 140 }, { 0, 0 } };
static const note_t S_CLOVER[] = { { E6, 50 }, { G6, 50 }, { C6, 50 }, { G6, 120 }, { 0, 0 } };
static const note_t S_LIGHT[]  = { { G5, 40 }, { C5, 60 }, { 0, 0 } };

static const note_t S_LEVEL[]  = { { C5, 70 }, { E5, 70 }, { G5, 70 }, { C6, 70 }, { G5, 70 }, { C6, 70 }, { E6, 220 }, { 0, 0 } };
static const note_t S_TREAS[]  = { { E5, 60 }, { A5, 60 }, { B5, 60 }, { E6, 100 }, { 0, 30 }, { B5, 60 }, { E6, 260 }, { 0, 0 } };
static const note_t S_PURR[]   = { { 110, 60 }, { 131, 60 }, { 110, 60 }, { 131, 70 }, { 0, 0 } };
static const note_t S_STEP[]   = { { E5, 14 }, { 0, 0 } };
static const note_t S_JUMP[]   = { { C5, 22 }, { E5, 22 }, { A5, 28 }, { 0, 0 } };
static const note_t S_BOUNCE[] = { { G4, 25 }, { C5, 25 }, { G5, 25 }, { D6, 45 }, { 0, 0 } };
static const note_t S_CRASH[]  = { { E4, 50 }, { C4, 60 }, { 165, 90 }, { 110, 160 }, { 0, 0 } };
static const note_t S_GHOST[]  = { { A4, 45 }, { E5, 45 }, { A5, 45 }, { E6, 45 }, { A5, 45 }, { E6, 130 }, { 0, 0 } };
static const note_t S_W0[] = { { C6, 28 }, { 0, 0 } }, S_W1[] = { { D6, 28 }, { 0, 0 } }, S_W2[] = { { E6, 28 }, { 0, 0 } },
                    S_W3[] = { { G6, 28 }, { 0, 0 } }, S_W4[] = { { 1760, 28 }, { 0, 0 } }, S_W5[] = { { 2093, 34 }, { 0, 0 } };

static const note_t *const TUNES[] = {
    [SFX_TAP] = S_TAP, [SFX_HATCH] = S_HATCH, [SFX_EAT] = S_EAT, [SFX_TREAT] = S_TREAT,
    [SFX_HAPPY] = S_HAPPY, [SFX_REFUSE] = S_REFUSE, [SFX_CLEAN] = S_CLEAN, [SFX_HEAL] = S_HEAL,
    [SFX_EVOLVE] = S_EVOLVE, [SFX_WIN] = S_WIN, [SFX_LOSE] = S_LOSE, [SFX_RIGHT] = S_RIGHT,
    [SFX_WRONG] = S_WRONG, [SFX_CLOVER] = S_CLOVER, [SFX_LIGHT] = S_LIGHT,
    [SFX_LEVEL] = S_LEVEL, [SFX_TREASURE] = S_TREAS, [SFX_PURR] = S_PURR,
    [SFX_STEP] = S_STEP, [SFX_JUMP] = S_JUMP, [SFX_BOUNCE] = S_BOUNCE, [SFX_CRASH] = S_CRASH, [SFX_GHOST] = S_GHOST,
    [SFX_WISP0] = S_W0, [SFX_WISP0 + 1] = S_W1, [SFX_WISP0 + 2] = S_W2, [SFX_WISP0 + 3] = S_W3, [SFX_WISP0 + 4] = S_W4, [SFX_WISP5] = S_W5,
};

static volatile bool s_busy, s_sess;
static const note_t *volatile s_req;       /* air demandé pendant une session */
static volatile bool s_big;                /* air en cours important : les petits bruits attendent */

/* joue un air ; en session, un nouvel air coupe le précédent */
static void play(const note_t *n)
{
    int16_t buf[CHUNK];
    uint32_t ph = 0;
    for (; n->ms; n++) {
        int len = RATE * n->ms / 1000;
        uint32_t step = n->hz ? (uint32_t)(((uint64_t)n->hz << 32) / RATE) : 0;
        for (int i = 0; i < len; i += CHUNK) {
            if (s_req) return;
            int k = len - i < CHUNK ? len - i : CHUNK;
            for (int j = 0; j < k; j++) {
                int pos = i + j, env = AMP;
                if (pos < 48) env = AMP * pos / 48;                       /* attaque 3 ms */
                else if (len - pos < 160) env = AMP * (len - pos) / 160;  /* relâche 10 ms */
                buf[j] = step ? (int16_t)((ph & 0x80000000u) ? env : -env) : 0;
                ph += step;
            }
            sound_stream_write(buf, k, 4096);
        }
    }
}

static void sfx_task(void *arg)
{
    const note_t *n = arg;
    if (sound_stream_open(RATE) == ESP_OK) {
        do {
            if (n) play(n);
            else sound_stream_write(NULL, CHUNK, 0);
            n = s_req;
            s_req = NULL;
            if (!n) s_big = false;
        } while (n || s_sess);
        sound_stream_write(NULL, CHUNK * 4, 0);                               /* vide le DMA */
        sound_stream_close();
    }
    s_busy = false;
    task_psram_exit();
}

static void start(const note_t *n)
{
    s_busy = true;
    if (task_psram(sfx_task, "pucasfx", 3072, (void *)n, 4, NULL, 1) != pdPASS) s_busy = false;
}

void puca_sfx(puca_sfx_t s)
{
    if (s < 0 || s >= SFX_COUNT || !TUNES[s] || sound_muted()) return;
    if (s_busy) {
        if (!s_sess) return;
        bool small = s == SFX_STEP || s == SFX_JUMP || (s >= SFX_WISP0 && s <= SFX_WISP5);
        if (small && s_big) return;
        s_big = !small;
        s_req = TUNES[s];
        return;
    }
    s_req = NULL;
    start(TUNES[s]);
}

void puca_sfx_session(bool on)
{
    s_sess = on && !sound_muted();
    if (s_sess && !s_busy) { s_req = NULL; start(NULL); }
}
