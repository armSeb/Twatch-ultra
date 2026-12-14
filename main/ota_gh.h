/*
 * ota_gh.h — mise à jour depuis la dernière release GitHub.
 *
 * Par le Wi-Fi de la maison (réseaux connus), sans couper le Bluetooth :
 * la montre lit https://api.github.com/repos/armSeb/Twatch-ultra/releases/latest,
 * compare le tag (vX.Y.Z) à sa version, puis, à la demande, télécharge
 * twatch-ultra-app.bin en HTTPS directement dans l'emplacement OTA libre
 * (mêmes vérifications et même retour arrière que la mise à jour locale).
 * MeshCore continue de recevoir pendant ce temps.
 *
 * Tâche app uniquement. Résultats postés en EV_OTA (OTA_EV_GH_*, progression
 * 0..100, OTA_EV_DONE, OTA_EV_ERR_*), puis OTA_EV_GH_END.
 */
#pragma once
#include <stdbool.h>

const char *ota_gh_check(void);     /* NULL si lancé, sinon raison du refus */
const char *ota_gh_install(void);   /* après OTA_EV_GH_NEW */
void        ota_gh_cancel(void);
void        ota_gh_end(void);       /* sur OTA_EV_GH_END : rend le Wi-Fi */
bool        ota_gh_busy(void);
const char *ota_gh_latest(void);    /* version trouvée (« 0.11.0 »), "" sinon */
const char *ota_gh_error(void);     /* détail du dernier échec, N_() ou "" */
