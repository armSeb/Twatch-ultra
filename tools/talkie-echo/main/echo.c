/*
 * talkie-echo — répéteur « écho » ESP-NOW pour tester le Talkie de la montre
 * avec un seul appareil (ESP32-C3 ou n'importe quel ESP32, sans micro ni HP).
 *
 * Il enregistre les paquets reçus au format du Talkie (atomic14 : diffusion,
 * PCM 8 bits 16 kHz, 250 octets par paquet) et les rediffuse au même rythme
 * 1 s après la fin de la parole : on parle, on relâche, on s'entend.
 * 12 s au plus par passage.
 *
 * Canal : 1 par défaut. Un appui sur le bouton BOOT (GPIO9 sur C3, GPIO0 sur S3) passe
 * au canal suivant (1..13), retenu en NVS. Le journal série (USB) dit tout.
 */
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_wifi.h"
#include "esp_now.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "driver/gpio.h"

#define PKT       250
#define MAX_PKTS  768                    /* 768 × 15,6 ms = 12 s */
#define SILENCE_US 1000000               /* fin de parole : 1 s sans paquet */
#if CONFIG_IDF_TARGET_ESP32C3
#define BTN       GPIO_NUM_9             /* BOOT sur l'ESP32-C3 */
#else
#define BTN       GPIO_NUM_0             /* BOOT sur l'ESP32 et l'ESP32-S3 */
#endif

static const char *TAG = "echo";
static const uint8_t BCAST[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

static uint8_t s_buf[MAX_PKTS][PKT];
static uint8_t s_len[MAX_PKTS];
static volatile int s_n;
static volatile int64_t s_last_us;
static volatile bool s_playing;
static volatile int s_rssi_min = 0, s_rssi_max = -127;
static uint8_t s_ch = 1;

static void recv_cb(const esp_now_recv_info_t *info, const uint8_t *data, int len)
{
    if (s_playing || len <= 0 || len > PKT) return;
    int n = s_n;
    if (n >= MAX_PKTS) { s_last_us = esp_timer_get_time(); return; }
    memcpy(s_buf[n], data, len);
    s_len[n] = (uint8_t)len;
    if (info && info->rx_ctrl) {
        int r = info->rx_ctrl->rssi;
        if (r < s_rssi_min) s_rssi_min = r;
        if (r > s_rssi_max) s_rssi_max = r;
    }
    s_n = n + 1;
    s_last_us = esp_timer_get_time();
}

static void set_channel(uint8_t ch)
{
    s_ch = ch;
    esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE);
    nvs_handle_t h;
    if (nvs_open("echo", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "ch", ch);
        nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGI(TAG, "canal %u (%u MHz)", ch, 2407 + 5 * ch);
}

static void replay(void)
{
    int n = s_n;
    s_playing = true;
    ESP_LOGI(TAG, "reçu %d paquets (%.1f s, %d..%d dBm) : je les renvoie",
             n, n * PKT / 16000.0f, s_rssi_max, s_rssi_min);
    int64_t t0 = esp_timer_get_time();
    int sent = 0;
    for (int i = 0; i < n; i++) {
        int64_t due = t0 + (int64_t)i * PKT * 1000000 / 16000;
        int64_t wait = due - esp_timer_get_time();
        if (wait > 1000) vTaskDelay(pdMS_TO_TICKS(wait / 1000) > 0 ? pdMS_TO_TICKS(wait / 1000) : 1);
        esp_err_t e = esp_now_send(BCAST, s_buf[i], s_len[i]);
        if (e == ESP_ERR_ESPNOW_NO_MEM) { vTaskDelay(1); e = esp_now_send(BCAST, s_buf[i], s_len[i]); }
        if (e == ESP_OK) sent++;
    }
    vTaskDelay(pdMS_TO_TICKS(100));
    ESP_LOGI(TAG, "renvoyé %d/%d paquets", sent, n);
    s_n = 0;
    s_rssi_min = 0;
    s_rssi_max = -127;
    s_playing = false;
}

void app_main(void)
{
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }
    nvs_handle_t h;
    if (nvs_open("echo", NVS_READONLY, &h) == ESP_OK) {
        uint8_t c;
        if (nvs_get_u8(h, "ch", &c) == ESP_OK && c >= 1 && c <= 13) s_ch = c;
        nvs_close(h);
    }
    esp_netif_init();
    esp_event_loop_create_default();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_wifi_set_mode(WIFI_MODE_STA);
    ESP_ERROR_CHECK(esp_wifi_start());
    esp_wifi_set_ps(WIFI_PS_NONE);
    ESP_ERROR_CHECK(esp_now_init());
    esp_now_register_recv_cb(recv_cb);
    esp_now_peer_info_t p = { 0 };
    memcpy(p.peer_addr, BCAST, 6);
    p.ifidx = WIFI_IF_STA;
    esp_now_add_peer(&p);
    set_channel(s_ch);

    gpio_config_t io = { .pin_bit_mask = 1ULL << BTN, .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE };
    gpio_config(&io);
    ESP_LOGI(TAG, "écho prêt : parle sur la montre, relâche, elle te répond 1 s après. BOOT = canal suivant");

    bool was_down = false;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(20));
        bool down = gpio_get_level(BTN) == 0;
        if (down && !was_down && !s_playing) set_channel(s_ch % 13 + 1);
        was_down = down;
        if (s_n > 0 && esp_timer_get_time() - s_last_us > SILENCE_US) replay();
    }
}
