/* Captures de l'app Púca : vrais touchers simulés (appelé par script.c). */
extern const app_t app_puca;
void sim_puca_hour(int h, int mn); void sim_puca_set(int stage, int form, int coat, int acc, int scene);
void sim_puca_poops(int n, int find, int sick); void sim_puca_event(int e); void sim_puca_pos(float x, float yaw);
int sim_pilot(void); float sim_ghost(void);
static int pt_x, pt_y, pt_on;
static void pt_read(lv_indev_t *i, lv_indev_data_t *d) { d->point.x = pt_x; d->point.y = pt_y; d->state = pt_on ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED; }
static void tap(int x, int y) { pt_x = x; pt_y = y; pt_on = 1; sim_run(90); pt_on = 0; sim_run(90); }
static void swipe(int x, int y, int dx, int dy)
{
    pt_x = x; pt_y = y; pt_on = 1; sim_run(20);
    for (int i = 0; i < 4; i++) { pt_x += dx / 4; pt_y += dy / 4; sim_run(20); }
    pt_on = 0; sim_run(20);
}
static void puca_script(void)
{
    lv_indev_t *in = lv_indev_create();
    lv_indev_set_type(in, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(in, pt_read);
    go(SCR_WATCH);
    /* œuf, éclosion */
    sim_puca_hour(9, 30);
    sim_puca_set(0, 0, 0, 0, 0);
    app_open(&app_puca); sim_run(1800); sim_shot("puca-oeuf");
    if (getenv("QUICK")) goto course;                                /* mesures : la course seulement */
    for (int i = 0; i < 6; i++) { tap(205, 330); sim_run(500); }
    sim_run(500); sim_shot("puca-eclosion"); sim_run(5000);
    /* une forme, un pelage, un décor, une heure */
    static const struct { const char *n; int st, fo, co, ac, sc, h, mn; float yaw; } P[] = {
        { "puca-bebe", 1, 0, 0, 0, 0, 14, 0, -1.1f }, { "puca-jeune", 2, 0, 1, 1, 1, 13, 0, -.9f },
        { "puca-lievre", 3, 1, 2, 0, 0, 21, 45, -1.0f }, { "puca-cheval", 3, 2, 0, 3, 2, 15, 0, -.7f },
        { "puca-bouc", 3, 3, 3, 2, 1, 22, 40, -.9f }, { "puca-aurore", 3, 2, 5, 0, 0, 22, 30, -.8f },
        { "puca-aube", 3, 3, 4, 1, 2, 6, 5, -.9f }, { "puca-dort", 3, 1, 0, 0, 1, 23, 30, -.8f },
    };
    for (size_t i = 0; i < sizeof P / sizeof P[0]; i++) {
        sim_puca_hour(P[i].h, P[i].mn);
        sim_puca_set(P[i].st, P[i].fo, P[i].co, P[i].ac, P[i].sc);
        sim_run(900); sim_puca_pos(0, P[i].yaw); sim_run(2500); sim_shot(P[i].n);
    }
    sim_puca_hour(11, 0); sim_puca_set(3, 1, 0, 1, 0); sim_run(1200);
    sim_puca_poops(3, 1, 0); sim_run(400); sim_shot("puca-coffre");
    tap(62, 340); sim_run(1200); sim_shot("puca-tresor"); sim_run(3500);
    sim_puca_poops(0, 0, 0); sim_puca_pos(0, -1.0f);
    tap(73, 420); sim_run(300); sim_shot("puca-repas");
    tap(120, 250); sim_run(1300); sim_shot("puca-mange"); sim_run(3500);
    sim_puca_poops(3, 0, 1); sim_run(500); sim_shot("puca-malade");
    tap(249, 420); sim_run(1100); sim_shot("puca-potion"); sim_run(3000);
    tap(249, 420); sim_run(900); sim_shot("puca-bain"); sim_run(3000);
    sim_puca_pos(0, -1.0f);                                         /* caresse */
    pt_x = 205; pt_y = 240; pt_on = 1; sim_run(50);
    for (int i = 0; i < 60; i++) { pt_x = 205 + (i % 8 < 4 ? i % 4 : 4 - i % 4) * 14; sim_run(30); }
    sim_shot("puca-caresse"); pt_on = 0; sim_run(2500);
    tap(110, 170); sim_run(700); sim_shot("puca-garderobe");
    tap(250, 380); sim_run(700); tap(330, 380); sim_run(700); sim_shot("puca-pelage");
    tap(239, 464); sim_run(900); tap(330, 380); sim_run(1500); sim_shot("puca-decor");
    tap(30, 60); sim_run(200); tap(110, 170); sim_run(300);
    nav_back_sim(); sim_run(1200);
    tap(337, 170); sim_run(500); sim_shot("puca-quetes");
    tap(320, 250); sim_run(500);
    swipe(200, 400, 0, -260); sim_run(700); sim_shot("puca-tresors");
    nav_back_sim(); sim_run(600);
    sim_puca_event(0x20 | 0x40); sim_run(1200); sim_shot("puca-niveau"); sim_run(8000);
    sim_puca_set(3, 2, 0, 0, 0); sim_puca_event(0x01); sim_run(1550); sim_shot("puca-evolution"); sim_run(6000);
    /* gauche ou droite */
    tap(161, 420); sim_run(300); sim_shot("puca-jeux");
    tap(293, 250); sim_run(900); tap(120, 420); sim_run(700); sim_shot("puca-devine"); 
    for (int i = 0; i < 14; i++) { sim_run(600); tap(290, 420); }
    sim_run(3000);
    /* course : un pilote automatique joue, puis se laisse tomber */
course:;
    static const int RUN[][5] = { { 14, 0, 0, 1, 900 }, { 21, 50, 0, 0, 500 }, { 15, 30, 1, 2, 500 }, { 12, 0, 2, 3, 1500 } };
    for (int k = 0; k < 4; k++) {
        char nm2[32];
        int d = 0, last = 0, shot = 0, ghost = 0;
        sim_puca_hour(RUN[k][0], RUN[k][1]);
        sim_puca_set(3, 1 + k % 3, RUN[k][3], k % 4, RUN[k][2]); sim_run(1500);
        srand(7 + k);
        tap(161, 420); sim_run(300); tap(120, 250); sim_run(600);
        while (d >= 0 && last < RUN[k][4]) {
            d = sim_pilot(); sim_run(30);
            if (d > 0) last = d;
            if (sim_ghost() > 3 && !ghost) { ghost = 1; snprintf(nm2, sizeof nm2, "puca-spectre%d", k); sim_shot(nm2); }
            if (getenv("QUICK") && last > 60) return;
            if (shot < 6 && d > 40 + shot * 37) { snprintf(nm2, sizeof nm2, "puca-course%d-%d", k, shot++); sim_shot(nm2); }
        }
        printf("puca course %d : %d m%s\n", k, last, d < 0 ? " (tombé)" : "");
        if (k == 0) { while (sim_pilot() >= 0) { sim_run(330); } sim_run(400); sim_shot("puca-chute"); sim_run(1500); }
        else nav_back_sim();
        sim_run(500); sim_shot(k ? "puca-bilan2" : "puca-bilan");
        nav_back_sim(); sim_run(900);
    }
    sim_shot("puca-fin");
    app_close(); sim_run(600); go(SCR_WATCH);
    lv_indev_delete(in);
}
