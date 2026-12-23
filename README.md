# Oreades Limiter

Limiteur de mastering VST3 qui baisse d'abord les fréquences responsables de chaque crête, au lieu de tout le signal. Version 0.3.

## Installer

1. Onglet **Actions**, dernière compilation réussie, télécharger `Oreades-Limiter-VST3-Windows` (il faut être connecté à GitHub).
2. Décompresser et copier `Oreades Limiter.vst3` dans `C:\Program Files\Common Files\VST3`, Pyramix fermé.

## Réglages

| | |
|---|---|
| **Gain** | Pousse le signal vers le plafond, de 0 à 18 dB |
| **Écrêtage** | Rabote le sommet de chaque crête avant le limiteur, de 0 à 6 dB au plus par crête et jamais sous le plafond. Le limiteur prend le reste. À 0 dB, rien n'est écrêté |
| **Plafond** | Crête vraie maximale, de -6 à 0 dBTP |
| **Sélectivité** | 0 % : limiteur large bande. 100 % : les bandes qui font la crête prennent toute la réduction possible, 6 dB au plus par bande |
| **Mid/Side** | Le centre et les côtés de chaque bande perdent chacun leur part de la crête, au lieu de baisser ensemble. Sans effet à 0 % de sélectivité |
| **Master / Original / Delta** | Écoute du résultat, de l'entrée, ou de ce qui est retiré. Un rendu hors temps réel sort toujours le master |
| **Niveau égal** | Retire le gain à l'écoute, pour comparer sans être trompé par le volume |

## Fonctionnement

0. Écrêtage, s'il est réglé au-dessus de 0 dB. Le niveau d'écrêtage suit la hauteur de chaque crête : une crête à 5 dB au-dessus du plafond avec 2 dB d'écrêtage perd 2 dB ici et 3 dB dans le limiteur ; une crête à 1 dB au-dessus est écrêtée entièrement.
1. Un banc de 22 filtres à phase linéaire (2 ERB de large) découpe le signal en bandes dont la somme redonne le signal.
2. Quand une crête vraie passe le plafond, la valeur de chaque bande à cet instant est sa part de la crête. La réduction est répartie selon ces parts, aux moindres carrés.
3. Sortie = entrée retardée - somme (réduction x bande). Sans réduction, la sortie est l'entrée au bit près (gain à 0 dB).
4. Un étage large bande en crête vraie (détection suréchantillonnée x8 à 44,1 et 48 kHz, puis interpolée) prend le reste.

En stéréo, les deux canaux partagent les mêmes réductions : l'image ne bouge pas. En Mid/Side, chaque bande est séparée en centre (G+D) et côtés (G-D), et la répartition de l'étape 2 se fait sur ces 44 parts : une crête faite par le centre laisse les côtés intacts. L'étage large bande reste lié gauche/droite dans les deux cas.

Latence : environ 110 ms, annoncée à l'hôte.

## Mesures

Son tenu de 30 Hz à 14 kHz, 3 et 6 dB de réduction, à 44,1 et 96 kHz (`distortion`) : harmoniques sous -145 dB, repliement sous -135 dB. La version 0.1 avait -37 dB d'harmoniques à 30 Hz en large bande : le gain remontait entre deux crêtes de la même onde. Il attend maintenant 20 ms avant de remonter.

L'écrêteur déforme par nature : un son pur dépassant de 3 dB et écrêté entièrement a -17 dB d'harmoniques. Ce qui doit rester absent, c'est leur repliement dans l'audible : -140 dB à 1 kHz, -121 dB à 6 kHz, -100 dB à 14 kHz (à 44,1 kHz). Pour y arriver, la partie retirée est calculée sur des segments de droite entre des points suréchantillonnés 16 fois, et chaque angle passe exactement par le filtre passe-bas. Un écrêtage simple suréchantillonné 4 fois donnait -55 dB à 6 kHz.

## Compiler

    cmake -S . -B build -A x64
    cmake --build build --config Release --parallel
    ctest --test-dir build -C Release --output-on-failure

`src/Engine.*`, `Clipper`, `Fft`, `GainSmoother`, `Ring`, `TruePeak` et `Loudness` ne dépendent pas de JUCE. `plugin_test image.png` écrit une image de la fenêtre.

JUCE 8 est sous licence AGPLv3 ou commerciale. Police Figtree : SIL Open Font License, voir `assets/Figtree-LICENSE.txt`.
