# Voix : lancer une appli en disant son nom

**Français** · [English](../en/voice.md)

Appuyez sur le bouton **BOOT** (en bas à gauche), même écran éteint, dites le nom d'une
appli : elle s'ouvre. On peut aussi ouvrir l'app **Voix** et toucher le gros micro.
Exception : dans l'app [Talkie](talkie.md), BOOT sert à parler.

![Voix : prête, à l'écoute, liste des noms](../img/voice.png)

## Apprendre les noms

La montre ne connaît pas les mots : elle compare ce qu'elle entend à **votre** voix. Il faut
donc d'abord apprendre le nom de chaque appli voulue :

1. App **Voix** › **Apprendre les noms**.
2. Touchez une appli, puis dites son nom quand le micro passe au vert (deux fois).
3. Une coche verte indique un nom appris. Appui long sur une ligne : l'oublier.

Dites le nom comme vous le direz ensuite, à la même distance. Réapprendre une appli remplace
ses anciens exemples. N'importe quel mot convient (« minuteur », « chrono », « la carte »…),
dans n'importe quelle langue.

## Reconnaissance

- Nom reconnu sans doute possible : l'appli s'ouvre (petite vibration).
- Hésitation : la montre propose « Ouvrir « X » ? ».
- Rien de proche : « Pas compris », touchez le micro pour redire.

Le journal série (et celui de la carte SD) note chaque essai : appli trouvée, distance et
seuil. Utile pour régler la tolérance.

## Énergie et mémoire

Rien n'écoute au repos : le micro ne s'allume qu'après l'appui, 5 s au plus en attendant la
parole, 3 s de parole au plus. Le calcul (coefficients MFCC toutes les 10 ms, comparaison
par alignement temporel DTW) et les exemples sont en PSRAM ; seuls 1,3 Ko de tampons DMA du
micro prennent de la RAM interne pendant l'écoute. Les exemples sont gardés dans la mémoire
flash de la montre (`/mc/voice.bin`, environ 2 Ko par exemple) et ne sont chargés que dans
l'app Voix. Le micro ne peut pas servir à la fois au magnétophone et à la voix.
