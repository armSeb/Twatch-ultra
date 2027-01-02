/* Apps compilées avec leurs données factices : une compilation par app (build.sh, -DW_…). */
#include "esp_radio_stub.h"
#if defined(W_WIFI)
#include "app_wifi.c"
static void ap(wifi_ap_record_t *r, const char *ssid, int ch, int sec, int rssi, int auth, uint8_t id)
{
    memset(r, 0, sizeof *r);
    uint8_t m[6] = { 0x02, 0x1A, 0x11, id, 0x7C, id }; memcpy(r->bssid, m, 6);   /* adresses locales : inventées */
    snprintf((char *)r->ssid, 33, "%s", ssid); r->primary = ch; r->second = sec; r->rssi = rssi; r->authmode = auth;
    r->pairwise_cipher = r->group_cipher = WIFI_CIPHER_TYPE_CCMP; r->bandwidth = sec ? WIFI_BW_HT40 : WIFI_BW_HT20;
    r->phy_11b = r->phy_11g = r->phy_11n = 1; r->phy_11ax = id & 1; strcpy(r->country.cc, "FR"); r->country.schan = 1; r->country.nchan = 13;
}
void sim_wifi(int tab)
{
    static wifi_ap_record_t r[7];
    ap(&r[0], "Maison", 6, 0, -48, WIFI_AUTH_WPA2_WPA3_PSK, 1); ap(&r[1], "Atelier", 1, 0, -61, WIFI_AUTH_WPA2_PSK, 2);
    ap(&r[2], "Voisin_2G", 11, 0, -70, WIFI_AUTH_WPA2_PSK, 4); ap(&r[3], "Café du port", 3, 0, -74, WIFI_AUTH_OPEN, 5);
    ap(&r[4], "", 6, 0, -79, WIFI_AUTH_WPA2_PSK, 6); ap(&r[5], "Box-4F21", 13, 0, -83, WIFI_AUTH_WPA3_PSK, 7);
    for (int i = 0; i < 8; i++) { r[0].rssi = -48 - (i * 5) % 7; merge_records(r, 6); }
    s_paused = true;
    lv_buttonmatrix_set_button_ctrl(v_tabs, tab, LV_BUTTONMATRIX_CTRL_CHECKED); show_tab(tab);
}
#elif defined(W_TALKIE)
#include "app_talkie.c"
void sim_talkie(int st)      /* 0 écoute, 1 réception, 2 émission */
{
    s_state = T_ON; s_err = NULL; s_ch_forced = false; s_mic_fail = false; s_tx = st == 2; s_rssi = -52;
    s_last_rx_us = st == 1 ? esp_timer_get_time() : 0;
    refresh();
}
#elif defined(W_SDR)
#include "app_sdr.c"
bool sdr_mode_active(void) { return true; }
static int f_view, f_ch, f_left;
esp_err_t sdr_rx_start(void) { return ESP_OK; }
const char *sdr_rx_error(void) { return NULL; }
void sdr_rx_config(int v, int c, int g) { f_view = v; f_ch = c; }
float sdr_rx_mhz(int v, int c, float x) { return v == SDR_VIEW_BAND ? 2401 + x * (82.0f / SDR_W) : 2407 + 5 * c - 10 + x * (20.0f / SDR_W); }
float sdr_rx_x(int v, int c, float f) { return v == SDR_VIEW_BAND ? (f - 2401) * (SDR_W / 82.0f) : (f - (2407 + 5 * c) + 10) * (SDR_W / 20.0f); }
/* signaux inventés : trois canaux Wi-Fi par rafales, Bluetooth qui saute, bruit */
bool sdr_rx_pop(sdr_row_t *o)
{
    static const struct { float f, db; int on, per; } W[] = { { 2412, -70, 4, 17 }, { 2437, -61, 8, 23 }, { 2462, -75, 3, 31 } };
    static int n;
    if (f_left <= 0) return false;
    f_left--; n++;
    memset(o, 0, sizeof *o); o->view = f_view; o->ch = f_ch;
    float bt = 2402 + rand() % 79;
    for (int x = 0; x < SDR_W; x++) {
        float f = sdr_rx_mhz(f_view, f_ch, x + .5f), p = powf(10, (-92 + (rand() % 60) * .1f) * .1f);
        for (int k = 0; k < 3; k++) if (n % W[k].per < W[k].on) {
            float d = fabsf(f - W[k].f), a = d < 8.3f ? 0 : d < 11 ? (d - 8.3f) * 9 : 25 + (d - 11) * 2;
            p += powf(10, (W[k].db - a + (rand() % 60) * .1f) * .1f);
        }
        if (n % 3 == 0) p += powf(10, (-66 - 14 * (f - bt) * (f - bt)) * .1f);
        o->db[x] = 10 * log10f(p);
    }
    return true;
}
void sim_sdr(int view, int ch, int mark)
{
    m_view = view; m_ch = ch; m_mark = -1; apply_config();
    for (int i = 0; i < 40; i++) { f_left = 6; tick_cb(NULL); }
    f_left = 0; m_mark = mark; spec_draw(); title_refresh(); lv_obj_invalidate(v_spec);
}
#elif defined(W_STEPS)
#include "motion.h"
bool motion_steps_on(void) { return true; }
bool motion_activity_today(uint32_t s[MACT_N]) { s[0] = 68 * 60; s[1] = 24 * 60; s[2] = 0; s[3] = 35 * 60; return true; }
uint32_t motion_steps_today(void) { return 8421; }
void motion_history(uint32_t h[MOTION_HIST_DAYS]) { static const uint32_t H[7] = { 6240, 10380, 7415, 4980, 9120, 12650, 5870 }; memcpy(h, H, sizeof H); }
#include "app_steps.c"
#elif defined(W_VOXEL)
#include "app.h"
static uint16_t *s_tile[2];      /* déclaré seulement pour la montre dans voxel.c */
#include "voxel.c"
#endif
