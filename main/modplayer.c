/*
 * modplayer.c — voir modplayer.h.
 *
 * Deux tâches :
 *   - « mod » (pile en PSRAM, vit le temps de la lecture) : décode le module
 *     chargé (libxmp), mixe par blocs de 16 ms, publie l'état pour l'image
 *     et écrit sur le haut-parleur (sound_stream_write rythme la boucle) ;
 *   - « modload » (pile interne, éphémère) : lit le fichier sur la carte
 *     dans un tampon PSRAM, par morceaux, en rendant la carte entre deux.
 *     La pile interne évite toute lecture de carte depuis une pile en PSRAM.
 */
#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include "modplayer.h"
#include "sdcard.h"
#include "sound.h"
#include "task_psram.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_random.h"
#include "esp_timer.h"
#define LIBXMP_STATIC
#include "xmp.h"

#define TAG "mod"
#define BLOCK      512                        /* échantillons par bloc : 16 ms */
#define CHUNK      (32 * 1024)                /* lecture de carte par morceau */
#define MAX_BYTES  (4 * 1024 * 1024)
#define GAIN_Q12   6144                       /* ×1,5 : le mixage libxmp garde de la marge */

/* liste (PSRAM) */
static mp_file_t *s_files;
static int s_nfiles;

/* état publié */
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
EXT_RAM_BSS_ATTR static mp_status_t s_st;
EXT_RAM_BSS_ATTR static int16_t s_scope[MP_SCOPE_N];

/* commandes (tâche app → tâche mod) */
static TaskHandle_t s_task;
static volatile bool s_alive, s_quit, s_pause;
static volatile int s_req = -1;               /* fichier à charger */
static volatile int s_skip;                   /* +1 suivant, -1 précédent */
static volatile mp_mode_t s_mode = MP_ORDER;
static esp_pm_lock_handle_t s_cpu_lock;

/* chargement */
static uint8_t *s_buf;
static uint32_t s_buf_len;
static volatile mp_err_t s_load_err;

/* ------------------------------------------------------------------ */
/* Liste                                                                */
/* ------------------------------------------------------------------ */
static int fmt_of(const char *name)
{
    const char *e = strrchr(name, '.');
    if (!e) return -1;
    if (!strcasecmp(e, ".mod")) return MP_FMT_MOD;
    if (!strcasecmp(e, ".xm")) return MP_FMT_XM;
    if (!strcasecmp(e, ".s3m")) return MP_FMT_S3M;
    if (!strcasecmp(e, ".it")) return MP_FMT_IT;
    return -1;
}

/* titre du module (Latin-1 / CP437 à peu près) → UTF-8 propre, espaces réduits */
static void title_from(char *out, size_t n, const uint8_t *src, int len)
{
    size_t o = 0;
    bool sp = true;                           /* pas d'espace en tête */
    for (int i = 0; i < len && src[i] && o + 3 < n; i++) {
        uint8_t c = src[i];
        if (c < 0x20 || c == 0x7F || (c >= 0x80 && c < 0xA0)) c = ' ';
        if (c == ' ') {
            if (sp) continue;
            sp = true;
            out[o++] = ' ';
        } else if (c < 0x80) {
            sp = false;
            out[o++] = (char)c;
        } else {
            sp = false;
            out[o++] = (char)(0xC0 | (c >> 6));
            out[o++] = (char)(0x80 | (c & 0x3F));
        }
    }
    while (o && out[o - 1] == ' ') o--;
    out[o] = 0;
}

static void read_title(mp_file_t *f)
{
    uint8_t h[64];
    char path[80];
    snprintf(path, sizeof path, MP_DIR "/%s", f->name);
    f->title[0] = 0;
    if (!sd_lock()) return;
    int fd = open(path, O_RDONLY);
    int r = fd >= 0 ? read(fd, h, sizeof h) : -1;
    struct stat st;
    if (fd >= 0 && fstat(fd, &st) == 0) f->bytes = st.st_size;
    if (fd >= 0) close(fd);
    sd_unlock();
    if (r < (int)sizeof h) return;
    switch (f->fmt) {
    case MP_FMT_MOD: title_from(f->title, sizeof f->title, h, 20); break;
    case MP_FMT_XM:  if (!memcmp(h, "Extended Module:", 16)) title_from(f->title, sizeof f->title, h + 17, 20); break;
    case MP_FMT_S3M: title_from(f->title, sizeof f->title, h, 28); break;
    case MP_FMT_IT:  if (!memcmp(h, "IMPM", 4)) title_from(f->title, sizeof f->title, h + 4, 26); break;
    }
}

static int cmp_name(const void *a, const void *b)
{
    return strcasecmp(((const mp_file_t *)a)->name, ((const mp_file_t *)b)->name);
}

int mp_scan(void)
{
    if (s_alive) return s_nfiles;             /* la lecture garde sa liste */
    if (!s_files) {
        s_files = heap_caps_calloc(MP_MAX_FILES, sizeof *s_files, MALLOC_CAP_SPIRAM);
        if (!s_files) return -1;
    }
    if (!sd_mounted() || !sd_lock()) { s_nfiles = 0; return -1; }
    int n = 0;
    DIR *d = opendir(MP_DIR);
    if (d) {
        struct dirent *e;
        while (n < MP_MAX_FILES && (e = readdir(d))) {
            int fmt = fmt_of(e->d_name);
            if (fmt < 0 || e->d_name[0] == '.' || strlen(e->d_name) >= sizeof s_files[0].name) continue;
            mp_file_t *f = &s_files[n++];
            memset(f, 0, sizeof *f);
            strlcpy(f->name, e->d_name, sizeof f->name);
            f->fmt = fmt;
        }
        closedir(d);
    }
    sd_unlock();
    for (int i = 0; i < n; i++) read_title(&s_files[i]);   /* carte rendue entre deux fichiers */
    qsort(s_files, n, sizeof *s_files, cmp_name);
    s_nfiles = n;
    return n;
}

int mp_count(void) { return s_nfiles; }
const mp_file_t *mp_file(int i) { return (s_files && i >= 0 && i < s_nfiles) ? &s_files[i] : NULL; }

/* ------------------------------------------------------------------ */
/* Chargement                                                           */
/* ------------------------------------------------------------------ */
static void loader_task(void *arg)
{
    const mp_file_t *f = arg;
    char path[80];
    snprintf(path, sizeof path, MP_DIR "/%s", f->name);
    mp_err_t err = MP_ERR_READ;
    s_buf = NULL;
    s_buf_len = 0;
    int fd = -1;
    uint32_t size = 0, got = 0;
    if (!sd_lock()) { err = MP_ERR_NO_SD; goto out; }
    fd = open(path, O_RDONLY);
    struct stat st;
    if (fd >= 0 && fstat(fd, &st) == 0) size = st.st_size;
    sd_unlock();
    if (fd < 0 || size < 64) goto out;
    /* libxmp recopie les échantillons (et décompresse ceux de l'IT) : il
     * faut le fichier, plus au moins deux fois sa taille */
    size_t room = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    if (size > MAX_BYTES || (size_t)size * 3 > room) { err = MP_ERR_TOO_BIG; goto out; }
    s_buf = heap_caps_malloc(size, MALLOC_CAP_SPIRAM);
    if (!s_buf) { err = MP_ERR_MEM; goto out; }
    while (got < size && !s_quit && s_req < 0 && !s_skip) {
        uint32_t want = size - got < CHUNK ? size - got : CHUNK;
        int r = -1;
        if (sd_lock()) {
            r = read(fd, s_buf + got, want);
            sd_unlock();
        }
        if (r <= 0) break;
        got += r;
    }
    if (got == size) { err = MP_OK; s_buf_len = size; }
out:
    if (fd >= 0 && sd_lock()) { close(fd); sd_unlock(); }
    if (err != MP_OK && s_buf) { heap_caps_free(s_buf); s_buf = NULL; }
    s_load_err = err;
    xTaskNotifyGive(s_task);
    vTaskDelete(NULL);
}

/* ------------------------------------------------------------------ */
/* Lecture                                                              */
/* ------------------------------------------------------------------ */
static void publish_err(mp_err_t e)
{
    portENTER_CRITICAL(&s_mux);
    s_st.err = e;
    portEXIT_CRITICAL(&s_mux);
}

static void set_state(mp_state_t st)
{
    portENTER_CRITICAL(&s_mux);
    s_st.state = st;
    portEXIT_CRITICAL(&s_mux);
}

static int pick_next(int cur, int dir)
{
    int n = s_nfiles;
    if (n <= 0) return -1;
    if (s_mode == MP_SHUFFLE && n > 1) {
        int i;
        do i = esp_random() % n; while (i == cur);
        return i;
    }
    return ((cur + dir) % n + n) % n;
}

/* état de l'image, calculé à chaque bloc */
static uint8_t s_lvl[MP_VIS_CH];
static uint32_t s_lastpos[MP_VIS_CH];
static int s_last_row = -1, s_last_pos = -1;
static int64_t s_ins_at;
static const struct xmp_module *s_mod;       /* module chargé (appartient à libxmp) */

static void update_status(const struct xmp_module *mod, const struct xmp_frame_info *fi)
{
    int chn = mod->chn < MP_VIS_CH ? mod->chn : MP_VIS_CH;
    bool new_row = fi->row != s_last_row || fi->pos != s_last_pos;
    s_last_row = fi->row;
    s_last_pos = fi->pos;
    int hit_ch = -1, hit_vol = 0;
    for (int c = 0; c < chn; c++) {
        const struct xmp_channel_info *ci = &fi->channel_info[c];
        int v = ci->volume > 64 ? 64 : ci->volume;
        int lv = s_lvl[c] * 15 / 16;           /* retombée ≈ 0,2 s */
        if (new_row && ci->event.note && ci->event.note < 0x80) {
            lv = v * 4 > lv ? v * 4 : lv;      /* frappe : pic */
            if (v > hit_vol) { hit_vol = v; hit_ch = c; }
        }
        if (ci->position != s_lastpos[c] && v) {   /* échantillon qui joue encore */
            int floor = v * 4 * 9 / 16;
            if (floor > lv) lv = floor;
        }
        s_lastpos[c] = ci->position;
        s_lvl[c] = lv > 255 ? 255 : lv;
    }

    mp_cell_t pat[MP_PAT_ROWS][MP_PAT_CH];
    memset(pat, 0, sizeof pat);
    if (fi->pattern >= 0 && fi->pattern < mod->pat) {
        const struct xmp_pattern *p = mod->xxp[fi->pattern];
        for (int r = 0; r < MP_PAT_ROWS; r++) {
            int row = fi->row - MP_PAT_ROWS / 2 + r;
            if (row < 0 || row >= p->rows) { pat[r][0].note = 0xFF; continue; }   /* hors motif */
            for (int c = 0; c < MP_PAT_CH && c < mod->chn; c++) {
                int t = p->index[c];
                if (t < 0 || t >= mod->trk || row >= mod->xxt[t]->rows) continue;
                const struct xmp_event *e = &mod->xxt[t]->event[row];
                pat[r][c].note = e->note;
                pat[r][c].ins = e->ins;
            }
        }
    }

    char ins_name[32] = "";
    bool ins_new = false;
    if (hit_ch >= 0) {
        int ins = fi->channel_info[hit_ch].event.ins - 1;
        if (ins < 0) ins = fi->channel_info[hit_ch].instrument;
        if (ins >= 0 && ins < mod->ins) {
            uint8_t raw[sizeof mod->xxi[0].name];
            memcpy(raw, mod->xxi[ins].name, sizeof raw);
            title_from(ins_name, sizeof ins_name, raw, sizeof raw);
            int64_t now = esp_timer_get_time();
            ins_new = ins_name[0] && (strcmp(ins_name, s_st.ins_name) || now - s_ins_at > 1200000);
            if (ins_new) s_ins_at = now;
        }
    }

    portENTER_CRITICAL(&s_mux);
    s_st.pos = fi->pos;
    s_st.len = mod->len;
    s_st.row = fi->row;
    s_st.rows = fi->num_rows;
    s_st.bpm = fi->bpm;
    s_st.speed = fi->speed;
    s_st.time_ms = fi->time;
    s_st.total_ms = fi->total_time;
    memcpy(s_st.level, s_lvl, sizeof s_lvl);
    memcpy(s_st.pat, pat, sizeof pat);
    if (ins_new) { memcpy(s_st.ins_name, ins_name, sizeof ins_name); s_st.ins_seq++; }
    s_st.seq++;
    portEXIT_CRITICAL(&s_mux);
}

static bool load(xmp_context ctx, int idx)
{
    const mp_file_t *f = mp_file(idx);
    if (!f) return false;
    portENTER_CRITICAL(&s_mux);
    s_st.state = MP_LOADING;
    s_st.err = MP_OK;
    s_st.idx = idx;
    s_st.fmt = f->fmt;
    strlcpy(s_st.title, f->title[0] ? f->title : f->name, sizeof s_st.title);
    if (!f->title[0]) { char *dot = strrchr(s_st.title, '.'); if (dot) *dot = 0; }
    s_st.time_ms = s_st.total_ms = 0;
    s_st.pos = s_st.row = 0;
    s_st.ins_name[0] = 0;
    memset(s_st.level, 0, sizeof s_st.level);
    memset(s_st.pat, 0, sizeof s_st.pat);
    portEXIT_CRITICAL(&s_mux);
    memset(s_lvl, 0, sizeof s_lvl);
    s_last_row = s_last_pos = -1;

    ulTaskNotifyTake(pdTRUE, 0);
    if (xTaskCreatePinnedToCore(loader_task, "modload", 3072, (void *)f, 5, NULL, tskNO_AFFINITY) != pdPASS) {
        publish_err(MP_ERR_MEM);
        return false;
    }
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    if (s_load_err != MP_OK) {
        if (s_req < 0 && !s_skip && !s_quit) publish_err(s_load_err);   /* sinon : abandonné pour un autre */
        return false;
    }
    int r = xmp_load_module_from_memory(ctx, s_buf, s_buf_len);
    heap_caps_free(s_buf);                    /* libxmp a recopié ce qu'il garde */
    s_buf = NULL;
    if (r < 0) { publish_err(r == -XMP_ERROR_SYSTEM ? MP_ERR_MEM : MP_ERR_FORMAT); return false; }
    if (xmp_start_player(ctx, MP_RATE, XMP_FORMAT_MONO) < 0) {
        xmp_release_module(ctx);
        publish_err(MP_ERR_MEM);
        return false;
    }
    xmp_set_player(ctx, XMP_PLAYER_INTERP, XMP_INTERP_LINEAR);
    struct xmp_module_info mi;
    xmp_get_module_info(ctx, &mi);
    s_mod = mi.mod;
    portENTER_CRITICAL(&s_mux);
    s_st.chn = mi.mod->chn;
    if (mi.mod->name[0] && !f->title[0]) title_from(s_st.title, sizeof s_st.title, (const uint8_t *)mi.mod->name, XMP_NAME_SIZE);
    portEXIT_CRITICAL(&s_mux);
    ESP_LOGI(TAG, "%s : %d canaux, %d motifs, PSRAM libre %u", f->name, mi.mod->chn, mi.mod->pat,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    return true;
}

static void unload(xmp_context ctx, bool *loaded)
{
    if (!*loaded) return;
    xmp_end_player(ctx);
    xmp_release_module(ctx);
    *loaded = false;
}

static void mod_task(void *arg)
{
    xmp_context ctx = xmp_create_context();
    int16_t *pcm = heap_caps_malloc(BLOCK * 2, MALLOC_CAP_SPIRAM);
    bool loaded = false, stream = false, cpu = false;
    int cur = -1;
    if (!ctx || !pcm) { publish_err(MP_ERR_MEM); s_quit = true; }

    while (!s_quit) {
        int req = s_req;
        int skip = s_skip;
        if (skip) {
            s_skip = 0;
            if (skip < 0 && loaded) {
                struct xmp_frame_info fi;
                xmp_get_frame_info(ctx, &fi);
                if (fi.time > 3000) {          /* « précédent » : d'abord le début */
                    xmp_end_player(ctx);
                    xmp_start_player(ctx, MP_RATE, XMP_FORMAT_MONO);
                    xmp_set_player(ctx, XMP_PLAYER_INTERP, XMP_INTERP_LINEAR);
                    continue;
                }
            }
            if (req < 0) req = pick_next(cur, skip < 0 ? -1 : 1);
        }
        if (req >= 0) {
            s_req = -1;
            unload(ctx, &loaded);
            cur = req;
            loaded = load(ctx, req);
            if (!loaded) {
                if (s_req >= 0 || s_skip) continue;   /* autre demande pendant le chargement */
                break;
            }
            set_state(s_pause ? MP_PAUSED : MP_PLAYING);
        }
        if (!loaded) break;

        if (s_pause) {
            if (stream) { sound_stream_close(); stream = false; }   /* ampli coupé */
            if (cpu) { esp_pm_lock_release(s_cpu_lock); cpu = false; }
            set_state(MP_PAUSED);
            vTaskDelay(pdMS_TO_TICKS(40));
            continue;
        }
        if (!cpu) { esp_pm_lock_acquire(s_cpu_lock); cpu = true; }
        if (!stream) {
            if (sound_stream_open(MP_RATE) != ESP_OK) { publish_err(MP_ERR_AUDIO); break; }
            stream = true;
            set_state(MP_PLAYING);
        }

        int r = xmp_play_buffer(ctx, pcm, BLOCK * 2, 1);
        if (r == -XMP_END) {                  /* fin du morceau */
            if (s_mode == MP_REPEAT_ONE) {
                xmp_end_player(ctx);
                xmp_start_player(ctx, MP_RATE, XMP_FORMAT_MONO);
                xmp_set_player(ctx, XMP_PLAYER_INTERP, XMP_INTERP_LINEAR);
            } else s_skip = 1;
            continue;
        }
        if (r < 0) { publish_err(MP_ERR_FORMAT); break; }
        struct xmp_frame_info fi;
        xmp_get_frame_info(ctx, &fi);
        update_status(s_mod, &fi);
        portENTER_CRITICAL(&s_mux);
        memcpy(s_scope, pcm, sizeof s_scope);
        portEXIT_CRITICAL(&s_mux);
        sound_stream_write(pcm, BLOCK, GAIN_Q12);
    }

    if (stream) sound_stream_close();
    if (cpu) esp_pm_lock_release(s_cpu_lock);
    if (ctx) { unload(ctx, &loaded); xmp_free_context(ctx); }
    heap_caps_free(pcm);
    portENTER_CRITICAL(&s_mux);
    s_st.state = MP_STOPPED;
    memset(s_st.level, 0, sizeof s_st.level);
    portEXIT_CRITICAL(&s_mux);
    s_task = NULL;
    s_alive = false;
    task_psram_exit();
}

/* ------------------------------------------------------------------ */
/* Commandes (tâche app)                                                */
/* ------------------------------------------------------------------ */
esp_err_t mp_play(int idx)
{
    if (!mp_file(idx)) return ESP_ERR_INVALID_ARG;
    s_pause = false;
    if (s_alive && !s_quit) { s_req = idx; return ESP_OK; }
    for (int i = 0; i < 50 && s_alive; i++) vTaskDelay(pdMS_TO_TICKS(20));   /* arrêt en cours */
    if (s_alive) return ESP_ERR_INVALID_STATE;
    if (!s_cpu_lock && esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "mod", &s_cpu_lock) != ESP_OK)
        return ESP_ERR_NO_MEM;
    s_quit = false;
    s_skip = 0;
    s_req = idx;
    s_alive = true;
    set_state(MP_LOADING);
    /* cœur 1, comme les autres lecteurs : le cœur 0 garde le BLE et le Wi-Fi */
    if (task_psram(mod_task, "mod", 8192, NULL, 6, &s_task, 1) != pdPASS) {
        s_alive = false;
        s_req = -1;
        set_state(MP_STOPPED);
        publish_err(MP_ERR_MEM);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void mp_toggle_pause(void) { if (s_alive) s_pause = !s_pause; }
void mp_next(void) { if (s_alive) { s_pause = false; s_skip = 1; } }
void mp_prev(void) { if (s_alive) { s_pause = false; s_skip = -1; } }
void mp_set_mode(mp_mode_t m)
{
    if (m >= MP_MODE_N) m = MP_ORDER;
    s_mode = m;
    portENTER_CRITICAL(&s_mux);
    s_st.mode = m;
    portEXIT_CRITICAL(&s_mux);
}

void mp_stop(void)
{
    if (!s_alive) return;
    s_quit = true;
    for (int i = 0; i < 50 && s_alive; i++) vTaskDelay(pdMS_TO_TICKS(20));
}

bool mp_active(void) { return s_alive && !s_pause; }

void mp_get(mp_status_t *out)
{
    portENTER_CRITICAL(&s_mux);
    *out = s_st;
    portEXIT_CRITICAL(&s_mux);
    out->mode = s_mode;
    if (!s_alive) out->state = MP_STOPPED;
    else if (s_pause && out->state == MP_PLAYING) out->state = MP_PAUSED;
}

void mp_scope(int16_t *out)
{
    portENTER_CRITICAL(&s_mux);
    memcpy(out, s_scope, sizeof s_scope);
    portEXIT_CRITICAL(&s_mux);
}
