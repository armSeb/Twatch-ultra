/* sdr_mode.c — voir sdr_mode.h */
#include "sdr_mode.h"
#include <stdint.h>
#include "esp_attr.h"
#include "esp_system.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_heap_caps_init.h"
#include "heap_memory_layout.h"
#include "esp_ota_ops.h"
#include "boot_app.h"
#include "sdcard.h"
#include "meshcore/mc_port.h"

static const char *TAG = "sdr_mode";

/* banc 0x3FCD0000 de la SRAM1 : celui que le moteur « dump » de la radio
 * remplit (MAC_DUMP_USAGE = 4) */
SOC_RESERVE_MEMORY_REGION(SDR_DUMP_START, SDR_DUMP_END, twatch_rf_dump);

#define SDR_MAGIC 0x5D2B53A3u
static RTC_NOINIT_ATTR uint32_t s_req;
static bool s_active;

void sdr_mode_boot(void)
{
    s_active = s_req == SDR_MAGIC && esp_reset_reason() == ESP_RST_SW;
    s_req = 0;                                   /* un plantage ramène au mode normal */
    if (!s_active) {
        esp_err_t e = heap_caps_add_region(SDR_DUMP_START, SDR_DUMP_END);
        if (e != ESP_OK) ESP_LOGE(TAG, "banc SDR non rendu au tas : %s", esp_err_to_name(e));
    } else {
        ESP_LOGW(TAG, "mode SDR : Bluetooth et Wi-Fi global coupés, banc 0x%08x-0x%08x réservé à la radio",
                 (unsigned)SDR_DUMP_START, (unsigned)SDR_DUMP_END);
    }
}

bool sdr_mode_active(void) { return s_active; }

void sdr_mode_reboot(bool sdr, int app_idx)
{
    /* redémarrage voulu : une mise à jour encore « à l'essai » est validée */
    esp_ota_mark_app_valid_cancel_rollback();
    s_req = sdr ? SDR_MAGIC : 0;
    boot_app_set(app_idx);
    mc_stop();                                   /* sauve la file de l'app et l'historique MeshCore */
    sd_flush_wait(2000);
    esp_restart();
}
