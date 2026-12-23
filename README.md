# Oreades Limiter

Limiteur de mastering VST3 qui baisse d'abord les fréquences responsables de chaque crête, au lieu de tout le signal. Version 0.2.

## Installer

1. Onglet **Actions**, dernière compilation réussie, télécharger `Oreades-Limiter-VST3-Windows` (il faut être connecté à GitHub).
2. Décompresser et copier `Oreades Limiter.vst3` dans `C:\Program Files\Common Files\VST3`, Pyramix fermé.

## Réglages

| | |
|---|---|
| **Gain** | Pousse le signal vers le plafond, de 0 à 18 dB |
| **Plafond** | Crête vraie maximale, de -6 à 0 dBTP |
| **Sélectivité** | 0 % : limiteur large bande. 100 % : les bandes qui font la crête prennent toute la réduction possible, 6 dB au plus par bande |
| **Master / Original / Delta** | Écoute du résultat, de l'entrée, ou de ce qui est retiré. Un rendu hors temps réel sort toujours le master |
| **Niveau égal** | Retire le gain à l'écoute, pour comparer sans être trompé par le volume |

## Fonctionnement

1. Un banc de 22 filtres à phase linéaire (2 ERB de large) découpe le signal en bandes dont la somme redonne le signal.
2. Quand une crête vraie passe le plafond, la valeur de chaque bande à cet instant est sa part de la crête. La réduction est répartie selon ces parts, aux moindres carrés.
3. Sortie = entrée retardée - somme (réduction x bande). Sans réduction, la sortie est l'entrée au bit près (gain à 0 dB).
4. Un étage large bande en crête vraie (détection suréchantillonnée x8 à 44,1 et 48 kHz, puis interpolée) prend le reste.

Les deux canaux partagent les mêmes réductions. Latence : environ 100 ms, annoncée à l'hôte.

## Mesures

Son tenu de 30 Hz à 14 kHz, 3 et 6 dB de réduction, à 44,1 et 96 kHz (`distortion`) : harmoniques sous -145 dB, repliement sous -135 dB. La version 0.1 avait -37 dB d'harmoniques à 30 Hz en large bande : le gain remontait entre deux crêtes de la même onde. Il attend maintenant 20 ms avant de remonter.

## Compiler

    cmake -S . -B build -A x64
    cmake --build build --config Release --parallel
    ctest --test-dir build -C Release --output-on-failure

`src/Engine.*`, `Fft`, `GainSmoother`, `TruePeak` et `Loudness` ne dépendent pas de JUCE. `plugin_test image.png` écrit une image de la fenêtre.

JUCE 8 est sous licence AGPLv3 ou commerciale. Police Figtree : SIL Open Font License, voir `assets/Figtree-LICENSE.txt`.
