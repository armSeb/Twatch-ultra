# SDR — spectre 2,4 GHz

**Français** · [English](../en/sdr.md)

L'app **SDR** affiche le spectre et le waterfall de la bande 2,4 GHz (Wi-Fi,
Bluetooth, fours à micro-ondes, caméras…) à partir des échantillons I/Q bruts
de la radio Wi-Fi de l'ESP32-S3. Elle reprend, en mieux, l'app SDR de la
T-Watch 2020. Rien n'est émis.

![SDR : bande, zoom sur le canal 6, occupation des canaux](../img/sdr.png)

## Mode SDR

La radio écrit ses échantillons dans un banc fixe de 64 Ko de RAM interne. Ce
banc ne sert à la radio qu'en « mode SDR » : ouvrir l'app redémarre la montre
sans Bluetooth (l'iPhone n'est plus relié, pas de notifications) et sans Wi-Fi
global. MeshCore continue de recevoir par LoRa. Quitter l'app (« ‹ » ou le
bouton) redémarre en mode normal. Écran éteint, la radio s'arrête.

## Utilisation

- **Vue bande** (2401–2483 MHz) : spectre en haut (trace, crête en jaune),
  waterfall dessous, le plus récent en haut.
- **Toucher** : marqueur, avec fréquence et niveau en bas de l'écran. Toucher
  le marqueur l'enlève.
- **Appui long** : zoom sur le canal Wi-Fi touché (20 MHz, cases de 39 kHz).
  En zoom, **glisser ← →** passe au canal voisin, le bouton **−** revient à la bande.
- **Bouton ≡** : vue **Canaux**, l'occupation des canaux Wi-Fi 1 à 13 en
  barres, et le canal conseillé parmi 1, 6 et 11 (en vert). Appui long sur une
  barre : zoom sur ce canal.
- **Bouton AGC / G1–G4** : gain automatique ou manuel croissant. Un bandeau
  rouge « SATURÉ » demande de baisser le gain.
- **Titre** : pause.

Les niveaux sont en dB relatifs (pas étalonnés).
