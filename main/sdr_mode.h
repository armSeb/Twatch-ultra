/*
 * sdr_mode.h — démarrage « mode SDR » (app Spectre 2,4 GHz).
 *
 * La capture I/Q de l'ESP32-S3 passe par le mode « dump » de la radio Wi-Fi,
 * qui écrit dans un banc fixe de SRAM interne (0x3FCD0000–0x3FCE0000, 64 Ko).
 * Ce banc est donc réservé dès l'édition de liens ; en mode normal il est
 * rendu au tas au démarrage (aucune RAM perdue). Le mode SDR s'obtient par un
 * redémarrage : Bluetooth et Wi-Fi global jamais démarrés, banc gardé pour la
 * radio, app Spectre rouverte d'office. MeshCore (LoRa) continue de tourner.
 * En sortir redémarre en mode normal ; un plantage aussi (le drapeau est
 * consommé au démarrage).
 */
#pragma once
#include <stdbool.h>

#define SDR_DUMP_START 0x3fcd0000u
#define SDR_DUMP_END   0x3fce0000u

void sdr_mode_boot(void);              /* tout début d'app_main */
bool sdr_mode_active(void);
void sdr_mode_reboot(bool sdr, int app_idx);   /* app_idx : app à rouvrir, -1 = aucune */
