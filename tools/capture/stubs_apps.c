/* Données factices des apps pour les captures : état piloté par script_apps.c. */
#include "app.h"
#include "ui_kit.h"
#include "radio.h"
#include "webrx.h"
#include "recorder.h"
#include "modplayer.h"
#include "gnss.h"
#include "media.h"
#include "wifi_mgr.h"
#include "voice.h"
#include "ble_hid.h"
#include "websrv.h"
#include "meshcore/mc_region.h"
#include "sx1262.h"
#include <math.h>
/* ---- Wi-Fi ---- */
bool sim_wifi_on;
bool wifi_user_on(void) { return sim_wifi_on; }
bool wifi_is_up(void) { return sim_wifi_on; }
bool wifi_ip(char o[16]) { strcpy(o, sim_wifi_on ? "192.168.1.42" : ""); return sim_wifi_on; }
int wifi_rssi(void) { return -58; }
void wifi_get_status(wifi_status_t *o)
{
    memset(o, 0, sizeof *o);
    if (!sim_wifi_on) return;
    o->state = WIFI_CONNECTED; strcpy(o->ssid, "Maison"); strcpy(o->ip, "192.168.1.42"); o->rssi = -58; o->holders = WIFI_HOLD_USER;
}
const char *wifi_ap_ssid(void) { return "T-Watch-Ultra"; }
const char *wifi_ap_password(void) { return "48203917"; }
bool websrv_running(void) { return sim_wifi_on; }
const char *websrv_password(void) { return "k7mq2xh9pa"; }
bool mc_tcp_running(void) { return sim_wifi_on; }
bool mc_tcp_client(char o[16]) { strcpy(o, "192.168.1.20"); return sim_wifi_on; }
void wrx_cfg_load(wrx_cfg_t *c)
{
    memset(c, 0, sizeof *c); strcpy(c->ssid[0], "Maison"); strcpy(c->ssid[1], "Bureau"); strcpy(c->ssid[2], "Téléphone");
    strcpy(c->srv[0].name, "Mon SDR"); strcpy(c->srv[0].url, "https://sdr.exemple.fr/");
}
bool wrx_cfg_ready(void) { return true; }
/* ---- Radio ---- */
static bool f_rad;
esp_err_t radio_start(void) { f_rad = true; return ESP_OK; }
void radio_stop(void) { f_rad = false; }
bool radio_running(void) { return f_rad; }
void radio_info(rad_info_t *o)
{
    memset(o, 0, sizeof *o); o->state = RAD_PLAY; o->station = 0; o->nstations = 4; strcpy(o->name, "Radio Océan");
    strcpy(o->title, "Tri Yann - La jument de Michao"); strcpy(o->codec, "AAC"); o->kbps = 128; o->rate = 44100; o->chans = 2;
    o->buf_pct = 82; o->volume = 45; o->tone = 1; o->rssi = -58;
}
int rad_cfg_load(rad_station_t s[RAD_MAX])
{
    static const char *const N[] = { "Radio Océan", "Jazz de nuit", "Info locale", "Trad' & folk" };
    for (int i = 0; i < 4; i++) { snprintf(s[i].name, sizeof s[i].name, "%s", N[i]); strcpy(s[i].url, "https://exemple.fr/flux"); }
    return 4;
}
void rad_label(const rad_station_t *s, char *o, size_t n) { snprintf(o, n, "%s", s->name); }
/* ---- WebRX ---- */
static bool f_wrx;
esp_err_t webrx_start(void) { f_wrx = true; return ESP_OK; }
void webrx_stop(void) { f_wrx = false; }
bool webrx_running(void) { return f_wrx; }
void webrx_info(wrx_info_t *o)
{
    memset(o, 0, sizeof *o); o->state = WRX_LIVE; o->center = 145000000; o->samp_rate = 2400000; o->freq = 145600000; strcpy(o->mod, "nfm");
    o->level_db = -52; o->squelch = -150; o->volume = 50; o->tone = 2; o->nservers = 1; strcpy(o->server_name, "Mon SDR");
    strcpy(o->profile, "a|b"); o->bm_ver = o->prof_ver = o->mode_ver = 1; o->rssi = -58; strcpy(o->station, "Relais R0");
}
int webrx_bookmarks(wrx_bm_t *o, int max) { return 0; }
int webrx_profiles(wrx_prof_t *o, int max) { strcpy(o->id, "a|b"); strcpy(o->name, "2 m"); return 1; }
int webrx_modes(wrx_mode_t *o, int max) { strcpy(o->mod, "nfm"); strcpy(o->name, "FM"); o->lo = -4000; o->hi = 4000; o->bp = true; return 1; }
bool webrx_fft_pop(wrx_row_t *o)
{
    static int n; n++;
    o->span = 2400000; o->lo = 143800000;
    for (int x = 0; x < WRX_FFT_W; x++) {
        float v = -96 + (rand() % 60) * .1f;
        static const struct { int x, w, db, per, on; } S[] = { { 270, 3, -50, 1, 1 }, { 120, 2, -62, 40, 22 }, { 200, 4, -70, 25, 9 }, { 60, 2, -66, 60, 15 }, { 322, 2, -60, 33, 20 } };
        for (int k = 0; k < 5; k++) if (n % S[k].per < S[k].on) { float d = (float)(x - S[k].x) / S[k].w, p = S[k].db - 6 * d * d; if (p > v) v = p; }
        o->db[x] = v;
    }
    return true;
}
/* ---- Magnéto ---- */
int sim_rec;                                    /* 1 : enregistrement */
bool rec_active(void) { return sim_rec; }
void rec_get(rec_status_t *o) { memset(o, 0, sizeof *o); o->state = sim_rec ? REC_RECORDING : REC_IDLE; o->rate = 32000; o->seconds = sim_rec ? 754 : 0; o->level = 68; o->left_s = 7 * 3600 + 41 * 60; }
uint32_t rec_capacity_s(bool hq) { return (7 * 3600 + 53 * 60) * (hq ? 1 : 2); }
int rec_list(rec_file_t *o, int max)
{
    static const struct { const char *n; uint32_t s; } F[] = { { "20261227-143205.WAV", 754 }, { "20261227-091530.WAV", 95 }, { "20261226-180010.WAV", 2412 }, { "20261224-203045.WAV", 31 }, { "20261221-101512.WAV", 340 } };
    for (int i = 0; i < 5; i++) { memset(&o[i], 0, sizeof o[i]); strcpy(o[i].name, F[i].n); o[i].seconds = F[i].s; o[i].rate = 32000; o[i].bytes = F[i].s * 64000; }
    return 5;
}
static bool f_play;
esp_err_t rec_play(const char *n) { f_play = true; return ESP_OK; }
void rec_play_stop(void) { f_play = false; }
bool rec_playing(void) { return f_play; }
void rec_play_pos(uint32_t *p, uint32_t *l) { *p = 263; *l = 754; }
/* ---- Modules (titres inventés) ---- */
static const mp_file_t MF[] = { { "AURORE.XM", "Aurore sur la lande", MP_FMT_XM, 412000 }, { "GRANIT.S3M", "Granit", MP_FMT_S3M, 280000 }, { "MAREE.MOD", "Marée haute", MP_FMT_MOD, 96000 }, { "PHARE.IT", "Le phare", MP_FMT_IT, 530000 }, { "TOURBE.XM", "Tourbe & fumée", MP_FMT_XM, 350000 } };
int sim_mod;                                    /* 1 : lecture */
int mp_scan(void) { return 5; }
int mp_count(void) { return 5; }
const mp_file_t *mp_file(int i) { return i >= 0 && i < 5 ? &MF[i] : NULL; }
void mp_get(mp_status_t *o)
{
    static uint32_t n; n++;
    memset(o, 0, sizeof *o); o->idx = -1;
    if (!sim_mod) return;
    o->state = MP_PLAYING; o->idx = 1; strcpy(o->title, "Granit"); o->fmt = MP_FMT_S3M; o->chn = 8; o->pos = 7; o->len = 24; o->row = 22; o->rows = 64;
    o->bpm = 125; o->speed = 6; o->time_ms = 72000; o->total_ms = 214000; strcpy(o->ins_name, "Bodhrán"); o->ins_seq = 1; o->seq = n;
    static const uint8_t L[] = { 235, 150, 60, 205, 110, 175, 30, 130 }; memcpy(o->level, L, 8);
    static const uint8_t P[MP_PAT_ROWS][MP_PAT_CH] = { { 49, 0, 61, 0 }, { 0, 0, 0, 37 }, { 0, 56, 64, 0 }, { 49, 0, 0, 0 }, { 51, 56, 68, 37 }, { 0, 0, 0, 0 }, { 0, 58, 66, 0 }, { 44, 0, 0, 37 }, { 0, 56, 0x81, 0 } };
    for (int r = 0; r < MP_PAT_ROWS; r++) for (int c = 0; c < MP_PAT_CH; c++) o->pat[r][c].note = P[r][c];
}
void mp_scope(int16_t *o) { static const float F[] = { 110, 165, 220, 440, 660, 1320, 2600, 5200, 8800 }; for (int i = 0; i < MP_SCOPE_N; i++) { float v = 0; for (int k = 0; k < 9; k++) v += sinf(i * 6.2832f * F[k] / MP_RATE + k) * (k < 4 ? 5200 : 2300 / (k - 2)); o[i] = v + rand() % 300; } }
/* ---- GPS (position : monument public) ---- */
int sim_gps;                                    /* 0 coupé, 1 recherche, 2 position */
bool gnss_is_on(void) { return sim_gps; }
void gnss_get(gnss_info_t *o)
{
    static const gnss_sat_t S[] = { { GNSS_GPS, 5, 60, 90, 44, 1 }, { GNSS_GPS, 18, 50, 200, 42, 1 }, { GNSS_GPS, 13, 40, 10, 41, 1 }, { GNSS_GPS, 23, 35, 300, 39, 1 }, { GNSS_GPS, 15, 20, 120, 33, 1 }, { GNSS_GPS, 30, 10, 50, 21, 0 },
        { GNSS_GALILEO, 7, 55, 80, 40, 1 }, { GNSS_GALILEO, 21, 30, 170, 36, 1 }, { GNSS_GALILEO, 26, 22, 260, 32, 1 }, { GNSS_GALILEO, 8, 9, 330, 18, 0 },
        { GNSS_BEIDOU, 33, 45, 140, 37, 1 }, { GNSS_BEIDOU, 14, 33, 220, 34, 1 }, { GNSS_BEIDOU, 28, 21, 20, 30, 1 }, { GNSS_SBAS, 44, 30, 160, 35, 0 } };
    memset(o, 0, sizeof *o); o->on = sim_gps; if (!sim_gps) return;
    o->detected = true; o->on_s = sim_gps == 2 ? 312 : 14; o->ttff_s = sim_gps == 2 ? 27 : -1; o->fix_age_s = sim_gps == 2 ? 0 : UINT32_MAX;
    gnss_state_t *s = &o->st; s->nsat = sizeof S / sizeof S[0];
    for (int i = 0; i < s->nsat; i++) { s->sat[i] = S[i]; if (sim_gps == 1) { s->sat[i].used = 0; s->sat[i].snr = i % 5 == 4 ? 0 : S[i].snr * 2 / 3; } s->view[S[i].sys]++; if (s->sat[i].used) s->used[S[i].sys]++; }
    if (sim_gps == 2) { s->fix = 3; s->quality = 1; s->lat = 48.63601; s->lon = -1.51146; s->alt_m = 35; s->alt_ok = 1; s->speed_kmh = 3; s->hdop = .8f; s->sats_used = 11; }
}
/* ---- Lecture en cours ---- */
void media_get(media_info_t *o)
{
    memset(o, 0, sizeof *o); o->available = true; strcpy(o->player, "Musique"); strcpy(o->title, "La jument de Michao"); strcpy(o->artist, "Tri Yann");
    o->state = MEDIA_PLAYING; o->rate = 1; o->elapsed_s = 83; o->duration_s = 195; o->volume = .5f; o->cmds = 0x7F; o->elapsed_at_us = esp_timer_get_time(); o->played_at_us = o->elapsed_at_us; o->seq = 1;
}
float media_volume_target(void) { return -1; }
float media_position_s(const media_info_t *m) { return 83; }
/* ---- Voix ---- */
int sim_voice;                                  /* voice_state_t */
voice_state_t voice_state(void) { return sim_voice; }
bool voice_busy(void) { return sim_voice == VOICE_WAITING || sim_voice == VOICE_HEARING; }
uint8_t voice_level(void) { return 60; }
int voice_db_total(void) { return 6; }
int voice_db_count(const char *n) { return !strcmp(n, "MeshCore") || !strcmp(n, "Cartes") || !strcmp(n, "Minuteur") || !strcmp(n, "GPS") ? 2 : 0; }
/* ---- Souris ---- */
bool hid_ready(void) { return true; }
bool hid_connected(void) { return true; }
/* ---- MeshCore : régions et radio ---- */
void mc_region_disc_status(mc_region_disc_t *o) { memset(o, 0, sizeof *o); o->ran = true; o->asked = 5; o->replied = 3; o->found = 2; o->candidates = 7; o->reachable = 5; strcpy(o->names, "bzh, fr-bzh"); }
bool sx_running(void) { return true; }
void sx_get_stats(sx_stats_t *o) { memset(o, 0, sizeof *o); o->tx_ok = 23; o->rx_ok = 412; o->rx_crc = 3; }
int16_t sx_noise_floor(void) { return -117; }
