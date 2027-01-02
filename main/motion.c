/* motion.c — voir motion.h. Capteur intelligent Bosch BHI260AP. */
#include "motion.h"
#include <string.h>
#include <time.h>
#include "bhy2.h"
#include "bhy2_parse.h"
#include "board.h"
#include "i2c_bus.h"
#include "axp2101.h"
#include "settings.h"
#include "pmode.h"
#include "wclock.h"
#include "app_events.h"
#include "display.h"
#include "ble.h"
#include "nvs.h"
#include "esp_log.h"
#include "esp_attr.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_sleep.h"
#include "esp_rom_sys.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "motion";

extern const uint8_t bhi_fw_start[] asm("_binary_BHI260AP_fw_start");
extern const uint8_t bhi_fw_end[]   asm("_binary_BHI260AP_fw_end");

#define SAVE_PERIOD_US (15LL * 60 * 1000000)
#define READ_CACHE_US  (2LL * 1000000)
#define I2C_FAST_HZ    1000000      /* chargement du firmware (~100 Ko) en ~1 s, puis BOARD_I2C_HZ :
                                     * comme LilyGoLib ; à 1 MHz ensuite, registres lus faux */
#define RW_LEN         240          /* morceaux I2C (pilote Bosch) */

static i2c_master_dev_handle_t s_i2c;
static struct bhy2_dev s_dev;
static bool s_booted;                  /* firmware chargé, capteur prêt */
static bool s_steps, s_wrist;          /* fonctions actuellement actives */
static bool s_isr;
static int s_face;                     /* sens de Z appris (face_learn) */

/* Détecteurs de geste de Bosch. Certains sont à usage unique (coupés après
 * chaque déclenchement) : tous sont réarmés. Les seconds (1, 2) peuvent se
 * déclencher en marchant : après trop de refus d'affilée, ils restent coupés
 * jusqu'au prochain allumage ou relevé. 3 et 4 : page de test seulement. */
static const uint8_t DET[MOTION_DET_N] = {
    BHY2_SENSOR_ID_WRIST_TILT_GESTURE, BHY2_SENSOR_ID_WAKE_GESTURE, BHY2_SENSOR_ID_GLANCE_GESTURE,
    BHY2_SENSOR_ID_PICKUP_GESTURE, BHY2_SENSOR_ID_TILT_DETECTOR,
};
#define DET_MAIN    0x01
#define DET_EXTRA   0x06
#define DET_ALL     0x1F
#define REFUSED_MAX 20
static uint8_t s_det_avail, s_det_on;           /* masques : présents, actifs */
static uint8_t s_det_fired, s_det_seen;         /* à réarmer, vus depuis motion_on_irq */
static uint32_t s_det_cnt[MOTION_DET_N], s_irq_cnt;
static uint32_t s_off_irq, s_off_det, s_bus_err; /* écran éteint ; erreurs I2C */
static bool s_parked, s_test;
static uint8_t s_refused;
static uint32_t s_cnt_ok, s_cnt_no;
EXT_RAM_BSS_ATTR static uint8_t s_fifo[2048];

/* pas */
static uint32_t s_day;                 /* AAAAMMJJ local du compteur, 0 = inconnu */
static uint32_t s_base;                /* pas du jour hors compteur du capteur */
static uint32_t s_hist[MOTION_HIST_DAYS];
static uint32_t s_saved = UINT32_MAX;  /* total du jour à la dernière sauvegarde */
static int64_t  s_save_us;
static uint32_t s_cache; static int64_t s_cache_us = -1;
static uint32_t s_sensor;              /* dernière valeur du compteur du capteur */
static bool s_zero_pending;            /* zéro posé au prochain relevé du capteur */
static uint32_t s_sensor_zero;         /* valeur du compteur au dernier « zéro » logiciel */

/* activité (marche, course, vélo, véhicule) : un événement par changement */
static bool s_act_on;
static mact_t s_act;
static uint32_t s_act_saved;

/* accéléromètre brut : apps (s_raw), surveillance écran allumé (s_view) */
static bool s_raw, s_view;
static view_t s_vst;
static uint32_t s_acc_seq;
static struct bhy2_data_xyz s_acc;
static bool s_acc_new;

/* ------------------------------------------------------------------ */
/* bus pour le pilote Bosch                                            */
/* ------------------------------------------------------------------ */
static int8_t bus_read(uint8_t reg, uint8_t *d, uint32_t len, void *p)
{
    if (i2c_master_transmit_receive(s_i2c, &reg, 1, d, len, 200) == ESP_OK) return 0;
    s_bus_err++;
    return -1;
}

static int8_t bus_write(uint8_t reg, const uint8_t *d, uint32_t len, void *p)
{
    i2c_master_transmit_multi_buffer_info_t b[2] = {
        { .write_buffer = &reg, .buffer_size = 1 },
        { .write_buffer = (uint8_t *)d, .buffer_size = len },
    };
    if (i2c_master_multi_buffer_transmit(s_i2c, b, 2, 200) == ESP_OK) return 0;
    s_bus_err++;
    return -1;
}

static void bus_delay(uint32_t us, void *p)
{
    if (us >= 1000) vTaskDelay(pdMS_TO_TICKS((us + 999) / 1000));
    else esp_rom_delay_us(us);
}

/* ------------------------------------------------------------------ */
/* persistance                                                          */
/* ------------------------------------------------------------------ */
static uint32_t today_key(void)
{
    if (!wclock_time_valid()) return 0;
    struct tm t;
    wclock_local_tm(&t);
    return (uint32_t)((t.tm_year + 1900) * 10000 + (t.tm_mon + 1) * 100 + t.tm_mday);
}

static void load(void)
{
    nvs_handle_t h;
    if (nvs_open("motion", NVS_READONLY, &h) != ESP_OK) return;
    nvs_get_u32(h, "day", &s_day);
    nvs_get_u32(h, "today", &s_base);
    if (s_base > 200000u) {                 /* total abîmé (relevé illisible enregistré) */
        ESP_LOGW(TAG, "total du jour incohérent (%lu), remis à zéro", (unsigned long)s_base);
        s_base = 0;
    }
    size_t n = sizeof s_hist;
    nvs_get_blob(h, "hist", s_hist, &n);
    int8_t face;
    if (nvs_get_i8(h, "face", &face) == ESP_OK && face >= -8 && face <= 8) s_face = face;
    uint32_t act[MACT_N] = { 0 };
    n = sizeof act;
    if (nvs_get_blob(h, "act", act, &n) == ESP_OK && n == sizeof act)
        for (int k = 0; k < MACT_N; k++)
            if (act[k] <= 86400) { s_act.tot[k] = (int64_t)act[k] * MACT_TICKS; s_act_saved += act[k]; }
    nvs_close(h);
    s_saved = s_base;
}

/* (ré)arme les détecteurs du masque */
static void det_arm(uint8_t m)
{
    for (int i = 0; i < MOTION_DET_N; i++)
        if (m >> i & 1) bhy2_set_virt_sensor_cfg(DET[i], 1.0f, 0, &s_dev);
}

static bool det_armed(void)
{
    struct bhy2_virt_sensor_conf c = { 0 };
    return bhy2_get_virt_sensor_cfg(DET[0], &c, &s_dev) == BHY2_OK && c.sample_rate > 0;
}

/* active ou coupe ce qui a changé */
static void det_apply(void)
{
    if (!s_booted) return;
    uint8_t want = s_test ? DET_ALL : !s_wrist ? 0 : s_parked ? DET_MAIN : DET_MAIN | DET_EXTRA;
    want &= s_det_avail;
    for (int i = 0; i < MOTION_DET_N; i++)
        if ((s_det_on & ~want) >> i & 1) bhy2_set_virt_sensor_cfg(DET[i], 0.0f, 0, &s_dev);
    det_arm(want & ~s_det_on);
    s_det_on = want;
}

static void fifo_poll(void)
{
    if (!s_booted) return;
    bhy2_get_and_process_fifo(s_fifo, sizeof s_fifo, &s_dev);
    uint8_t again = s_det_fired & s_det_on;
    s_det_fired = 0;
    det_arm(again);
}

static void w2_unpark(void)
{
    s_refused = 0;
    if (!s_parked) return;
    s_parked = false;
    det_apply();
}

/* compte l'activité en cours jusqu'à maintenant (horloge du capteur) */
static void act_sync(void)
{
    if (!s_act_on || !s_booted) return;
    fifo_poll();
    uint64_t ns;
    if (s_act.cur && bhy2_set_timestamp_event_req(1, &s_dev) == BHY2_OK) {
        esp_rom_delay_us(200);
        if (bhy2_get_hw_timestamp_ns(&ns, &s_dev) == BHY2_OK) act_split(&s_act, ns / 15625);
    }
}

static uint32_t act_total(void)
{
    uint32_t t = 0;
    for (int k = 0; k < MACT_N; k++) t += act_seconds(&s_act, k);
    return t;
}

/* pas comptés par le capteur depuis le dernier zéro logiciel. Le compteur
 * du BHI260AP ne se remet pas à zéro sans redémarrer le firmware : on garde
 * sa valeur au zéro et on soustrait. */
static uint32_t sensor_steps(void)
{
    if (!s_steps) return 0;
    fifo_poll();
    return s_sensor >= s_sensor_zero ? s_sensor - s_sensor_zero : 0;
}

static void sensor_zero(void)
{
    fifo_poll();
    s_sensor_zero = s_sensor;
    s_zero_pending = s_sensor == 0;          /* aucun relevé encore (démarrage) */
}

static void save(void)
{
    uint32_t total = s_base + sensor_steps();
    act_sync();
    uint32_t act[MACT_N];
    for (int k = 0; k < MACT_N; k++) act[k] = act_seconds(&s_act, k);
    nvs_handle_t h;
    if (nvs_open("motion", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u32(h, "day", s_day);
    nvs_set_u32(h, "today", total);
    nvs_set_blob(h, "hist", s_hist, sizeof s_hist);
    nvs_set_i8(h, "face", (int8_t)s_face);
    nvs_set_blob(h, "act", act, sizeof act);
    nvs_commit(h);
    nvs_close(h);
    s_saved = total;
    s_act_saved = act_total();
    s_save_us = esp_timer_get_time();
}

static void shutdown_save(void)
{
    if (s_steps && s_base + sensor_steps() != s_saved) save();
}

/* jour écoulé : on pousse le total dans l'historique (autant de jours que
 * nécessaire si la montre est restée éteinte) et on repart de zéro */
static void rollover(uint32_t today)
{
    if (s_day == today) return;
    if (s_day == 0) { s_day = today; return; }   /* première date connue */
    uint32_t total = s_base + sensor_steps();
    struct tm a = { .tm_year = (int)(s_day / 10000) - 1900, .tm_mon = (int)(s_day / 100 % 100) - 1,
                    .tm_mday = (int)(s_day % 100), .tm_hour = 12 };
    struct tm b = { .tm_year = (int)(today / 10000) - 1900, .tm_mon = (int)(today / 100 % 100) - 1,
                    .tm_mday = (int)(today % 100), .tm_hour = 12 };
    long days = (long)((mktime(&b) - mktime(&a)) / 86400);
    if (days < 1) days = 1;                      /* heure reculée : on ne garde pas l'ancien jour */
    for (int k = 0; k < days && k < MOTION_HIST_DAYS; k++) {
        memmove(&s_hist[1], &s_hist[0], (MOTION_HIST_DAYS - 1) * sizeof s_hist[0]);
        s_hist[0] = k == 0 ? total : 0;
    }
    if (days >= MOTION_HIST_DAYS + 1) memset(s_hist, 0, sizeof s_hist);
    if (s_steps) sensor_zero();
    act_sync();                                  /* l'activité en cours repart de zéro à cet instant */
    memset(s_act.tot, 0, sizeof s_act.tot);
    s_base = 0;
    s_day = today;
    s_cache_us = -1;
    save();
    ESP_LOGI(TAG, "nouveau jour %lu (hier %lu pas)", (unsigned long)today, (unsigned long)s_hist[0]);
}

/* ------------------------------------------------------------------ */
/* capteur                                                              */
/* ------------------------------------------------------------------ */
static void IRAM_ATTR bhi_isr(void *arg)
{
    gpio_intr_disable(BOARD_SENSOR_INT);
    BaseType_t hp = pdFALSE;
    app_event_t ev = { .type = EV_MOTION };
    app_post_from_isr(&ev, &hp);
    if (hp) portYIELD_FROM_ISR();
}

#define STEP_JUMP_MAX 20000u            /* entre deux lectures : au-delà, trame illisible */

static void on_steps(const struct bhy2_fifo_parse_data_info *info, void *ref)
{
    if (info->data_size < 5) return;
    uint32_t v = BHY2_LE2U32(info->data_ptr);
    if (s_zero_pending) {
        /* premier relevé depuis le zéro : le compteur du capteur a pu courir
         * pendant un redémarrage de l'ESP (le BHI260AP, lui, n'est pas remis
         * à zéro) ; on part de sa valeur actuelle */
        s_sensor = s_sensor_zero = v;
        s_zero_pending = false;
        return;
    }
    if (v < s_sensor) {                      /* capteur redémarré : on enchaîne */
        s_base += s_sensor - s_sensor_zero;
        s_sensor_zero = 0;
    } else if (v - s_sensor > STEP_JUMP_MAX) {
        ESP_LOGW(TAG, "compteur de pas incohérent (%lu -> %lu), ignoré",
                 (unsigned long)s_sensor, (unsigned long)v);
        return;
    }
    s_sensor = v;
}

static void on_gesture(const struct bhy2_fifo_parse_data_info *info, void *ref)
{
    for (int i = 0; i < MOTION_DET_N; i++)
        if (info->sensor_id == DET[i]) {
            s_det_seen |= 1u << i;
            s_det_fired |= 1u << i;
            s_det_cnt[i]++;
            ESP_LOGI(TAG, "détecteur %u", info->sensor_id);
        }
}

static void on_activity(const struct bhy2_fifo_parse_data_info *info, void *ref)
{
    if (info->data_size < 3) return;
    uint16_t bits = BHY2_LE2U16(info->data_ptr);
    act_event(&s_act, bits, *info->time_stamp);
    ESP_LOGI(TAG, "activité %04x (en cours %x)", bits, s_act.cur);
}

static void on_acc(const struct bhy2_fifo_parse_data_info *info, void *ref)
{
    if (info->data_size >= 7) { bhy2_parse_xyz(info->data_ptr, &s_acc); s_acc_new = true; s_acc_seq++; }
}

static void isr_setup(bool on)
{
    if (on && !s_isr) {
        gpio_config_t io = { .pin_bit_mask = 1ULL << BOARD_SENSOR_INT, .mode = GPIO_MODE_INPUT,
                             .pull_down_en = GPIO_PULLDOWN_ENABLE, .intr_type = GPIO_INTR_HIGH_LEVEL };
        gpio_config(&io);
        gpio_isr_handler_add(BOARD_SENSOR_INT, bhi_isr, NULL);   /* service installé par power_init */
        gpio_wakeup_enable(BOARD_SENSOR_INT, GPIO_INTR_HIGH_LEVEL);
        s_isr = true;
    } else if (!on && s_isr) {
        gpio_wakeup_disable(BOARD_SENSOR_INT);
        gpio_isr_handler_remove(BOARD_SENSOR_INT);
        gpio_intr_disable(BOARD_SENSOR_INT);
        gpio_reset_pin(BOARD_SENSOR_INT);
        gpio_set_direction(BOARD_SENSOR_INT, GPIO_MODE_DISABLE);
        s_isr = false;
    }
}

/* rail ALDO4 coupé : le capteur ne consomme rien */
static void power_off(void)
{
    isr_setup(false);
    if (s_i2c) { i2c_master_bus_rm_device(s_i2c); s_i2c = NULL; }
    axp_rail(AXP_RAIL_SENSOR, false);
    s_booted = false;
    s_steps = s_wrist = s_act_on = s_view = s_test = s_parked = false;
    s_det_on = s_det_fired = 0;
    act_stop(&s_act);
}

static bool boot(void)
{
    int64_t t0 = esp_timer_get_time();
    axp_rail(AXP_RAIL_SENSOR, true);
    vTaskDelay(pdMS_TO_TICKS(10));
    if (!s_i2c && i2c_bus_add(BOARD_BHI260_ADDR, I2C_FAST_HZ, &s_i2c) != ESP_OK) {
        s_i2c = NULL;
        ESP_LOGE(TAG, "BHI260AP absent");
        return false;
    }
    int8_t r = bhy2_init(BHY2_I2C_INTERFACE, bus_read, bus_write, bus_delay, RW_LEN, NULL, &s_dev);
    if (r == BHY2_OK) r = bhy2_soft_reset(&s_dev);
    uint8_t id = 0, st = 0;
    if (r == BHY2_OK) r = bhy2_get_product_id(&id, &s_dev);
    if (r != BHY2_OK || id != BHY2_PRODUCT_ID) {
        ESP_LOGE(TAG, "BHI260AP : id 0x%02x (err %d)", id, r);
        return false;
    }
    /* IRQ : niveau haut, push-pull, FIFO de réveil seule (le geste) ; le
     * compteur de pas s'accumule dans la FIFO normale, lue à la demande */
    /* défauts masqués aussi : ils tiendraient la ligne haute sans FIFO à lire */
    bhy2_set_host_interrupt_ctrl(BHY2_ICTL_DISABLE_STATUS_FIFO | BHY2_ICTL_DISABLE_DEBUG | BHY2_ICTL_DISABLE_FAULT |
                                 BHY2_ICTL_DISABLE_FIFO_NW, &s_dev);
    bhy2_set_host_intf_ctrl(0, &s_dev);
    bhy2_get_boot_status(&st, &s_dev);
    if (!(st & BHY2_BST_HOST_INTERFACE_READY)) { ESP_LOGE(TAG, "interface hôte non prête"); return false; }
    r = bhy2_upload_firmware_to_ram(bhi_fw_start, (uint32_t)(bhi_fw_end - bhi_fw_start), &s_dev);
    if (r == BHY2_OK) r = bhy2_boot_from_ram(&s_dev);
    uint16_t kv = 0;
    if (r == BHY2_OK) r = bhy2_get_kernel_version(&kv, &s_dev);
    if (r != BHY2_OK || kv == 0) {
        ESP_LOGE(TAG, "firmware BHI260AP non démarré (err %d)", r);
        ble_diag("BHI fw e%d", r);
        return false;
    }
    i2c_master_bus_rm_device(s_i2c);            /* firmware chargé : vitesse normale */
    s_i2c = NULL;
    if (i2c_bus_add(BOARD_BHI260_ADDR, 0, &s_i2c) != ESP_OK) {
        s_i2c = NULL;
        ESP_LOGE(TAG, "BHI260AP perdu");
        return false;
    }
    uint8_t clr = BHY2_CHIP_CTRL_CLR_ERR_REG;
    bhy2_set_regs(BHY2_REG_CHIP_CTRL, &clr, 1, &s_dev);
    bhy2_update_virtual_sensor_list(&s_dev);
    /* Repère de Bosch (Android) : X vers 3 h, Y vers 12 h, Z vers l'œil. Les axes
     * de la puce y sont déjà. La rotation de 180° autour de Z de LilyGoLib
     * inversait X et Y : montre lue, 12 h relevé, Y valait -520 à -720 (sur la
     * montre, 0.16.2), et le geste se déclenchait dans le mauvais sens. */
    struct bhy2_orient_matrix m = { .c = { 1, 0, 0, 0, 1, 0, 0, 0, 1 } };
    bhy2_set_orientation_matrix(BHY2_PHYS_SENSOR_ID_ACCELEROMETER, m, &s_dev);
    bhy2_set_orientation_matrix(BHY2_PHYS_SENSOR_ID_GYROSCOPE, m, &s_dev);

    s_det_avail = 0;
    for (int i = 0; i < MOTION_DET_N; i++)
        if (bhy2_is_sensor_available(DET[i], &s_dev)) {
            s_det_avail |= 1u << i;
            bhy2_register_fifo_parse_callback(DET[i], on_gesture, NULL, &s_dev);
        }
    bhy2_register_fifo_parse_callback(BHY2_SENSOR_ID_STC, on_steps, NULL, &s_dev);
    bhy2_register_fifo_parse_callback(BHY2_SENSOR_ID_ACC, on_acc, NULL, &s_dev);
    bhy2_register_fifo_parse_callback(BHY2_SENSOR_ID_AR, on_activity, NULL, &s_dev);
    bhy2_get_and_process_fifo(s_fifo, sizeof s_fifo, &s_dev);   /* événements de démarrage */
    s_sensor = s_sensor_zero = 0;
    ESP_LOGI(TAG, "BHI260AP prêt en %d ms (noyau %u, détecteurs %02x)",
             (int)((esp_timer_get_time() - t0) / 1000), kv, s_det_avail);
    return true;
}

/* accéléromètre : 100 Hz pour une app, 25 Hz pour la surveillance, sinon rien */
static void acc_rate(void)
{
    if (s_booted) bhy2_set_virt_sensor_cfg(BHY2_SENSOR_ID_ACC, s_raw ? 100.0f : s_view || s_test ? 25.0f : 0.0f, 0, &s_dev);
}

void motion_apply(void)
{
    settings_t *st = settings_get();
    bool steps = st->step_count, wrist = pmode_wrist_wake();

    bool act = steps && st->activity && pmode_get() != PMODE_NIGHT;
    if (s_act_on && !act) { act_sync(); act_stop(&s_act); }

    if (s_steps && !steps) {                   /* on fige le total du jour */
        s_base += sensor_steps();
        save();
    }
    if (!steps && !wrist && !s_raw) {
        if (s_booted || s_i2c) ESP_LOGI(TAG, "BHI260AP coupé");
        power_off();
        return;
    }
    if (!s_booted) {
        s_booted = boot();
        if (!s_booted) { power_off(); return; }
    }
    if (steps && !s_steps) sensor_zero();      /* total = s_base + (compteur − zéro) */
    bhy2_set_virt_sensor_cfg(BHY2_SENSOR_ID_STC, steps ? 1.0f : 0.0f, 0, &s_dev);
    s_steps = steps;
    s_wrist = wrist && s_det_avail;
    det_apply();
    det_arm(s_det_on);                         /* aussi après un changement de l'accéléromètre */
    act = act && bhy2_is_sensor_available(BHY2_SENSOR_ID_AR, &s_dev);
    if (act != s_act_on) {
        bhy2_set_virt_sensor_cfg(BHY2_SENSOR_ID_AR, act ? 1.0f : 0.0f, 0, &s_dev);
        s_act_on = act;
    }
    if (s_view && (!wrist || !st->wrist_off)) motion_view_end();
    s_cache_us = -1;
    fifo_poll();
    isr_setup(s_wrist || s_test);
    if (s_isr) gpio_intr_enable(BOARD_SENSOR_INT);
    ESP_LOGI(TAG, "pas %s, poignet %s", steps ? "oui" : "non", s_wrist ? "oui" : "non");
}

esp_err_t motion_init(void)
{
    load();
    esp_register_shutdown_handler(shutdown_save);
    motion_apply();
    return (settings_get()->step_count || settings_get()->wrist_wake) && !s_booted ? ESP_FAIL : ESP_OK;
}

int motion_on_irq(void)
{
    s_irq_cnt++;
    fifo_poll();                                /* lit les FIFO, libère la ligne */
    uint8_t seen = s_det_seen;                  /* y compris lu entre-temps par un autre relevé */
    s_det_seen = 0;
    if (!display_is_on()) { s_off_irq++; if (seen) s_off_det++; }
    if (s_isr) gpio_intr_enable(BOARD_SENSOR_INT);
    if (!s_wrist) return 0;
    return seen & DET_MAIN ? 1 : seen & DET_EXTRA ? 2 : 0;
}

/* ------------------------------------------------------------------ */
/* Confirmation du geste. Bosch signale une rotation du poignet, pas que */
/* l'on regarde la montre : on suit l'accéléromètre à 50 Hz jusqu'à ce   */
/* que le bras se pose écran vers le haut (pose_step), sinon on renonce. */
/* ------------------------------------------------------------------ */
static const pose_conf_t CONF[2] = {
    { .zmin = 740, .box = 130, .hold_ms = 240, .timeout_ms = 800 },   /* basse : < ~44° */
    { .zmin = 600, .box = 200, .hold_ms = 100, .timeout_ms = 700 },   /* moyenne : < ~54° */
};

void motion_wrist_stats(uint32_t *ok, uint32_t *refused) { *ok = s_cnt_ok; *refused = s_cnt_no; }

void motion_wrist_pose(int *z, int *votes) { *z = s_acc.z / 4; *votes = s_face; }

bool motion_wrist_confirm(int sens, int gesture)
{
    if (!s_booted) return true;
    if (sens >= 2 && gesture == 1) { s_cnt_ok++; return true; }
    const pose_conf_t *c = &CONF[sens <= 0 ? 0 : 1];
    bhy2_set_virt_sensor_cfg(BHY2_SENSOR_ID_ACC, 50.0f, 0, &s_dev);
    int64_t t0 = esp_timer_get_time() / 1000, t = t0;
    uint32_t seq = s_acc_seq;
    pose_t p = { 0 };
    int n = 0;
    bool ok = false;
    while (!ok && t - t0 < c->timeout_ms) {
        vTaskDelay(pdMS_TO_TICKS(20));
        fifo_poll();
        t = esp_timer_get_time() / 1000;
        if (s_acc_seq == seq) {
            if (!n && t - t0 > 300) break;                       /* aucun échantillon */
            continue;
        }
        seq = s_acc_seq;
        n++;
        ok = pose_step(&p, c, s_acc.x / 4, s_acc.y / 4, face_z(s_face, s_acc.z / 4), t);
    }
    if (!n) ok = gesture == 1;                                   /* doute : on allume */
    acc_rate();                                                  /* retour au réglage */
    det_arm(s_det_on);
    ESP_LOGI(TAG, "geste %d %s en %d ms (x %d y %d z %d)", gesture, ok ? "accepté" : "refusé",
             (int)(t - t0), s_acc.x / 4, s_acc.y / 4, s_acc.z / 4);
    if (ok) s_cnt_ok++; else s_cnt_no++;
    if (gesture == 2) {
        if (ok) s_refused = 0;
        else if (++s_refused >= REFUSED_MAX && !s_parked) { s_parked = true; det_apply(); }
    }
    return ok;
}

/* ------------------------------------------------------------------ */
/* Écran allumé : poignet baissé, montre retournée                       */
/* ------------------------------------------------------------------ */
bool motion_view_begin(void)
{
    w2_unpark();
    if (!s_booted || !settings_get()->wrist_off || !pmode_wrist_wake()) return false;
    view_reset(&s_vst);
    if (!s_view) { s_view = true; acc_rate(); }
    return true;
}

view_ev_t motion_view_poll(bool touched)
{
    if (!s_view || !s_booted) return VIEW_NONE;
    uint32_t seq = s_acc_seq;
    fifo_poll();
    if (s_acc_seq == seq) return VIEW_NONE;
    if (touched) s_face = face_learn(s_face, s_acc.z / 4);
    return view_step(&s_vst, face_z(s_face, s_acc.z / 4), esp_timer_get_time() / 1000);
}

void motion_view_end(void)
{
    if (!s_view) return;
    s_view = false;
    acc_rate();
    if (s_booted) {
        fifo_poll();
        det_arm(s_det_on);
        /* l'écran s'éteint : le détecteur principal doit vraiment être actif */
        for (int i = 0; i < 2 && (s_det_on & DET_MAIN) && !det_armed(); i++) {
            ESP_LOGW(TAG, "détecteur non actif, réarmé");
            det_arm(s_det_on);
        }
        if (s_isr) gpio_intr_enable(BOARD_SENSOR_INT);   /* au cas où un événement se serait perdu */
    }
    s_det_seen = 0;                             /* gestes faits écran allumé : oubliés */
}

/* ------------------------------------------------------------------ */
/* Page de test : tous les détecteurs, écran allumé                      */
/* ------------------------------------------------------------------ */
void motion_test(bool on)
{
    if (on == s_test || !s_booted) return;
    s_test = on;
    if (on) { memset(s_det_cnt, 0, sizeof s_det_cnt); s_irq_cnt = 0; }
    acc_rate();
    det_apply();
    det_arm(s_det_on);
    isr_setup(s_wrist || s_test);
    if (s_isr) gpio_intr_enable(BOARD_SENSOR_INT);
}

bool motion_test_read(motion_test_t *t)
{
    memset(t, 0, sizeof *t);
    if (!s_booted) return false;
    fifo_poll();
    memcpy(t->det, s_det_cnt, sizeof t->det);
    t->irq = s_irq_cnt;
    t->ok = s_cnt_ok;
    t->refused = s_cnt_no;
    t->x = s_acc.x / 4; t->y = s_acc.y / 4; t->z = s_acc.z / 4;
    t->off_irq = s_off_irq;
    t->off_det = s_off_det;
    t->bus = s_bus_err;
    t->armed = det_armed();
    bhy2_get_error_value(&t->err, &s_dev);
    return true;
}

void motion_tick(void)
{
    if (!s_booted) return;
    w2_unpark();
    uint32_t today = today_key();
    if (s_steps && today) rollover(today);
    if (s_steps && esp_timer_get_time() - s_save_us >= SAVE_PERIOD_US) {
        act_sync();
        if (s_base + sensor_steps() != s_saved || act_total() > s_act_saved + 60) save();
        else s_save_us = esp_timer_get_time();
    }
}

bool motion_ok(void) { return s_booted; }
bool motion_steps_on(void) { return s_steps; }

uint32_t motion_steps_today(void)
{
    int64_t now = esp_timer_get_time();
    if (s_cache_us >= 0 && now - s_cache_us < READ_CACHE_US) return s_cache;
    uint32_t today = today_key();
    if (s_steps && today) rollover(today);
    s_cache = s_base + sensor_steps();
    s_cache_us = now;
    return s_cache;
}

bool motion_activity_today(uint32_t sec[MACT_N])
{
    uint32_t today = today_key();
    if (s_steps && today) rollover(today);
    act_sync();
    for (int k = 0; k < MACT_N; k++) sec[k] = act_seconds(&s_act, k);
    return s_act_on;
}

void motion_history(uint32_t h[MOTION_HIST_DAYS])
{
    uint32_t today = today_key();
    if (s_steps && today) rollover(today);
    memcpy(h, s_hist, sizeof s_hist);
}

/* ------------------------------------------------------------------ */
/* Accéléromètre brut (apps) : capteur virtuel « accéléromètre corrigé » */
/* à 100 Hz (±8 g, 4096 = 1 g), rendu à l'échelle 1024 = 1 g.           */
/* ------------------------------------------------------------------ */
bool motion_accel_begin(void)
{
    if (s_raw) return true;
    s_raw = true;
    if (!s_booted) motion_apply();                         /* allume et charge le capteur */
    if (!s_booted) { s_raw = false; return false; }
    s_acc_new = false;
    acc_rate();
    return true;
}

bool motion_accel_read(int16_t *x, int16_t *y, int16_t *z)
{
    if (!s_raw || !s_booted) return false;
    fifo_poll();
    if (!s_acc_new) return false;
    *x = -s_acc.x / 4;                          /* repère des apps : X vers 9 h, Y vers 6 h */
    *y = -s_acc.y / 4;
    *z = s_acc.z / 4;
    return true;
}

void motion_accel_end(void)
{
    if (!s_raw) return;
    s_raw = false;
    acc_rate();
    motion_apply();                                         /* retour au réglage */
}
