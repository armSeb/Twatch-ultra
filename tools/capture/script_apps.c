/* Captures des apps, thème Digital (appelé par script.c). */
#include "media.h"
#include "meshcore/mc_region.h"
extern const app_t app_chrono, app_timer, app_steps, app_radio, app_webrx, app_tone, app_wifi, app_sdr, app_talkie, app_voice, app_rec,
                   app_mod, app_gps, app_mouse, app_demo, app_flight;
extern int sim_rec, sim_mod, sim_gps, sim_voice; extern bool sim_wifi_on;
extern uint32_t g_demo_ms;
void sim_wifi(int tab); void sim_talkie(int st); void sim_sdr(int view, int ch, int mark);
void sim_mesh_compose(int mode); void sim_mesh_regions(int pick); void sim_mesh_tab(int t);
static void app_shot(const app_t *a, const char *name) { app_open(a); sim_run(700); sim_shot(name); }
static void leave(void) { app_close(); sim_run(400); go(SCR_WATCH); }
static void drag(int x, int y0, int y1) { swipe(x, y0, 0, y1 - y0); sim_run(1500); }
static void apps_script(void)
{
    lv_indev_t *in = lv_indev_create(); lv_indev_set_type(in, LV_INDEV_TYPE_POINTER); lv_indev_set_read_cb(in, pt_read);
    settings_t *st = settings_get();
    go(SCR_WATCH);
    st->wifi_on = st->web_on = st->web_sd = st->mesh_tcp = st->meshcore = true; st->wifi_pwr = 2; sim_wifi_on = true;
    for (int l = 0; l < 2; l++) {                       /* pages Wi-Fi et serveur web, dans les deux langues */
        st->lang = l; i18n_set(l); rebuild_async(NULL); sim_run(300);
        go(SCR_SET_WIFI); sim_run(1200); sim_shot(l ? "en-wifi" : "fr-wifi");
        drag(205, 420, 60); drag(205, 420, 60); drag(205, 420, 60); sim_shot(l ? "en-wifi2" : "fr-wifi2");
        go(SCR_WATCH); go(SCR_QUICK); sim_run(300); sim_shot(l ? "en-wquick" : "fr-wquick");
        go(SCR_WATCH); go(SCR_SET_WEB); sim_shot(l ? "en-web" : "fr-web");
        go(SCR_WATCH); go(SCR_SET_MESH); sim_shot(l ? "en-setmesh" : "fr-setmesh");
        for (int i = 0; i < 6; i++) drag(205, 420, 60);
        sim_shot(l ? "en-setmesh2" : "fr-setmesh2");
        go(SCR_WATCH);
    }
    st->lang = 0; i18n_set(0); rebuild_async(NULL); sim_run(300);
    go(SCR_MEDIA); sim_run(300); sim_shot("app-media"); go(SCR_WATCH);
    go(SCR_LAUNCHER); drag(205, 420, 60); sim_shot("app-grille2"); go(SCR_WATCH);
    app_shot(&app_steps, "app-pas"); drag(205, 420, 60); sim_shot("app-pas2"); leave();
    st->wrist_wake = true;
    go(SCR_SET_MOTION); sim_run(300); sim_shot("set-mouvement"); drag(205, 420, 60); sim_shot("set-mouvement2"); drag(205, 420, 60); sim_shot("set-mouvement3"); go(SCR_WATCH);
    app_shot(&app_timer, "app-minuteur"); leave();
    app_open(&app_chrono); sim_run(500); tap(293, 420); sim_run(83000); tap(117, 420); sim_run(41000); sim_shot("app-chrono"); leave();
    app_open(&app_radio); sim_run(600); sim_shot("app-radio"); leave();
    app_open(&app_webrx); sim_run(12000); sim_shot("app-webrx"); leave();
    app_shot(&app_tone, "app-tone"); leave();
    app_open(&app_wifi); sim_run(300); sim_wifi(0); sim_run(300); sim_shot("app-wifi"); sim_wifi(1); sim_run(300); sim_shot("app-wifi2"); leave();
    app_open(&app_talkie); sim_run(300);
    for (int i = 0; i < 3; i++) { static const char *const N[] = { "talkie-ecoute", "talkie-reception", "talkie-emission" }; sim_talkie(i); sim_run(100); sim_shot(N[i]); }
    sim_talkie(0); leave();
    app_open(&app_sdr); sim_run(300); sim_sdr(0, 6, 176); sim_shot("sdr-bande"); sim_sdr(1, 6, 260); sim_shot("sdr-zoom"); sim_sdr(2, 6, -1); sim_shot("sdr-canaux"); leave();
    app_shot(&app_voice, "voix"); sim_voice = 2; sim_run(400); sim_voice = 3; sim_run(400); sim_shot("voix-ecoute"); sim_voice = 0; sim_run(300);
    tap(205, 430); sim_run(500); sim_shot("voix-liste"); leave();
    app_shot(&app_rec, "rec"); sim_rec = 1; sim_run(500); sim_shot("rec-marche"); sim_rec = 0; sim_run(500);
    tap(80, 410); sim_run(500); sim_shot("rec-liste"); tap(205, 140); sim_run(700); sim_shot("rec-lecteur"); leave();
    app_shot(&app_mod, "mod-liste");
    sim_mod = 1; tap(205, 190); sim_run(1500); sim_shot("mod-canaux"); tap(205, 230); sim_run(4000); sim_shot("mod-spectre"); tap(205, 230); sim_run(4000); sim_shot("mod-motif"); sim_mod = 0; leave();
    sim_gps = 2; app_shot(&app_gps, "gps"); drag(205, 420, 120); sim_shot("gps-signal"); drag(205, 200, 460); leave();
    sim_gps = 1; app_shot(&app_gps, "gps-recherche"); leave(); sim_gps = 0;
    app_shot(&app_mouse, "souris-pave"); tap(330, 55); sim_run(400); sim_shot("souris-diapos"); tap(330, 55); sim_run(400); sim_shot("souris-media"); leave();
    app_open(&app_mesh); sim_run(600); sim_shot("mesh-contacts"); sim_mesh_tab(1); sim_run(600); sim_shot("mesh-canaux"); sim_mesh_tab(2); sim_run(600); sim_shot("mesh-radio");
    { static const char *const R[] = { "bzh", "fr", "fr-bzh", "fr-ouest" }; for (int i = 0; i < 4; i++) mc_region_add(R[i], NULL); }
    sim_mesh_regions(0); sim_run(700); sim_shot("mesh-regions"); leave();
    app_open(&app_mesh); sim_run(600); sim_mesh_open(MC_CONV_CHANNEL, 1, "Public"); sim_run(900); sim_mesh_regions(1); sim_run(700); sim_shot("mesh-region-canal"); leave();
    app_open(&app_mesh); sim_run(600); sim_mesh_compose(0); sim_run(700); pt_x = 95; pt_y = 262; pt_on = 1; sim_run(700); sim_shot("clavier"); pt_on = 0; sim_run(200); leave();
    app_open(&app_mesh); sim_run(600); sim_mesh_compose(1); sim_run(700); sim_shot("clavier-t9"); tap(205, 262); sim_run(400); sim_shot("clavier-t9-choix"); leave(); st->kb_mode = 0;
    /* démo et jeu : l'horloge est la position dans le morceau */
    app_open(&app_demo); sim_run(200);
    static const struct { uint32_t ms; const char *n; } D[] = { { 11000, "demo-tunnel" }, { 26000, "demo-tore" }, { 38000, "demo-points" }, { 75000, "demo-paysage" } };
    for (int i = 0; i < 4; i++) { for (int k = 40; k >= 0; k--) { g_demo_ms = D[i].ms - k * 40; sim_run(40); } sim_shot(D[i].n); }
    leave();
    app_open(&app_flight); for (int i = 0; i < 60; i++) { g_demo_ms += 40; sim_run(40); } sim_shot("envol-titre");
    tap(205, 330); for (int i = 0; i < 130; i++) { g_demo_ms += 40; sim_run(40); } sim_shot("envol-jeu");
    tap(60, 40); sim_run(200); sim_shot("envol-pause"); leave();
    sim_wifi_on = st->wifi_on = false;
    lv_indev_delete(in);
}
