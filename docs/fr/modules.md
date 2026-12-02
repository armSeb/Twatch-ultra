# Modules — musiques « tracker » depuis la carte SD

**Français** · [English](../en/modules.md)

L'app **Modules** joue les modules de la démoscène et des trackers (**.mod**, **.xm**, **.s3m**,
**.it**) rangés sur la **carte micro-SD**, sur le haut-parleur de la montre, avec trois visuels.

![Modules : liste, canaux, spectre, motif](../img/modules.png)

## Mettre des modules sur la carte

- Copier les fichiers dans le dossier **MODS** à la racine de la carte (par l'USB : la carte se
  partage avec le PC depuis Réglages, ou dans un lecteur de cartes).
- Jusqu'à 200 modules, triés par nom de fichier. La liste affiche le **titre interne** du
  module (et le nom du fichier dessous).
- Le module entier est chargé en mémoire (PSRAM) : jusqu'à 4 Mo par fichier, la plupart font
  moins de 500 Ko. Une fois chargé, la carte n'est plus lue et peut se mettre au repos.

## Utilisation

| Où | Action |
|---|---|
| Une ligne de la liste | charge et joue le module |
| Toucher le visuel | passe au visuel suivant : **Canaux** → **Spectre** → **Motif** |
| ⏮ / ⏭ | module précédent / suivant (⏮ revient d'abord au début si plus de 3 s ont été jouées) |
| ▶ / ❚❚ | lecture / pause (en pause, l'ampli est coupé) |
| 🔁 / 🔂 / 🔀 | toute la liste en boucle / répéter ce module / ordre aléatoire |
| ≡, glisser → ou ‹ | revient à la liste ; depuis la liste, quitte l'app |
| Bouton latéral | écran éteint, **la musique continue** |

- La lecture continue aussi après avoir quitté l'app : la rouvrir pour la retrouver, la mettre
  en pause ou changer de morceau.
- Le volume se règle dans le centre de contrôle (comme pour la radio).
- En haut : le titre, la position dans la liste, le format et le nombre de canaux. En bas : la
  position et la durée estimée du module.

## Visuels

- **Canaux** : une barre par canal (jusqu'à 32), qui monte à chaque note et retombe ; le petit
  trait blanc garde le pic un instant. Le nom de l'instrument frappé s'affiche en violet sous
  les barres.
- **Spectre** : 24 bandes de 80 Hz à 12 kHz (FFT de 512 points), avec leur reflet.
- **Motif** : la vue d'un tracker, les 4 premiers canaux, la ligne jouée au milieu (notes
  `C-4`, `F#3`… ; `off` = relâche).

## Détails techniques

- Moteur **libxmp-lite** 4.6.3 (MIT) : MOD (ProTracker et variantes), XM (FastTracker 2),
  S3M (Scream Tracker 3), IT (Impulse Tracker, échantillons compressés compris).
- Mixage mono 32 kHz avec interpolation linéaire, puis le filtre de protection du haut-parleur
  et le limiteur communs à tous les sons.
- Le processeur reste à sa fréquence maximale pendant la lecture (mixage des modules à
  beaucoup de canaux) ; en pause, plus rien ne tourne.
