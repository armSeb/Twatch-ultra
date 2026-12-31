/* Scénario des captures de la documentation : chaque sim_shot() écrit $SHOTS/<nom>.ppm. */
void sim_mesh_sheet(void); void sim_mesh_open(int,int,const char*);
extern const app_t app_mesh;
static const char *TN[3]={"pub","retro","digital"};
static char nm[64];
static const char *N(int t,const char*s){ snprintf(nm,sizeof nm,"%s-%s",TN[t],s); return nm; }
static void go(scr_id_t id){ nav_open(id, LV_SCR_LOAD_ANIM_NONE); sim_run(400); }
static void nav_back_sim(void){ s_app_cur->on_back(); }
#include "script_puca.c"
#include "script_apps.c"
static void set_theme(int t){ settings_t*st=settings_get(); st->theme=t; st->watchface=THEME_FACE[t]; theme_activate(); rebuild_async(NULL); sim_run(300); }
void sim_script(void){
    settings_t*st=settings_get(); st->mesh_alert=1; st->lang=0;
    ui_init(); sim_run(300);
    set_theme(2);
    const char *only=getenv("ONLY");           /* ONLY=puca ou ONLY=apps : cette partie seulement */
    if(!only || !strcmp(only,"puca")) puca_script();
    if(!only || !strcmp(only,"apps")) apps_script();
    if(only) return;
    for(int t=0;t<3;t++){
        set_theme(t);
        go(SCR_WATCH); sim_run(1500); sim_shot(N(t,"watch"));
        go(SCR_LAUNCHER); sim_run(800); sim_shot(N(t,"launcher"));
        go(SCR_MENU); sim_shot(N(t,"menu"));
        go(SCR_SET_DISP); sim_shot(N(t,"disp"));
        go(SCR_SET_PMODE); sim_shot(N(t,"pmode"));
        go(SCR_SET_SD); sim_shot(N(t,"sd"));
        ui_sd_event(SD_EV_FAILED); sim_run(400); sim_shot(N(t,"sdrepair"));
        go(SCR_WATCH);
        /* mise à jour : au repos, puis point d'accès ouvert depuis le bas de la page */
        go(SCR_OTA); sim_shot(N(t,"ota"));
        { extern bool sim_ota; lv_obj_scroll_to_y(lv_obj_get_parent(o_info), 400, LV_ANIM_OFF);
          sim_shot(N(t,"ota-bas")); lv_obj_send_event(o_btn, LV_EVENT_CLICKED, NULL); sim_run(300); sim_shot(N(t,"ota-ap"));
          ui_on_ota(42); sim_run(100); sim_shot(N(t,"ota-recv"));
          sim_ota = false; ota_ui_idle(); ui_on_ota(OTA_EV_GH_NEW); sim_run(100); sim_shot(N(t,"ota-gh")); o_gh_new = false; }
        go(SCR_WATCH);
        go(SCR_QUICK); sim_shot(N(t,"quick"));
        lv_obj_remove_flag(q_esheet, LV_OBJ_FLAG_HIDDEN); lv_obj_move_foreground(q_esheet); q_esheet_refresh(); sim_run(300); sim_shot(N(t,"quick-mode"));
        q_sheet_close(); go(SCR_WATCH);
        app_open(&app_mesh); sim_run(600); sim_shot(N(t,"mesh"));
        sim_mesh_open(MC_CONV_CHANNEL,1,"Public"); sim_run(800); sim_shot(N(t,"mesh-conv"));
        sim_mesh_sheet(); sim_run(600); sim_shot(N(t,"mesh-sheet"));
        app_close(); sim_run(400); go(SCR_WATCH);
        mc_alert_on_event(103, MC_ALERT_MENTION); mc_alert_on_wake(); sim_run(400); sim_shot(N(t,"alert"));
        mc_alert_hide(); sim_run(100);
    }

    /* notifications, thème Digital */
    static const char *A[][4]={{"Messages","Marie 🌸","On mange ensemble ce midi ? 🍝","20261209T121500"},
        {"Calendrier","Réunion équipe","Salle B, dans 15 min","20261209T134500"},
        {"Mail","Test 🇫🇷 🇮🇪","Les émojis s'affichent en couleur 👩‍💻 ☀️ ⭐ 🏳️‍🌈","20261209T153000"}};
    for(int i=0;i<3;i++){ ancs_notif_t n; memset(&n,0,sizeof n); n.uid=10+i; n.category=i==1?5:(i==2?6:4);
        snprintf(n.app_name,sizeof n.app_name,"%s",A[i][0]); snprintf(n.title,sizeof n.title,"%s",A[i][1]);
        snprintf(n.message,sizeof n.message,"%s",A[i][2]); snprintf(n.date,sizeof n.date,"%s",A[i][3]);
        bool al; notif_entry_t *e=ns_add(&n,&al); if(i==2) ui_on_notif(e,true); }
    sim_run(400); sim_shot("digital-detail");
    go(SCR_LIST); sim_run(400); sim_shot("digital-list");
    go(SCR_WATCH);
    /* anglais */
    st->lang=1; i18n_set(1); rebuild_async(NULL); sim_run(300);
    go(SCR_OTA); sim_shot("en-ota");
    { extern bool sim_ota; lv_obj_send_event(o_btn, LV_EVENT_CLICKED, NULL); sim_run(300); sim_shot("en-ota-ap"); sim_ota = false; }
    go(SCR_WATCH);
    go(SCR_QUICK); sim_shot("en-quick");
    lv_obj_remove_flag(q_esheet, LV_OBJ_FLAG_HIDDEN); lv_obj_move_foreground(q_esheet); q_esheet_refresh(); sim_run(300); sim_shot("en-quick-mode");
    q_sheet_close(); go(SCR_WATCH);
}
