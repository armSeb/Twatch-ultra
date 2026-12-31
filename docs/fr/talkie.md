# Talkie : talkie-walkie 2,4 GHz

**Français** · [English](../en/talkie.md)

L'app **Talkie** transforme la montre en talkie-walkie sur la radio Wi-Fi 2,4 GHz, sans box
ni appairage. À l'ouverture elle **écoute** ; tant qu'on maintient **Parler** (ou le bouton
**BOOT**, même écran éteint), elle émet la voix du micro.

![Talkie : écoute, émission, réception](../img/talkie.png)

- **Canal** : − / + choisit le canal Wi-Fi 1 à 13 (retenu). Les deux appareils doivent être
  sur le même canal.
- **État** : *Écoute*, *Réception* (en vert, avec le signal en dBm) ou *Émission* (en rouge).
- **Parler** : le doigt peut glisser hors du bouton sans couper ; l'émission s'arrête environ
  0,4 s après l'avoir levé. Parler à 10 ou 20 cm de la montre : le gain du micro s'adapte tout
  seul.
- Écran éteint, l'écoute continue ; le bouton du haut éteint l'écran au lieu de quitter.
  Quitter l'app coupe tout.

## Compatibilité

La radio Wi-Fi n'émet que des paquets numériques : pas de FM analogique, la voix est
numérisée et envoyée par **ESP-NOW** (paquets diffusés à tous). Le format est celui du
talkie ESP-NOW d'atomic14 ([esp32-walkie-talkie](https://github.com/atomic14/esp32-walkie-talkie)),
le plus répandu : PCM 8 bits à 16 kHz, paquets de 250 octets sans en-tête, canal 1 par
défaut. Une autre montre Ultra, ou tout ESP32 qui fait tourner ce projet en mode ESP-NOW,
parle avec la montre. Un talkie PMR446 ou un téléphone ne l'entendent pas.

Si le Wi-Fi de la montre est connecté à une box, le canal est celui de la box (affiché
« Canal du Wi-Fi connecté ») : le pilote ne peut pas en changer pendant une connexion.

## Essayer sans second talkie

`tools/talkie-echo` est un petit firmware d'écho pour une carte ESP32-S3 ou ESP32-C3, sans micro
ni haut-parleur : il garde ce qu'il reçoit (12 s au plus) et le renvoie 1 s après la fin. Son
bouton BOOT passe au canal suivant.

```bash
cd tools/talkie-echo
idf.py set-target esp32s3      # ou esp32c3
idf.py build flash monitor
```

## Énergie

Écouter garde la radio Wi-Fi allumée en continu : compter 60 à 100 mA, soit quelques heures
d'écoute. L'app est faite pour des sessions, pas pour rester ouverte toute la journée. Avec
le Bluetooth connecté (app MeshCore, notifications), la radio est partagée et quelques
paquets peuvent se perdre.
