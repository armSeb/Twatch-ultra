/* Types et constantes Wi-Fi, ESP-NOW et I2S utilisés par l'analyseur et le Talkie (captures sur PC). */
#pragma once
typedef const char *esp_event_base_t; typedef void *esp_event_handler_instance_t;
#define WIFI_EVENT "wifi"
#define WIFI_EVENT_SCAN_DONE 1
enum { WIFI_AUTH_OPEN, WIFI_AUTH_WEP, WIFI_AUTH_WPA_PSK, WIFI_AUTH_WPA2_PSK, WIFI_AUTH_WPA_WPA2_PSK, WIFI_AUTH_WPA2_ENTERPRISE,
       WIFI_AUTH_WPA3_PSK, WIFI_AUTH_WPA2_WPA3_PSK, WIFI_AUTH_WAPI_PSK, WIFI_AUTH_OWE, WIFI_AUTH_WPA3_ENT_192, WIFI_AUTH_DPP,
       WIFI_AUTH_WPA3_ENTERPRISE, WIFI_AUTH_WPA2_WPA3_ENTERPRISE, WIFI_AUTH_WPA_ENTERPRISE };
enum { WIFI_CIPHER_TYPE_NONE, WIFI_CIPHER_TYPE_WEP40, WIFI_CIPHER_TYPE_WEP104, WIFI_CIPHER_TYPE_TKIP, WIFI_CIPHER_TYPE_CCMP,
       WIFI_CIPHER_TYPE_TKIP_CCMP, WIFI_CIPHER_TYPE_GCMP, WIFI_CIPHER_TYPE_GCMP256, WIFI_CIPHER_TYPE_SMS4 };
enum { WIFI_BW_HT20 = 1, WIFI_BW_HT40 };
typedef enum { WIFI_SECOND_CHAN_NONE, WIFI_SECOND_CHAN_ABOVE, WIFI_SECOND_CHAN_BELOW } wifi_second_chan_t;
enum { WIFI_SCAN_TYPE_ACTIVE };
typedef struct { bool show_hidden; int scan_type; struct { struct { int min, max; } active; } scan_time; } wifi_scan_config_t;
typedef struct { uint8_t bssid[6], ssid[33], primary; int second; int8_t rssi; int authmode, pairwise_cipher, group_cipher, bandwidth;
                 unsigned phy_11b:1, phy_11g:1, phy_11n:1, phy_11ax:1, phy_lr:1, wps:1;
                 struct { char cc[3]; uint8_t schan, nchan; } country; } wifi_ap_record_t;
enum { WIFI_IF_STA };
#define ESP_ERR_ESPNOW_NO_MEM 0x3067
typedef struct { uint8_t peer_addr[6]; int ifidx; } esp_now_peer_info_t;
typedef struct { struct { int rssi; } *rx_ctrl; } esp_now_recv_info_t;
enum { ESP_COEX_PREFER_WIFI, ESP_COEX_PREFER_BALANCE };
typedef void *i2s_chan_handle_t;
typedef struct { int dma_desc_num, dma_frame_num; } i2s_chan_config_t;
typedef struct { int dn_sample_mode; } i2s_clk_t;
typedef struct { i2s_clk_t clk_cfg; int slot_cfg; struct { int clk, din; } gpio_cfg; } i2s_pdm_rx_config_t;
#define I2S_CHANNEL_DEFAULT_CONFIG(a, b) { 0, 0 }
#define I2S_PDM_RX_CLK_DEFAULT_CONFIG(r) { 0 }
#define I2S_PDM_RX_SLOT_DEFAULT_CONFIG(a, b) 0
#define I2S_PDM_DSR_16S 1
#define GPIO_NUM_0 0
#define GPIO_NUM_17 17
#define GPIO_NUM_18 18
enum { GPIO_FLOATING, GPIO_MODE_DISABLE, GPIO_PULLDOWN_ONLY };
