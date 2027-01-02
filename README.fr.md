# twatch-ultra — firmware compagnon iPhone pour la LilyGo T-Watch Ultra

Français · **[English](README.md)**

Firmware écrit de zéro pour la **LilyGo T-Watch Ultra** (ESP32-S3, AMOLED 2,06" 410×502),
en **ESP-IDF 5.5** pur (sans Arduino), avec **LVGL 9** et **NimBLE**. La montre devient un
compagnon d'iPhone discret et endurant : notifications, appels, lecture en cours, heure
synchronisée, plus quelques apps et jeux.

C'est le portage de [twatch-idf](https://github.com/armSeb/twatch-idf) (T-Watch 2020 V1) sur
le matériel de l'Ultra. Les apps qui dépendaient d'un matériel absent de l'Ultra
(infrarouge) n'ont pas été reprises ; l'app SDR, elle, a été
refaite sur la radio Wi-Fi de l'ESP32-S3.

Priorités, dans l'ordre : **stabilité**, **autonomie**, **finition**.

![cadrans](docs/img/faces.png)
![thèmes](docs/img/themes-apps.png)
![écrans](docs/img/screens.png)
![lanceur, Chrono, Pas](docs/img/apps.png)
![MeshCore](docs/img/meshcore.png)

*(rendus PC de l'interface réelle avec des données factices, découpés selon les coins
arrondis de la dalle)*

> Projet indépendant, sans lien avec Apple Inc. ni LilyGo (Shenzhen Xinyuan Electronic
> Technology), qui ne l'approuvent ni ne le parrainent. Voir
> [Marques et avertissement](#marques-et-avertissement).

---

## Fonctionnalités

- **Notifications iPhone** (Apple Notification Center Service, aucune app à installer sur le
  téléphone) : liste triée, détail, actions iOS (*Effacer*, *Répondre*, *Accepter*/*Refuser*
  un appel), suppression synchronisée dans les deux sens, vibreur (pilote haptique DRV2605).
- **UTF-8 complet, émojis en couleur compris** : latin, vietnamien, cyrillique, grec,
  symboles, et 1 949 émojis en couleur ([Twemoji](https://github.com/jdecked/twemoji)) avec
  drapeaux, keycaps et séquences ZWJ (👩‍💻, 👨‍👩‍👧, 🏳️‍🌈…), dans les notifications, le bandeau,
  les appels et la lecture en cours.
- Écran d'**appel entrant**.
- **Lecture en cours** (Apple Media Service) : titre, artiste, progression, lecture/pause,
  précédent/suivant en grosses touches, et le volume en large barre qu'on touche ou qu'on
  glisse du doigt, avec n'importe quelle app audio iOS. Tant que la musique joue (ou est en
  pause depuis moins de 10 min), l'écran Lecture reste ouvert à l'extinction et revient
  directement au réveil ; le bouton y éteint l'écran au lieu de revenir au cadran.

  ![lecture en cours](docs/img/now-playing.png)
- **Heure et fuseau** (heure d'été comprise) depuis l'iPhone (Current Time Service) ; la RTC
  PCF85063 garde l'heure UTC.
- **Trois cadrans** : *Rétro* (cadran ivoire, aiguilles bleuies, batterie en réserve de
  marche, guichet de date, petite seconde), *Pub* (plein écran, qui épouse le bord arrondi de
  la dalle, vert bouteille et laiton, harpe, jauge FUEL, enseigne OPEN/CLOSED pour la liaison
  avec le téléphone) et *Numérique*.
- **Trois thèmes assortis** (*Réglages › Affichage*) : *Pub* (vert bouteille, laiton, crème),
  *Rétro* (brun chaud, acier bleui, crème) et *Digital* (noir et bleu). Un thème met aussi
  son cadran ; le choix *Cadran* juste dessous permet de mélanger. Fonds presque noirs
  partout : sur un AMOLED, un pixel noir ne consomme rien. Fonds en dégradé tramé (pas de
  bandes visibles malgré les 16 bits de la dalle), cartes à liseré et titres dans la police
  du thème.

  ![Réglages › Affichage dans les trois thèmes](docs/img/themes.png)
- **Apps** : *Chrono* (tours), *Minuteur* (sonne et vibre même écran éteint, puis se
  rouvre), *Lampe*, *Pas*, **Analyseur Wi-Fi**, **WebRX** (écoute de vos récepteurs
  OpenWebRX / OpenWebRX+ par Wi-Fi sur le haut-parleur — [guide](docs/fr/webrx.md)),
  **Radio** (webradios : MP3, AAC/HE-AAC, listes de lecture, titres —
  [guide](docs/fr/radio.md)), **Voix** (bouton BOOT, puis le nom d'une
  appli : elle s'ouvre ; noms appris avec votre voix, dans la langue de votre choix —
  [guide](docs/fr/voice.md)), **Talkie** (talkie-walkie 2,4 GHz en ESP-NOW, canaux 1 à 13,
  compatible avec celui d'atomic14 pour ESP32 — [guide](docs/fr/talkie.md)), **SDR** (spectre et
  waterfall de la bande 2,4 GHz, occupation des canaux Wi-Fi — [guide](docs/fr/sdr.md)), **Magnéto** (enregistre le micro sur la carte SD en WAV, même
  écran éteint, et relit — [guide](docs/fr/recorder.md)), **Modules** (musiques tracker .mod, .xm,
  .s3m et .it depuis la carte SD, avec visuels par canal, spectre et motif — [guide](docs/fr/modules.md)), **Tone** (tonalité d'accès aux relais), **Souris** (pavé
  tactile, télécommande de présentation et multimédia en Bluetooth —
  [guide](docs/fr/mouse.md)). Une app ouverte reste en place : l'écran s'éteint dessus et s'y
  rallume. Un petit cadre permet d'en ajouter une en un seul fichier.

  ![Talkie : écoute, émission, réception](docs/img/talkie.png)
  ![SDR : bande 2,4 GHz, zoom sur un canal, occupation des canaux](docs/img/sdr.png)
- **Púca**, animal virtuel en 3D tiré du folklore irlandais, avec course, quêtes et garde-robe —
  [guide](docs/fr/puca.md).
- **Démo « Tír na nÓg »**, une intro façon démoscène de 2 minutes calculée sur la montre —
  [guide](docs/fr/demo.md).
- **Envol**, un jeu de vol plein écran au-dessus d'un paysage irlandais inventé : on penche le
  poignet pour traverser des anneaux d'or — [guide](docs/fr/flight.md).
- **Lever le poignet**, **compteur de pas** et **activité** (marche, course, vélo, véhicule), calculés dans le capteur intelligent BHI260AP
  (firmware Bosch chargé au démarrage) : l'ESP32 ne fait rien pendant que vous marchez. Tout
  désactivé, le rail du capteur est coupé. **Baisser le poignet** ou retourner la montre éteint l'écran.
- **Les notifications ne vous sortent jamais d'une app ou d'un menu** : elles arrivent en
  bandeau par-dessus.
- **Centre de contrôle**, tiré du haut de l'écran **depuis n'importe quelle app ou menu** :
  Bluetooth, Wi-Fi, **Ne pas déranger**, **Silencieux**, lampe, lecture en cours,
  **MeshCore** (avec le nombre de non lus), batterie, réglages, et deux grands curseurs pour la
  luminosité et le **volume général**.
- **Interface en français ou en anglais**, changée instantanément sans redémarrage.
- **Mises à jour par Wi-Fi** : depuis l'iPhone ou un ordinateur (la montre devient point
  d'accès), depuis le serveur web, ou directement depuis la dernière release GitHub. Deux slots
  de firmware avec retour automatique, et **retour à la version précédente** depuis la
  montre.
- Appairage sécurisé (LE Secure Connections + code à 6 chiffres), reconnexion automatique.
- **Écran Énergie** : jauge de l'AXP2101, consommation moyenne estimée, décharge précédente,
  part du temps écran allumé.
- **Modes d'énergie** *Normal*, *Éco* et *Nuit*, choisis d'un toucher sur la tuile batterie du
  centre de contrôle ou dans *Réglages › Modes d'énergie* — [détails](#modes-dénergie).
- **Carte SD** branchée à chaud : historique MeshCore, journaux, cartes, musiques et
  enregistrements. Éjection propre, partage avec le PC par l'USB, et **réparation** d'une carte
  devenue illisible — [détails](#carte-sd).
- **MeshCore** sur la radio LoRa (SX1262), préréglage EU/UK Narrow par défaut. L'appli
  MeshCore officielle de l'iPhone se connecte en Bluetooth comme compagnon et règle la radio ;
  la montre affiche les derniers messages, emoji compris, et un message lu sur la montre est
  quand même transmis à l'appli. Vibration à part et carte à l'allumage pour un message privé
  ou une mention ; toucher un message ouvre sa fiche (sauts, signal, région) avec **Répondre**.
  Antenne intégrée ou externe — [guide](docs/fr/meshcore.md).
- **GPS** (GNSS u-blox M10) : fix, position, satellites par constellation et signal, position
  dans les annonces MeshCore (désactivable). Coupé, il ne consomme rien — [guide](docs/fr/gps.md).
- **Cartes** : tuiles OpenStreetMap hors ligne sur la carte SD (format MCLite / T-Deck), position
  et cap du GPS, nœuds MeshCore positionnés, déplacement, pincement et double toucher pour
  zoomer — [guide](docs/fr/maps.md).
- **Réglages** par section : affichage (thème, cadran), alertes, mouvement, Bluetooth, **Wi-Fi** (marche,
  choix du réseau, puissance d'émission 8 à 20 dBm, coupure sous 30 %), **MeshCore**
  (activation, antenne, serveur TCP), carte SD, **serveur web**, modes d'énergie, batterie, mise à jour.
- **Wi-Fi global** (centre de contrôle et réglages, jusqu'à 5 réseaux), partagé avec les apps,
  à côté du Bluetooth. **Serveur web** protégé par mot de passe : réglages, mise à jour sans
  couper le Bluetooth, fichiers de la carte SD. **MeshCore en TCP** (port 5000) pour l'app ou
  meshterm — [guide](docs/fr/wifi.md).
- Tous les périphériques que le firmware n'utilise pas (GNSS, NFC, LoRa, carte SD, ampli du
  haut-parleur) ont leur rail d'alimentation coupé.

---

## Gestes

| Où | Geste / bouton | Action |
|---|---|---|
| Cadran | glisser ↑ | Notifications (fermer : ↓ ou →) |
| Cadran | glisser ↓ | Centre de contrôle (fermer : ↑ ou bouton) |
| Partout ailleurs | tirer depuis le bord haut | Centre de contrôle par-dessus l'écran ou l'app, qui continue |
| Cadran | glisser ← | Apps et réglages |
| Ailleurs | glisser → ou « ‹ » | Retour d'où l'on vient |
| Écran éteint | double tape | Réveil |
| Écran éteint | lever / tourner le poignet | Réveil, si *Lever le poignet* est activé |
| Écran allumé | baisser le poignet, retourner la montre | Éteint l'écran ; retournée, coupe aussi le minuteur ou un appel qui vibre |
| Bouton, écran éteint | appui court | Réveil |
| Bouton, hors du cadran | appui court | Retour au cadran (dans WebRX ou Radio en écoute : écran éteint, l'écoute continue) |
| Bouton, sur le cadran | appui court | Écran éteint |
| Bouton BOOT (bas gauche) | appui | **Voix** : dire le nom d'une appli pour l'ouvrir ([guide](docs/fr/voice.md)) ; dans **Talkie** : maintenir pour parler |

**Ne pas déranger** : les notifications ne vibrent pas, n'allument pas l'écran et attendent
dans la liste ; les appels sonnent toujours. Une lune s'affiche sur le cadran.

### Centre de contrôle et volume

![centre de contrôle](docs/img/control-fr.png)

- **L'ouvrir** : sur le cadran, glisser vers le bas n'importe où. Partout ailleurs (apps,
  jeux, menus), poser le doigt **tout en haut de l'écran** (bande d'environ 1 cm) et tirer
  vers le bas d'au moins 1,5 cm. Un toucher ou un petit glissé dans cette bande reste à
  l'app ; un glissé qui part plus bas aussi.
- **Le refermer** : le repousser vers le haut (glisser ↑, n'importe où, même en partant d'un
  curseur : sa valeur ne bouge pas), ou appui court sur le bouton. On retrouve l'app telle
  qu'on l'a laissée : la radio et WebRX continuent de jouer pendant qu'on règle le volume.
  Seule exception, une partie d'*Envol* en cours revient à l'écran titre.
- **Wi-Fi** : un toucher ouvre le choix **Coupé / Client / Point d'accès** (trois gros
  boutons, l'état en dessous : réseau et adresse, ou nom et mot de passe du point d'accès).
  La tuile affiche le réseau. Appui long, ou la roue dentée du choix = réglages Wi-Fi.
- **MeshCore** : un toucher ouvre l'app MeshCore ; appui long = allume ou coupe MeshCore
  (tuile bleue quand il tourne). Une pastille rouge donne le nombre de messages non lus.
- **Batterie** : niveau en pourcentage (éclair vert en charge) ; un toucher ouvre le choix du
  **mode d'énergie** (Normal, Économie, Nuit), un appui long l'écran Énergie. **Réglages**
  ouvre les réglages de la montre.
- **Lecture**, **Réglages**, **Batterie**, **MeshCore** et **Lampe** quittent l'app d'où l'on
  vient (l'écoute radio s'arrête), comme le retour habituel.
- **Luminosité** et **volume** : deux grands curseurs, comme dans Lecture. On touche le niveau
  voulu ou on glisse le doigt ; la valeur s'affiche dedans.
- **Volume général** : il s'applique à tous les sons de la montre,
  bips, alarme du minuteur, Púca, musique des jeux, Radio et WebRX, avec un petit bip
  témoin quand on lève le doigt. Le volume propre à Radio et WebRX règle leur niveau *à l'intérieur* du volume
  général. 100 % correspond aux niveaux d'avant ce réglage ; l'ampli n'a pas de gain
  réglable, tout se fait en logiciel. Seule exception : la tonalité de l'app *Tone*, émise
  à la demande pour ouvrir un relais, garde son niveau fixe.
- **Silencieux** : plus aucun son (l'ampli reste coupé), les vibrations restent. Une
  cloche barrée s'affiche sur le cadran numérique. Toucher le curseur de volume rallume le son.

---

## Modes d'énergie

![Réglages › Modes d'énergie](docs/img/power-modes.png)

| Mode | Ce qui change |
|---|---|
| **Normal** | rien : tous vos réglages s'appliquent |
| **Éco** | luminosité plafonnée à 40 %, réveil par double tap coupé, Wi-Fi et GPS coupés en entrant (on peut les rallumer) |
| **Nuit** | Éco, plus Bluetooth et lever du poignet coupés ; MeshCore aussi, sauf si *MeshCore la nuit* est coché |

- **Nuit automatique** (activée par défaut, de 23 h à 7 h) : dans la plage horaire, montre
  posée à plat et immobile, écran éteint depuis 10 min. La nuit finit à la fin de la plage, ou
  quand on rallume l'écran avec la montre au poignet (plus à plat). Jamais tant que l'app
  MeshCore de l'iPhone est connectée.
- **Économie auto** : sous 20 %, sur batterie, jusqu'à la recharge.
- Un mode ne modifie jamais vos réglages (sauf Wi-Fi et GPS, coupés comme sous 30 %) : tout
  revient en le quittant. En Nuit, aucune vibration pour MeshCore.

## Carte SD

![Réglages › Carte SD, carte illisible](docs/img/sd-repair.png)

- **Insertion et retrait à chaud** : la carte est montée dès son insertion. *Réglages › Carte
  SD* affiche l'espace libre et **Éjecter la carte** : la montre finit ses écritures avant de
  couper la carte.
- **Partage avec le PC** : montre branchée en USB, la carte apparaît comme une clé USB (la
  console USB est coupée pendant ce temps) ; l'éjecter sur le PC la rend à la montre.
- **Carte illisible** : la montre vibre et propose **Réparer**. Elle cherche la partition FAT
  dont la table a été perdue et réécrit seulement le secteur de démarrage, sans rien effacer.
  Si aucune partition n'est retrouvée, elle propose de **formater** (tout est effacé, avec
  confirmation).

---

## Prise en main

### 1. Flasher une fois par USB

Téléchargez `twatch-ultra-full.bin` depuis la page [Releases](../../releases), puis :

```bash
esptool.py --chip esp32s3 -b 921600 write_flash 0x0 twatch-ultra-full.bin
```

Cela efface tout (appairages compris). Les mises à jour suivantes passent par le Wi-Fi.

### 2. Appairer l'iPhone

1. Montre : glisser ← → *Réglages* → *Bluetooth* → **Appairer un iPhone**.
2. iPhone : *Réglages › Bluetooth* → **T-Watch-Ultra**.
3. Saisir sur l'iPhone le **code à 6 chiffres affiché par la montre**.
4. Accepter *Autoriser les notifications*.

### 3. Mettre à jour par Wi-Fi (sans câble)

1. Montre : *Réglages › Mise à jour › Mise à jour locale*. Le Bluetooth se coupe ; la montre crée le
   réseau Wi-Fi **twatch-ultra-OTA** et affiche son mot de passe et l'adresse à ouvrir.
2. iPhone ou ordinateur : rejoindre ce réseau, ouvrir **http://192.168.4.1**, choisir
   `twatch-ultra-app.bin`, *Envoyer*.
3. La montre vérifie l'image (nom du projet, SHA-256), l'active et redémarre.

![Réglages › Mise à jour](docs/img/update-fr.png)

Ou directement depuis GitHub, par le Wi-Fi de la maison (réseaux connus), Bluetooth et MeshCore
actifs : *Réglages › Mise à jour › Chercher sur GitHub*, puis **Installer la x.y.z** si la
dernière release est plus récente. La montre télécharge `twatch-ultra-app.bin` de la release en
HTTPS, avec les mêmes vérifications.

L'image est écrite dans l'autre slot (`ota_0`/`ota_1`, 5 Mo chacun) : le firmware en cours
reste intact jusqu'au bout. Une nouvelle image est « à l'essai » au premier démarrage : si
elle plante dans les 30 s, le bootloader revient à la précédente. *Réglages › Mise à jour ›
Revenir à x.y.z* relance la version précédente sur demande.

Plus de détails : [compilation, flashage et tests](docs/fr/building.md).

---

## Documentation

| | Français | English |
|---|---|---|
| Compilation, flashage, tests | [docs/fr/building.md](docs/fr/building.md) | [docs/en/building.md](docs/en/building.md) |
| Architecture, énergie | [docs/fr/architecture.md](docs/fr/architecture.md) | [docs/en/architecture.md](docs/en/architecture.md) |
| Notes matérielles (broches, rails, écran) | [docs/fr/hardware.md](docs/fr/hardware.md) | [docs/en/hardware.md](docs/en/hardware.md) |
| MeshCore (messages LoRa) | [docs/fr/meshcore.md](docs/fr/meshcore.md) | [docs/en/meshcore.md](docs/en/meshcore.md) |
| GPS | [docs/fr/gps.md](docs/fr/gps.md) | [docs/en/gps.md](docs/en/gps.md) |
| Cartes | [docs/fr/maps.md](docs/fr/maps.md) | [docs/en/maps.md](docs/en/maps.md) |
| Cartes hors ligne (outil PC) | [docs/fr/tiles.md](docs/fr/tiles.md) | [docs/en/tiles.md](docs/en/tiles.md) |
| Wi-Fi, serveur web, MeshCore en TCP | [docs/fr/wifi.md](docs/fr/wifi.md) | [docs/en/wifi.md](docs/en/wifi.md) |
| WebRX (client OpenWebRX) | [docs/fr/webrx.md](docs/fr/webrx.md) | [docs/en/webrx.md](docs/en/webrx.md) |
| Radio (webradios) | [docs/fr/radio.md](docs/fr/radio.md) | [docs/en/radio.md](docs/en/radio.md) |
| Magnéto (enregistreur) | [docs/fr/recorder.md](docs/fr/recorder.md) | [docs/en/recorder.md](docs/en/recorder.md) |
| Voix (lancer une appli par son nom) | [docs/fr/voice.md](docs/fr/voice.md) | [docs/en/voice.md](docs/en/voice.md) |
| Talkie (talkie-walkie 2,4 GHz) | [docs/fr/talkie.md](docs/fr/talkie.md) | [docs/en/talkie.md](docs/en/talkie.md) |
| SDR (spectre 2,4 GHz) | [docs/fr/sdr.md](docs/fr/sdr.md) | [docs/en/sdr.md](docs/en/sdr.md) |
| Modules (lecteur de musiques tracker) | [docs/fr/modules.md](docs/fr/modules.md) | [docs/en/modules.md](docs/en/modules.md) |
| Púca (animal virtuel) | [docs/fr/puca.md](docs/fr/puca.md) | [docs/en/puca.md](docs/en/puca.md) |
| Démo « Tír na nÓg » | [docs/fr/demo.md](docs/fr/demo.md) | [docs/en/demo.md](docs/en/demo.md) |
| Envol (jeu de vol) | [docs/fr/flight.md](docs/fr/flight.md) | [docs/en/flight.md](docs/en/flight.md) |
| Souris (pavé tactile Bluetooth) | [docs/fr/mouse.md](docs/fr/mouse.md) | [docs/en/mouse.md](docs/en/mouse.md) |
| Écrire une app, traduire | [docs/fr/apps-and-i18n.md](docs/fr/apps-and-i18n.md) | [docs/en/apps-and-i18n.md](docs/en/apps-and-i18n.md) |
| Changements | [CHANGELOG.md](CHANGELOG.md) | |
| Contribuer | [CONTRIBUTING.md](CONTRIBUTING.md) | |

---

## Licence

Code source du firmware : **MIT** (voir [LICENSE](LICENSE)).

Les images d'émojis de `assets/emoji.bin` viennent de Twemoji (© Twitter / X et
contributeurs), sous **CC BY 4.0**. Les décodeurs Helix MP3 et AAC de
[`components/helix_mp3/`](components/helix_mp3/) et
[`components/helix_aac/`](components/helix_aac/) restent sous **RPSL** / **RCSL** de
RealNetworks. Le pilote et le firmware Bosch du BHI260AP dans
[`components/bhy2/`](components/bhy2/) sont sous BSD-3-Clause.

Composants tiers et licences : [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Remerciements

- [ESP-IDF](https://github.com/espressif/esp-idf) (Espressif), [Apache NimBLE](https://github.com/apache/mynewt-nimble),
  [LVGL](https://github.com/lvgl/lvgl) et [lv_font_conv](https://github.com/lvgl/lv_font_conv).
- Police [Montserrat](https://github.com/JulietaUla/Montserrat) de Julieta Ulanovsky,
  polices [DejaVu](https://dejavu-fonts.github.io/), icônes
  [Font Awesome Free](https://fontawesome.com), émojis
  [Twemoji](https://github.com/jdecked/twemoji).
- [LilyGoLib](https://github.com/Xinyuan-LilyGO/LilyGoLib), [SensorLib](https://github.com/lewisxhe/SensorLib)
  et [XPowersLib](https://github.com/lewisxhe/XPowersLib) (Lewis He, LilyGo) : brochage,
  registres et séquences d'initialisation pris comme référence.
- [MeshCore](https://github.com/meshcore-dev/MeshCore) (Scott Powell / rippleradios.com), firmware compagnon v1.19.0.
- [esp32-walkie-talkie](https://github.com/atomic14/esp32-walkie-talkie) (atomic14) : format des
  paquets du Talkie. [ESPARGOS](https://github.com/ESPARGOS) et esp-sdr : registres de capture I/Q
  de l'ESP32-S3 pour la SDR. Aucun code repris.
- API Bosch Sensortec BHI2xy et firmware du BHI260AP.
- Décodeurs Helix MP3 et AAC en virgule fixe (RealNetworks, projet Helix DNA), tels
  qu'empaquetés par [ESP8266Audio](https://github.com/earlephilhower/ESP8266Audio)
  (Earle F. Philhower III).
- Spécifications publiques *ANCS*, *AMS* et *Accessory Design Guidelines* d'Apple.

## Marques et avertissement

iPhone, iOS et Apple Watch sont des marques d'Apple Inc. T-Watch et LilyGo sont des marques
de leurs propriétaires respectifs. Elles ne sont citées que pour décrire la compatibilité et
l'origine ; ce projet est indépendant, sans lien avec elles, ni approuvé ni parrainé. Ce
n'est pas un accessoire MFi (« Made for iPhone »).

Le logiciel est fourni « tel quel », sans garantie (voir [LICENSE](LICENSE)). Flasher un
firmware et manipuler des batteries lithium se fait à vos risques.
