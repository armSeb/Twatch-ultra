/*
 * ota.h — mise à jour du firmware par Wi-Fi, sans câble.
 *
 * La montre coupe le Bluetooth, ouvre son propre point d'accès WPA2
 * (« T-Watch-MAJ », mot de passe fixe affiché à l'écran) et sert une page web
 * sur http://192.168.4.1 pour envoyer le fichier twatch-ultra-app.bin.
 *
 * Sécurité :
 *  - l'image est écrite dans l'autre emplacement (ota_0 / ota_1) ; l'actuel
 *    n'est jamais touché tant que la nouvelle n'est pas complète et vérifiée
 *    (en-tête ESP32, nom de projet « twatch », empreinte SHA-256) ;
 *  - au premier démarrage, la nouvelle image est « en attente » : si elle
 *    plante avant d'avoir tourné 30 s, le bootloader revient à l'ancienne ;
 *  - refus sous 30 % de batterie hors USB, abandon après 5 min sans envoi.
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "esp_http_server.h"

/* codes EV_OTA (champ a) */
#define OTA_EV_PROGRESS_MAX 100   /* 0..100 : pourcentage reçu */
#define OTA_EV_CLIENT       200   /* un appareil s'est connecté au point d'accès */
#define OTA_EV_DONE         300   /* image vérifiée, démarrage programmé */
#define OTA_EV_SAVED        400   /* réglages WebRX enregistrés */
#define OTA_EV_ERR_IMAGE    (-1)  /* pas un firmware T-Watch / image corrompue */
#define OTA_EV_ERR_WRITE    (-2)  /* erreur d'écriture flash */
#define OTA_EV_ERR_SIZE     (-3)  /* trop gros pour l'emplacement */
#define OTA_EV_ERR_NET      (-4)  /* transfert interrompu */
#define OTA_EV_TIMEOUT      (-5)  /* 5 min sans envoi : abandon */
/* mise à jour depuis GitHub (ota_gh.c) */
#define OTA_EV_GH_NEW       500   /* version plus récente trouvée : ota_gh_latest() */
#define OTA_EV_GH_UPTODATE  501   /* déjà la dernière version */
#define OTA_EV_GH_END       502   /* tâche terminée : Wi-Fi rendu (tâche app) */
#define OTA_EV_GH_DL        503   /* téléchargement lancé */
#define OTA_EV_ERR_BUSY     (-6)  /* une autre mise à jour est en cours */
#define OTA_EV_ERR_BATT     (-7)  /* batterie sous 15 % hors USB */
#define OTA_EV_ERR_WIFI     (-8)  /* pas de Wi-Fi : ota_gh_error() */
#define OTA_EV_ERR_GH       (-9)  /* GitHub injoignable ou release sans binaire */

void        ota_boot_check(void);          /* au démarrage : état de l'image courante */
void        ota_tick(void);                /* tâche app, périodique : validation après 30 s */
bool        ota_rolled_back(void);         /* l'image précédente avait échoué */

/* depuis la tâche app (UI) */
/* page servie sur http://192.168.4.1 (avant ota_start) ; l'autre reste
 * accessible par un lien */
enum { OTA_PAGE_UPDATE = 0, OTA_PAGE_WEBRX = 1 };
int ota_get_page(void);
void        ota_set_page(int page);
const char *ota_start(void);               /* NULL si démarré, sinon raison du refus */
void        ota_cancel(void);              /* abandon : redémarrage propre */
bool        ota_active(void);
const char *ota_ssid(void);
const char *ota_password(void);
const char *ota_new_version(void);         /* version de l'image reçue (après OTA_EV_DONE) */
bool        ota_installed(void);           /* image activée, redémarrage imminent */
void        ota_reboot_now(void);
const char *ota_other_version(void);       /* version de l'autre emplacement, NULL si inutilisable */
const char *ota_boot_other(void);          /* y revenir (redémarre) ; sinon raison de l'échec */

/* ---- serveur web de la montre (websrv.c), tâche httpd ----
 * Image reçue dans le corps de la requête (POST) : mêmes vérifications que
 * par le point d'accès. web = true : refus sous 30 % de batterie hors USB. */
esp_err_t   ota_http_update(httpd_req_t *r, bool web);
void        ota_http_abort(void);          /* arrêt du serveur : la réception en cours s'arrête */
bool        ota_web_receiving(void);       /* une image arrive par le serveur web */
/* page « Wi-Fi, WebRX et radios » et son enregistrement (sans redémarrage) */
esp_err_t   ota_webrx_page(httpd_req_t *r);
esp_err_t   ota_webrx_save(httpd_req_t *r);

/* ---- image téléchargée par la montre (ota_gh.c) : n'importe quelle tâche,
 * même à pile en PSRAM (l'écriture passe par la tâche flash interne).
 * Mêmes vérifications que ci-dessus. Codes : 0 ou OTA_EV_ERR_*. Le premier
 * bloc écrit doit contenir l'en-tête (au moins 512 octets). */
int         ota_img_begin(size_t total);   /* verrou, batterie, taille */
int         ota_img_write(const void *buf, size_t n);   /* poste la progression */
int         ota_img_end(void);             /* SHA-256 puis activation */
void        ota_img_abort(void);
