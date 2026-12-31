# Oreades Limiter

Limiteur de mastering VST3 qui rabote chaque crête sous ce que la musique cache, en touchant le moins possible au niveau. Version 0.22. Le plugin et l'outil de rendu sont en anglais ; les réglages ci-dessous portent leurs noms à l'écran.

## Installer

1. Sur la [page de la dernière version](https://github.com/oreadesrec-gif/oreades-limiter/releases/latest), télécharger `Oreades-Limiter-Windows.zip`. Aucun compte n'est nécessaire.
2. Clic droit sur le `.zip`, **Extraire tout**.
3. Pyramix fermé, double-cliquer sur `Install Oreades.bat`.

Le plugin va dans `C:\Program Files\Common Files\VST3`, l'application `Oreades File Limiter` (voir plus bas) dans `%LOCALAPPDATA%\Programs\Oreades`, avec un raccourci sur le Bureau. Si le plugin est en cours d'utilisation, l'ancienne version reste en place.

### Mettre à jour

Pyramix fermé, double-cliquer sur `Update Oreades.bat`, livré dans le même `.zip` : il télécharge et installe la dernière version publiée. Il peut rester sur le Bureau. La même chose en une ligne, dans PowerShell :

    irm https://raw.githubusercontent.com/oreadesrec-gif/oreades-limiter/claude/friendly-knuth-uwfhrt/tools/update.ps1 | iex

### Publier une version

Changer le numéro dans la ligne `project` de `CMakeLists.txt` et pousser : si tous les tests passent, installation comprise, la version est publiée. Un numéro déjà publié n'est jamais remplacé.

Les compilations intermédiaires restent dans l'onglet **Actions** (il faut être connecté à GitHub), avec `oreades-render.exe`, qui applique le limiteur à un fichier WAV sans passer par Pyramix (voir plus bas).

## Réglages

La fenêtre est un paysage : la musique y forme une chaîne de montagnes, de 20 Hz à gauche à 20 kHz à droite, l'instant présent devant et les secondes passées au loin. Une fréquence est toujours au même endroit, sur toutes les crêtes. En orange, ce que le limiteur retire de chaque crête ; cette hauteur est agrandie pour rester lisible, l'étiquette donne la valeur exacte et la fréquence. En survolant le paysage, on lit la fréquence et son niveau.

Sous le paysage, **Reduction** montre ce qui a été pris, instant par instant, sur les 10, 30 ou 60 dernières secondes :

- **Limiter**, en orange, descend depuis 0 dB. La teinte pleine est ce que perd tout le signal ; la teinte plus sombre, ce que perdent en plus les seules crêtes (style Transparent) ou la bande la plus réduite (style Selective). Derrière, en gris, les crêtes de sortie.
- **Clipper**, en violet, a sa propre bande, à la même échelle. En Transparent, c'est la part de chaque crête que le clip fait raboter au lieu de laisser baisser le niveau ; en Selective, ce que le clipper enlève avant le limiteur.
- **Raised**, en vert, apparaît quand la remontée des passages faibles est active.

À droite : la valeur du moment, le maximum depuis la dernière remise à zéro (un clic sur le graphique) et l'échelle, qui s'agrandit toute seule de 3 à 24 dB. En survolant le graphique, on lit les valeurs de cet instant. La taille de la fenêtre est gardée avec la session.

Trois réglages sont au sol : **Gain**, **Raise quiet passages** et celui du style choisi, **Smoothness** ou **Selectivity**. Le plafond, **Ceiling**, se tire à la souris sur les crêtes de sortie, à droite ; un double-clic permet de le taper. Le reste est dans **Advanced** : **Grain** et **Phase**, une ligne chacun, puis trois groupes, la remontée, l'écrêtage, le limiteur.

Le soleil ou la lune, en haut à droite, passe de la lumière du matin à celle du crépuscule. Le choix vaut pour le plugin et pour l'application, et il est gardé d'une session à l'autre. Un clic sur les mesures les remet à zéro.

**A / B** garde deux jeux de réglages, enregistrés avec la session. **Presets** propose des points de départ et enregistre les vôtres. Un préréglage fixe le caractère du limiteur ; il laisse le gain, le plafond et les niveaux propres au morceau (**under**, **room**). Les préréglages fournis viennent des mesures, pas encore d'une écoute.

| | |
|---|---|
| **Gain** | Pousse le signal vers le plafond, de 0 à 18 dB |
| **Clip** | Écrêtage, de 0 à 6 dB. Dans le style Transparent : ce qui peut être raboté sur chaque crête au lieu d'être baissé, tant que la musique le masque ; le niveau bouge moins. Dans le style Selective : rabote les crêtes courtes les plus hautes avant le limiteur, de cette profondeur au plus et jamais sous le plafond |
| **Softness** | Douceur de l'écrêtage, dans le style Selective. 0 % : écrêtage dur. Plus haut, l'angle devient une courbe qui commence sous le niveau d'écrêtage, d'autant plus bas que la crête dépasse. La crête finit à la même hauteur, avec moins d'harmoniques aiguës |
| **Ceiling** | Plafond. Crête vraie maximale, de -6 à 0 dBTP |
| **Release** (Selective) | Retour du gain. **Short** (par défaut) : après une crête brève et isolée, le gain remonte en quelques millisecondes. **Fitted** : la réduction s'arrête avec la crête, le gain remonte comme il est descendu. **Steady** : le gain est tenu aussi longtemps que le son est tenu, pour ne pas respirer avec les battements d'un accord (orgue, cordes, chœur). C'est le plus stable et le moins fort |
| **Transparent / Selective** | Le style. **Transparent** (par défaut) : chaque crête est rabotée par une impulsion courte, sculptée pour se cacher sous la musique, et le niveau bouge le moins possible. Là où la musique cache trop peu, un gain lisse prend une part du travail ; **Attack** et **Release** sont ses temps. **Selective** : seules les bandes qui font la crête baissent ; le reste garde son niveau, et l'équilibre entre les fréquences bouge avec les crêtes. **Selectivity** et **Mid/Side** n'agissent que dans ce style, qui a son propre **Release** |
| **Smoothness** | Dans le style Transparent, 25 % par défaut (50 % jusqu'à la 0.22 ; les sessions enregistrées gardent leur réglage) : distance entre ce que le limiteur ajoute et ce que l'oreille pourrait entendre derrière la musique. 0 % : 3 dB dessous, le niveau bouge le moins. 100 % : 15 dB dessous, et le niveau bouge davantage |
| **Attack** | Dans le style Transparent, de 2 à 20 ms, 12 par défaut : le temps que met le niveau à descendre avant une crête, pour la part du travail que les impulsions lui laissent. Court : le niveau bouge moins longtemps, mais les graves et les accords tenus y perdent en pureté. Long : le mouvement est plus lisse |
| **Release** (Transparent) | De 10 à 1000 ms, 50 par défaut : la vitesse à laquelle le niveau remonte après une crête. Court : la sonie reste, le niveau bouge plus souvent. Long : il bouge moins souvent et reste baissé plus longtemps |
| **Grain** | **Off** (par défaut) : pas de bande. **Vintage** et **Modern** : la musique passe par une machine à bande avant le limiteur, pour sa couleur (voir plus bas). Ce n'est pas transparent, et ce n'est pas fait pour l'être. L'allumer ou l'éteindre change la latence : à faire à l'arrêt |
| **level** (Grain) | Niveau d'enregistrement, de 0 à +30 dB, +12 par défaut : à combien au-dessus de 320 nWb/m une crête à 0 dBFS arrive sur la bande. Il fait l'essentiel du caractère. À droite, le niveau réel des crêtes de la musique sur la bande. Indépendant de **Gain** |
| **Flutter** | Coupé par défaut. La vitesse de la bande varie un peu, comme en vrai. Peut s'entendre sur les notes tenues, le piano surtout |
| **Phase** | **Off** (par défaut) : rien n'est déplacé, ce qui passe sous le plafond sort tel quel. **Gentle** et **Full** : un filtre trouvé pour le morceau, avant l'écrêtage et le limiteur, rend les crêtes moins hautes sans changer aucun niveau (voir plus bas). Dans le plugin : **Learn**, jouer les passages les plus forts ou tout le morceau, **Stop**. Les filtres sont enregistrés avec la session. Régler le gain et le plafond d'abord. Ajoute environ 50 ms de latence |
| **Selectivity** | Sélectivité. 0 % : limiteur large bande. 100 % : les bandes qui font la crête prennent toute la réduction possible, 6 dB au plus par bande |
| **Mid/Side** | Le centre (mid) et les côtés (side) de chaque bande perdent chacun leur part de la crête, au lieu de baisser ensemble. Sans effet à 0 % de sélectivité |
| **Curseur à côté de Mid/Side** | Épargne le centre ou les côtés. À « Side 100% », les bandes ne touchent plus aux côtés : le centre prend la réduction, et l'étage large bande ce que le centre ne peut pas prendre |
| **Master / Original / Delta** | Écoute du résultat, de l'entrée, ou de ce qui est retiré. Un rendu hors temps réel sort toujours le master |
| **Equal loudness** | Niveau égal. Master et original à la même sonie, pour comparer sans être trompé par le volume. Le plus fort des deux est baissé, jamais l'autre monté. La sonie est celle des trois dernières secondes, mesurée comme dans la norme BS.1770 |

### Remonter les passages faibles, en temps réel

**Raise quiet passages** ajoute un gain lent avant le limiteur : il remonte les passages faibles et laisse les forts intacts, au bit près. **Look-ahead** (1 à 5 secondes, 3 par défaut) est l'avance qu'il a sur la musique, pour être redescendu avant qu'un passage fort commence. C'est une latence, annoncée à l'hôte ; coupé, il n'en ajoute aucune. La changer pendant la lecture coupe le son un instant. Les autres réglages sont ceux de l'application, décrits plus bas ; ici **under** se règle à la main, 3 LU sous **Integrated** pour commencer.

Avec 3 secondes d'avance, le gain descend en 2 secondes environ, et remonte de 1,5 dB par seconde au plus. L'application sur fichier connaît toute l'œuvre : ses mouvements peuvent être plus lents (6 secondes par défaut), donc plus discrets, mais ils laissent de côté les passages faibles les plus courts. Mêmes réglages (6 dB au plus, 50 %), plage de sonie obtenue sur des œuvres entières :

| | Original | Plugin, 3 s d'avance | Application, 6 s |
|---|---|---|---|
| *La Mort d'Åse* | 21,3 LU | 17,1 LU | 18,9 LU |
| *Egmont* | 18,6 LU | 14,8 LU | 16,1 LU |
| *Le Roi de la montagne* | 24,8 LU | 19,2 LU | 19,3 LU |

## Fonctionnement

### Style Transparent

1. À chaque instant, le limiteur calcule ce que la musique masque, bande par bande, et en tire la forme d'une impulsion de 10 ms : forte là où l'oreille est occupée, presque nulle là où on l'entendrait. Au-dessus de 8 kHz, l'oreille entend de moins en moins et laisserait passer trop : la forme y suit la musique elle-même.
2. Chaque crête vraie au-dessus du plafond perd une impulsion de cette forme. Leurs hauteurs sont cherchées ensemble, crête par crête et en plusieurs passes, pour que la somme touche juste le plafond. L'idée vient de l'écrêtage perceptif de Defraene et al.
3. Cinq façons sont calculées côte à côte : les impulsions seules ; les impulsions après 25, 50 ou 75 % d'une réduction lisse du niveau, dont **Attack** et **Release** sont les temps ; cette réduction seule. Chacune tient le plafond, et le mélange de deux aussi.
4. Toutes les 10 ms environ, ce que chacune ajoute est comparé à ce que la musique masque, deux fois : sur 43 ms, la finesse avec laquelle l'oreille sépare les notes, et sur 5 ms, celle avec laquelle elle sépare les instants. Une impulsion cachée dans un accord peut encore s'entendre juste avant l'attaque qui l'a demandée. La première qui reste dessous, avec la marge donnée par **Smoothness**, est prise. Une note tenue seule ne cache rien : elle reçoit la réduction lisse seule, et reste pure. **Release** est tenu 20 ms au moins avant de commencer : l'écart entre deux crêtes d'un son grave.
5. **Clip** accepte une marge plus courte, 3 dB sous le seuil, tant que les impulsions ne prennent pas plus que la profondeur demandée sur chaque crête. Il n'a donc plus d'effet quand **Smoothness** est à 0 %.
6. L'étage en crête vraie décrit plus bas prend le reste, quelques centièmes de décibel.

La réduction lisse est la même pour les deux canaux. Les impulsions sont propres à chacun, et durent trop peu pour déplacer l'image.

Dans l'application, **Peaks** est ce que les crêtes perdent, clip compris, **Level** ce que perd tout le signal. Dans le plugin, le clip a sa propre bande.

### Style Selective

0. Écrêtage, s'il est réglé au-dessus de 0 dB. La profondeur se compte depuis la crête la plus haute des dernières secondes, pas depuis chacune : avec 2 dB et une crête à 5 dB au-dessus du plafond, tout ce qui passe 3 dB est écrêté, et les crêtes plus basses restent entières. Seules les crêtes courtes sont écrêtées : pleine profondeur si le signal repasse le plafond pendant 1 ms au plus autour de la crête (les trous de moins de 1 ms comptent comme du dépassement), plus rien à partir de 3,5 ms.
1. Un banc de 22 filtres à phase linéaire (2 ERB de large) découpe le signal en bandes dont la somme redonne le signal.
2. Quand une crête vraie passe le plafond, la valeur de chaque bande à cet instant est sa part de la crête. La réduction est répartie selon ces parts, aux moindres carrés.
3. Sortie = entrée retardée - somme (réduction x bande). Sans réduction, la sortie est l'entrée au bit près (gain à 0 dB).
4. Un étage large bande en crête vraie (détection suréchantillonnée x8 à 44,1 et 48 kHz, puis interpolée) prend le reste.

En stéréo, les deux canaux partagent les mêmes réductions : l'image ne bouge pas. En Mid/Side, chaque bande est séparée en centre (G+D) et côtés (G-D), et la répartition de l'étape 2 se fait sur ces 44 parts : une crête faite par le centre laisse les côtés intacts. L'étage large bande reste lié gauche/droite dans les deux cas.

Latence : environ 110 ms, annoncée à l'hôte, la même dans les deux styles. **Phase** en ajoute 50 environ, **Grain** 4.

Le limiteur lit les crêtes 85 ms avant de les juger : il sait donc si une autre crête arrive. S'il n'en vient aucune dans les 35 ms, l'attente avant le retour ne sert à rien et elle est supprimée. S'il n'en vient aucune dans les 80 ms et que la réduction a duré peu, le retour est celui choisi par **Release**. Plus la réduction a duré, plus le retour redevient le retour habituel : à partir de 125 ms environ, rien ne change.

Quand la réduction dure, l'attente avant le retour passe de 20 à 40 ms : c'est l'écart entre deux crêtes d'un 16 Hz, ou de deux notes voisines. Jusqu'à la 0.8, un 16 Hz tenu avait -58 dB de troisième harmonique, et une seconde mineure -43 dB de résidus ; les deux sont maintenant sous -140 dB.

Un accord tempéré est un autre cas. La hauteur de ses crêtes monte et descend avec les battements entre les notes, sur une seconde ou plus. Suivre ces battements donne de la sonie, et fait respirer le gain avec l'accord. **Steady** choisit de ne pas les suivre. Accord de la majeur tenu, 3 dB au-dessus du plafond : résidus à moins de 10 Hz des notes à -30 dB avec Short, -44 dB avec Steady. Prix sur de vrais enregistrements à +4 dB : 0,1 à 1,4 LU de sonie en moins, le plus sur les tutti d'orchestre.

Le banc de filtres est la partie coûteuse. Il ne tourne qu'autour d'une crête qui dépasse le plafond et tant qu'une bande est encore baissée, soit environ 5 secondes après une crête. Le reste du temps le limiteur ne fait que lire les crêtes.

### Grain

Une machine à bande simplifiée, placée après la remontée des passages faibles et avant **Phase**. **Original** reste l'entrée intacte, et **Delta** ne contient que ce que retire le limiteur. Les deux machines suivent des chiffres publiés :

| | Vintage | Modern |
|---|---|---|
| Dans l'esprit de | un magnétophone à tubes du début des années 60 | un magnétophone à transistors de la fin des années 70 |
| Troisième harmonique, crête à 320 nWb/m | 2 % : la limite donnée par le [manuel du Studer C37](https://worldradiohistory.com/Archive-Catalogs/Studer/Studer-C37-Op-Serv.pdf), bande comprise | 0,23 %, pour rester sous les 0,3 % à 370 nWb/m donnés [par Ampex pour l'ATR-100](https://stereonomono.blogspot.com/2017/03/ampex-atr-100-series.html) |
| Réponse | +1 / -2 dB de 30 Hz à 15 kHz, les limites du même manuel | à 0,6 dB près de 35 Hz à 20 kHz, d'après une [courbe mesurée par Jack Endino](https://www.endino.com/graphs/) à 76 cm/s |
| **Flutter** | ±0,075 %, du manuel | ±0,03 %, estimé |

1. Une courbe de saturation donne les harmoniques et arrondit les crêtes. Elle est calculée sur un signal suréchantillonné 4 fois à 44,1 et 48 kHz (2 fois à 88,2 et 96 kHz), et seul ce qu'elle ajoute passe par ce chemin.
2. Les aigus sont montés avant elle et redescendus après : ils saturent en premier, comme sur une bande.
3. Un bruit de modulation accompagne la musique, 50 dB sous elle en Vintage, 56 en Modern. Dans le silence, il n'y a rien.
4. La réponse de la machine, puis la variation de vitesse si **Flutter** est allumé.

Ce sont des modèles, pas des copies : aucune machine n'a été mesurée pour ce plugin. Le niveau du bruit de modulation, la saturation précoce des aigus et la forme exacte des réponses à l'intérieur des limites sont des estimations. Le souffle, l'écho magnétique et la diaphonie n'y sont pas.

### Phase

Une crête est l'instant où beaucoup de fréquences poussent ensemble. Un filtre passe-tout les décale un peu les unes par rapport aux autres : chacune garde son niveau, et la crête s'étale. C'est la seule façon d'alléger le travail du limiteur sans rien retirer. Le filtre est le même pour les deux canaux, donc l'image ne bouge pas.

1. La demi-minute qui appuie le plus sur le plafond est mise de côté.
2. Le décalage de chaque fréquence, de 30 Hz à 16 kHz, est cherché pour que ce qui dépasse soit le plus petit possible, dans les limites ci-dessous.
3. Dans l'application, le filtre trouvé est vérifié sur le fichier entier. S'il n'allège pas le travail d'au moins 5 %, il n'est pas utilisé, et le rapport le dit.

| | Limites |
|---|---|
| **Gentle** | De 500 Hz à 16 kHz, deux fréquences ne s'écartent pas de plus de 0,56 ms : le seuil moyen le plus bas mesuré par [Liski, Mäkivirta et Välimäki (2021)](https://acris.aalto.fi/ws/portalfiles/portal/66449704/Audibility_of_Group_Delay_Equalization.pdf), sur une impulsion. Jusqu'à 2 ms dans le grave |
| **Full** | Jusqu'aux seuils de Blauert et Laws (1978) : ±0,5 ms à 2 kHz, ±1,6 ms à 500 Hz, ±3 ms dans le grave ; et une rotation de phase constante. Peut s'entendre sur des attaques sèches |

Ces seuils viennent de sons d'essai et de quelques auditeurs. Rester dessous (**Gentle**) rend le filtre très probablement inaudible, sans le garantir : le test à l'aveugle de l'application sert à cela. Avec **Phase**, tout le signal est déplacé, même sous le plafond : la sortie n'est plus l'entrée au bit près.

## Mesures

### Transparent et Selective, à sonie finale égale

Quatre extraits de 25 secondes (*Egmont*, *Le Roi de la montagne*, une variation Goldberg au piano, un quatuor de Haydn), rendus plus forts de 3 LU puis de 4,5 LU. Selective à 60 %, Transparent à 50 %. Moyennes :

| | Selective, +3 LU | Transparent, +3 LU | Selective, +4,5 LU | Transparent, +4,5 LU |
|---|---|---|---|---|
| Gain nécessaire | 5,6 dB | 3,3 dB | 11,1 dB | 6,0 dB |
| Changement de timbre | 0,60 dB | 0,11 dB | 0,87 dB | 0,28 dB |
| Variation du niveau | 0,84 dB | 0,40 dB | 1,53 dB | 1,12 dB |
| Écart perçu selon Zimtohrli (x 1000) | 0,31 | 0,11 | 1,00 | 0,76 |

Le style Transparent de la 0.17 baissait le gain autour de chaque crête, et son écrêteur rabotait chacune. Mêmes extraits, avec et sans 3 dB d'écrêtage. Le bruit ajouté est donné par rapport à ce que la musique masque, dans le centième le plus exposé du temps ; au-dessus de 0 dB, il s'entend :

| +4,5 LU | 0.17 | 0.18 | 0.17, clip 3 dB | 0.18, clip 3 dB |
|---|---|---|---|---|
| Bruit ajouté | -6 dB | -10 dB | +6 dB | -9 dB |
| Variation du niveau | 0,97 dB | 0,51 dB | 0,87 dB | 0,43 dB |
| Écart perçu selon Zimtohrli (x 1000) | 0,40 | 0,10 | 0,62 | 0,09 |

La 0.18 ne jugeait ses impulsions que sur 43 ms : sur 5 ms, elles ressortaient, surtout au piano et au quatuor. La 0.20 les juge aux deux échelles, et son gain remonte en 50 ms au lieu de 500. Elle ajoute moins de bruit, et bouge davantage le niveau. **Smoothness** à 0 % donne à peu près l'équilibre de la 0.18 :

| +4,5 LU, sans clip | 0.18 | 0.20 |
|---|---|---|
| Bruit ajouté, sur 43 ms | -10 dB | -13 dB |
| Bruit ajouté, sur 5 ms, dans le millième le plus exposé du temps | -5 dB | -8 dB |
| Variation du niveau | 0,51 dB | 1,12 dB |
| Écart perçu selon Zimtohrli (x 1000) | 0,10 | 0,76 |

**Phase**, sur les deux passages les plus chargés de huit œuvres, +4 LU, style Transparent à 50 %. Variation du niveau :

| | Off | Gentle | Full |
|---|---|---|---|
| Six œuvres pas encore limitées | 0,46 dB | 0,36 dB | 0,25 dB |
| dont la variation Goldberg | 0,46 dB | 0,15 dB | 0,14 dB |
| dont un quatuor de Haydn | 0,50 dB | 0,51 dB | 0,35 dB |
| *Egmont*, *Le Roi de la montagne* | aucun filtre utile | | |

Ces deux derniers enregistrements ont déjà été limités : leurs crêtes sont aplaties, un décalage ne peut que les relever. Le bruit ajouté baisse un peu en moyenne, de 0,5 dB (Gentle) et 1 dB (Full). Le filtre change les niveaux de moins de 0,02 dB au-dessus de 100 Hz, et de 0,07 dB au plus en dessous.

**Grain**, sur quatre extraits (*Egmont*, *Le Roi de la montagne*, une variation Goldberg, un quatuor de Haydn) dont les crêtes sont vers -1 dBFS, sans limiteur. Part du temps où le modèle de masquage entend quelque chose, sur chaque extrait ; ce que perdent les crêtes ; ce qui bouge dans le timbre :

| | Audible | Crêtes | Timbre |
|---|---|---|---|
| Vintage +6 | 0, 1, 4, 0 % | 1,4 à 2 dB | 0,4 dB |
| Vintage +12 | 1, 2, 12, 0 % | 4 à 5 dB | 0,5 dB |
| Vintage +18 | 27, 27, 48, 7 % | 8 à 9 dB | 0,8 dB |
| Modern +12 | 0, 2, 4, 0 % | 0,2 à 0,8 dB | 0,2 dB |
| Modern +18 | 0, 2, 5, 0 % | 2 à 3 dB | 0,2 dB |
| Modern +24 | 15, 27, 27, 1 % | 5 à 7 dB | 0,5 dB |

Ce que la bande prend sur les crêtes, le limiteur n'a plus à le prendre. Sur les mêmes extraits à Vintage +18 et Modern +24, ce que la saturation replie dans l'audible reste au moins 29 dB sous le seuil du même modèle (calcul à 4 fois la fréquence comparé à 16 fois). Ce modèle juge mal les variations de hauteur : **Flutter** n'y est pas compté.

Zimtohrli est un modèle d'audition publié par Google. Ce sont des modèles et des mesures, pas une écoute, et aucun autre limiteur du commerce n'a été mesuré.

Un son tenu de 30, 40, 220 ou 1000 Hz, 3 dB au-dessus du plafond, sans écrêtage : harmoniques sous -150 dB. Une attaque isolée, à 100 % de **Smoothness** : le niveau est baissé de 10 ms avant elle à 70 ms après. Charge : 2 à 11 % d'un cœur à 48 kHz, 5 à 17 % à 192 kHz.

Les mesures qui suivent sont celles du style Selective et de l'écrêteur.

Son tenu de 30 Hz à 14 kHz, 3 et 6 dB de réduction, à 44,1 et 96 kHz (`distortion`) : harmoniques sous -145 dB, repliement sous -135 dB. La version 0.1 avait -37 dB d'harmoniques à 30 Hz en large bande : le gain remontait entre deux crêtes de la même onde. Il attend maintenant 20 ms avant de remonter.

Pourquoi seulement les crêtes courtes : un écrêteur aplatit tout ce qui se trouve sur la crête. Un grave tenu avec un aigu faible posé dessus, 3 dB au-dessus du plafond (60 Hz + 7 kHz) : écrêté, l'aigu est haché au rythme du grave, avec des résidus à -7 dB par rapport à lui ; laissé au limiteur par la règle de durée, -141 dB, comme sans écrêteur. Les mesures qui suivent sont faites sur des sons tenus, en forçant l'écrêteur à les traiter.

L'écrêteur déforme par nature : un son pur dépassant de 3 dB et écrêté entièrement a -17 dB d'harmoniques. Ce qui doit rester absent, c'est leur repliement dans l'audible : -140 dB à 1 kHz, -121 dB à 6 kHz, -100 dB à 14 kHz (à 44,1 kHz). Pour y arriver, la partie retirée est calculée sur des segments de droite entre des points suréchantillonnés 16 fois, et chaque angle passe exactement par le filtre passe-bas. Un écrêtage simple suréchantillonné 4 fois donnait -55 dB à 6 kHz.

Charge, sur un cœur à 2,3 GHz, avec la version 0.3 puis la 0.4 :

| | 48 kHz | 192 kHz | 352,8 kHz |
|---|---|---|---|
| Rien ne dépasse le plafond | 10 % puis 0,4 % | 52 % puis 0,9 % | 119 % puis 4 % |
| Une salve de 50 ms toutes les 10 s | 14 % puis 8 % | 80 % puis 36 % | 130 % puis 91 % |
| Limitation permanente | 14 % puis 14 % | non mesuré | 188 % puis 135 % |

Tant que le banc tourne, la sortie de la 0.4 est celle de la 0.3 au bit près (vérifié sur 32 signaux, écrêteur coupé). Seule la fin du retour change : sous un centième de décibel de réduction, il se termine en une fraction de seconde au lieu de cinq secondes.

Avec la douceur à 100 %, les harmoniques au-dessus du neuvième passent de -40 à -59 dB sur le même son pur, et le repliement reste sous -90 dB.

Après l'écrêtage, le sommet d'une crête remonte un peu au-dessus du niveau visé, parce que les harmoniques repliables ont été retirés : jusqu'à 0,6 dB sur un signal dense, 0,04 dB sur un son pur. Le limiteur le reprend. Une seconde passe d'écrêtage a été essayée : elle reprenait un tiers de ce dépassement et faisait remonter le repliement de -130 à -70 dB. Elle n'a pas été gardée.

Retour après une crête isolée : une attaque d'une demi-milliseconde, 3 dB au-dessus du plafond, sur une musique calme. Durée pendant laquelle la sortie diffère de l'entrée de plus de -80 dB, et niveau de ce qui est retiré à plus de 5 ms de la crête, par rapport au signal :

| | Steady | Short | Fitted |
|---|---|---|---|
| Écrêteur, puis limiteur | 115 ms, -57 dB | 7 ms, -81 dB | 3,5 ms, -90 dB |
| Bandes seules (sélectivité 100 %) | plus de 500 ms, -24 dB | 123 ms, -49 dB | 21 ms, -59 dB |
| Large bande seul (sélectivité 0 %) | plus de 500 ms, -20 dB | 22 ms, -46 dB | 6 ms, rien |

Pour comparaison, un creux de gain large bande ajusté à la crête avec 0,3 ms de marge, comme le décrit le manuel de Peak Tamer (simulé, pas leur logiciel) : 0,7 ms, rien au-delà. Le même creux sur une note grave tenue avec un aigu dessus laisse des résidus à -5 dB autour de l'aigu ; le limiteur, -111 dB, quel que soit le retour choisi. Toutes les mesures de distorsion de cette page sont identiques dans les trois cas.

### Face à d'autres limiteurs, sur 36 enregistrements

36 enregistrements libres de droits : orchestre, quatuor, piano (dont des prises de micros jamais masterisées), orgue, chœur, voix, percussions, jazz en concert. Dans chacun, le passage de 10 secondes le plus chargé et un autre plus léger, 71 en tout. Chaque limiteur rend le même passage plus fort de 3 LU, avec les crêtes vraies à -1 dBTP au plus ; le gain est cherché pour chacun. Les cinq autres sont des limiteurs libres, chacun au meilleur des deux à cinq réglages essayés sur huit passages. Les limiteurs du commerce n'ont pas été mesurés.

Trois modèles d'audition indépendants jugent, avec les mesures de ce projet. Moyennes :

| +3 LU, 71 passages | Oreades 0.23 | Oreades 0.22 | LSP | x42 dpl | FFmpeg | Calf | ZaMaximX2 |
|---|---|---|---|---|---|---|---|
| Gain nécessaire | 3,8 dB | 4,4 dB | 4,2 dB | 4,4 dB | 4,7 dB | 5,1 dB | 7,3 dB |
| Variation du niveau | 0,50 dB | 0,70 dB | 0,57 dB | 0,72 dB | 0,89 dB | 1,06 dB | 1,40 dB |
| Écart perçu selon Zimtohrli (x 1000, bas est mieux) | 0,24 | 0,46 | 0,54 | 0,56 | 0,73 | 0,88 | 1,26 |
| ViSQOL (haut est mieux, 4,73 pour deux sons identiques) | 4,66 | 4,54 | 4,65 | 4,63 | 4,60 | 4,56 | 4,51 |
| HAAQI (haut est mieux, 36 passages) | 0,957 | 0,960 | 0,926 | 0,947 | 0,951 | 0,952 | 0,952 |
| Bruit ajouté sur 43 ms, sous ce que la musique masque | -17 dB | -18 dB | -10 dB | -11 dB | -15 dB | -16 dB | -14 dB |
| Bruit ajouté sur 5 ms | -26 dB | -25 dB | -25 dB | -27 dB | -31 dB | -33 dB | -31 dB |
| Changement de timbre | 0,24 dB | 0,18 dB | 0,60 dB | 0,37 dB | 0,22 dB | 0,15 dB | 0,10 dB |

Premier selon Zimtohrli sur 49 passages sur 71, selon ViSQOL sur 40 sur 71, selon HAAQI sur 21 sur 36. LSP est le plus proche, et premier sur 19 et 29 passages pour les deux premiers. Les limiteurs qui ne font que baisser le niveau ajoutent moins de bruit sur 5 ms, et le bougent plus.

À +5 LU, sur les 36 passages les plus chargés, l'avance se réduit : LSP fait jeu égal (premier selon ViSQOL sur 15 passages, Oreades sur 12), et sur 21 passages au moins un des limiteurs n'atteint plus cette sonie.

Cette comparaison a montré deux défauts de la 0.22, corrigés dans la 0.23. Au-dessus de 14 kHz, ses impulsions mettaient plus que ce que la musique y avait, jusqu'à 36 dB de plus vers 19 kHz dans un passage de Tchaïkovski, à un niveau que l'oreille n'entend sans doute pas ; elles sont maintenant 11 dB au-dessous au même endroit. Et **Smoothness** à 50 % faisait bouger le niveau plus qu'il ne fallait : 25 % est le nouveau départ.

Ce sont des modèles, pas une écoute.

### Sur de la vraie musique

Extraits de 25 secondes d'enregistrements du domaine public (Musopen : Haydn, Beethoven, Grieg, Bach au piano) et d'une basse-batterie, 4 dB au-dessus du plafond. Audibilité de ce qui est retiré, comparé à ce que la musique masque (rapport bruit sur masque moyen ; plus bas est mieux), à sonie égale à 0,2 LU près :

| Sélectivité | 0 % | 60 % | 100 % |
|---|---|---|---|
| Haydn, quatuor | -24 dB | -28 dB | -33 dB |
| Bach, piano | -17 dB | -22 dB | -26 dB |
| Grieg, *La Mort d'Åse* | -12 dB | -17 dB | -20 dB |
| Beethoven, *Egmont* | -10 dB | -13 dB | -15 dB |
| Grieg, *Le Roi de la montagne* | -7 dB | -10 dB | -12 dB |
| Basse-batterie | -24 dB | -28 dB | -29 dB |

C'est un modèle, pas une écoute. Sur la bande la plus exposée, 60 % fait souvent mieux que 100 %.

Répartir la réduction selon le masquage (la donner aux bandes que leurs voisines couvrent) a été essayé sur les mêmes extraits et n'a pas été gardé : aucune différence mesurable. Une bande assez faible pour être masquée ne pèse presque rien dans la crête.

## L'application sur fichier

`Oreades File Limiter` est le même limiteur, appliqué à un fichier WAV entier, avec le fichier sous les yeux. Elle se lance sans installation.

1. **Open...** ou glisser un ou plusieurs fichiers dans la fenêtre. Chaque fichier est lu une fois : forme d'onde, crête vraie, sonie intégrée, plage de sonie. Une proposition de gain et de plafond s'affiche ; **Suggest** la prend.
2. La ligne **Ceiling** est le plafond, et se tire à la souris. Ce qui la dépasse, en orange, est ce que le limiteur aura à traiter ; cela bouge avec **Gain** et **Ceiling**, sans rien calculer. Sous les chiffres, une phrase dit combien de crêtes dépassent, pendant combien de temps, et de combien.
3. **Process** écrit le master (`nom.master.wav`), avec un rapport en texte (`nom.master.txt`) qui contient les réglages, les chiffres et la liste complète des interventions. Le bouton à sa gauche dit ce qui sera écrit, et où (voir **Livrer**).
4. Le master se dessine par-dessus le fichier, et en dessous ce que chaque étage a retiré. Un clic sur une réduction y amène la forme d'onde et la joue en boucle. **Show events** ouvre la liste, qui donne chaque intervention : instant, durée, dépassement, et ce qu'ont pris l'écrêteur, les bandes (avec leur fréquence) et l'étage large bande. Un clic sur une ligne y amène la forme d'onde ; un clic sur un titre de colonne trie.
5. **Limit loudness range** applique la plage de sonie cible décrite plus bas.

Tout se règle sur l'image, en trois étages, chacun avec ses réglages à sa gauche :

- **la sonie** : la courbe sur 3 secondes, et derrière elle la sonie de l'instant, pour voir les silences courts. Deux niveaux s'y tirent à la souris, **Quiet** et **Room** ; en vert, ce que gagnent les passages faibles ;
- **la forme d'onde** et le plafond, avec le gain (ou la sonie voulue) et l'écrêteur : derrière, les crêtes ; devant, en clair, le niveau moyen (RMS) ; en orange, ce qui dépasse du plafond ;
- **ce que chaque étage retire**, avec les réglages du limiteur.

L'échelle de la forme d'onde est entre le linéaire, où un passage faible est une ligne plate, et les décibels, où tout se ressemble ; les niveaux sont écrits à gauche. Quand on zoome sous une seconde environ, c'est le signal lui-même qui se dessine, échantillon par échantillon, à l'échelle linéaire, gauche et droite ; en orange, ce que le limiteur a retiré.

Un niveau se tire (Maj pour aller plus finement), ou se tape après un double-clic. La souris sur l'image donne l'instant, sa sonie et sa crête.

La marque jaune **Room heard here** montre l'endroit le plus calme où l'on n'entend que la salle : un son stable pendant une seconde au moins, fait de bruit et non de notes, et au moins 30 LU sous la musique. Un clic le joue en boucle. S'il n'y en a pas (fichier coupé au ras de la musique, ou fondu), rien n'est marqué.

Dans la forme d'onde : molette pour zoomer, glisser pour se déplacer, double-clic pour tout revoir. Dès qu'un réglage bouge, les résultats de l'ancien réglage sont retirés de l'écran. Une intervention est un passage où un étage retire au moins 0,1 dB ; en dessous, c'est la fin d'un retour.

**Suggest** : le plus grand gain pour lequel aucune crête ne dépasse le plafond de plus de 3 dB, et le fichier ne le dépasse pas plus de 0,5 % du temps. Plafond de -1 dBTP, ou -2 si le master devait être plus fort que -14 LUFS.

**By loudness** : au lieu du gain, la sonie intégrée voulue. Le gain qui la donne est cherché en rendant et en mesurant.

**Grain** : les deux machines décrites plus haut, avec leur niveau et **Flutter**. Après le rendu, la phrase du bas et le rapport donnent le niveau des crêtes sur la bande. Dans `oreades-render` : `--grain vintage` ou `--grain modern`, `--grain-level 12`, `--flutter`.

**Phase** : le filtre décrit plus haut, trouvé pour chaque fichier au moment du rendu. La phrase en bas de la fenêtre et le rapport disent de combien il soulage le limiteur, ou qu'il n'a pas servi. Dans `oreades-render` : `--phase gentle` ou `--phase full`.

### Remonter les passages faibles

**Raise quiet passages** ajoute un gain lent avant le limiteur, comme une main sur un fader. Il remonte les passages faibles et ne touche pas aux forts. La courbe se dessine sur la sonie pendant le réglage, avant tout rendu.

| | |
|---|---|
| **up to** | Remontée maximale, de 0,5 à 12 dB |
| **Quiet** | Sur l'image. Sonie sous laquelle un passage est faible. Réglée d'après le fichier à l'ouverture : 3 LU sous la sonie intégrée |
| **strength** | Part de la distance jusqu'à cette sonie qui est comblée. 100 % : les passages faibles y sont amenés, dans la limite de la remontée maximale. Plus bas : ils gardent davantage leurs différences |
| **Room** | Sur l'image. Sonie sous laquelle il n'y a plus que la salle, ou la fin d'une réverbération : le gain y est tenu, il ne monte plus, et ces passages sont assombris. Réglée à l'ouverture 3 LU au-dessus de la salle quand on l'entend seule, sinon 27 LU sous **Quiet** |
| **over** | Durée d'un mouvement. Un passage faible plus court est laissé tel quel |

Le fichier entier étant connu, le gain est déjà redescendu quand un passage fort commence. La sonie est lue sur 3 secondes : un accent isolé dans un passage doux monte avec lui, un vrai accord fort ne bouge pas.

Sur des œuvres entières, avec 6 dB au plus et 50 % : *Le Roi de la montagne* de 24,8 à 19,3 LU de plage de sonie, *La Mort d'Åse* de 21,3 à 18,9, *Egmont* de 18,6 à 16,1. Le quart le plus fort des instants garde son niveau. Remonter les passages faibles remonte aussi le bruit de salle qu'ils contiennent, et peut faire baisser un peu la sonie intégrée, parce que davantage de passages y comptent.

Avec **Limit loudness range**, les deux se suivent : d'abord les passages faibles, puis ce qui manque pour atteindre la plage voulue.

### Écouter

**Play** (ou la barre d'espace) joue le fichier ; un clic dans la forme d'onde y déplace la lecture. **Original**, **Master** et **Delta** (touches 1, 2, 3) passent de l'un à l'autre au même instant de la musique, sans coupure. **Equal loudness** baisse le plus fort des deux. **Loop** tourne sur l'intervention choisie dans la liste, ou sur un passage tracé avec la touche Maj. **Audio...** choisit la sortie ; elle est réglée sur la fréquence du fichier si elle l'accepte.

**Blind test** : X est l'original ou le master, tiré au sort. On écoute A, B et X, on dit lequel est X, et on recommence. À la fin, l'application dit combien de fois le hasard ferait aussi bien : à 5 % ou moins, la différence s'entend.

### Livrer

Le bouton à gauche de **Process** choisit le format, le dossier, et si le delta est écrit aussi.

- **Format** : 32 bits flottant, 24 ou 16 bits. En 24 et 16 bits, un dither triangulaire est ajouté. Là où le fichier n'a besoin de rien (même gain, pas plus de bits, limiteur au repos), les échantillons sont copiés tels quels, sans dither. Les chiffres du rapport sont ceux du fichier livré. Le delta reste en 32 bits flottant.
- **Dossier** : à côté de chaque fichier, ou un dossier choisi.
- **Rien n'est jamais écrasé** : un nouveau rendu s'appelle `nom.master 2.wav`, et toutes les pistes d'un album prennent le même numéro. Un rendu annulé ou interrompu ne laisse pas de fichier incomplet.

La fréquence d'échantillonnage reste celle du fichier.

### Projet

**Project** enregistre dans un fichier `.oreades` la liste des fichiers, tous les réglages et le choix de livraison (Ctrl+S). En le rouvrant, **Process** refait le même master au bit près, avec la même version de l'application ; si la version a changé, elle le dit. Elle dit aussi si un fichier est introuvable ou n'est plus celui d'alors. Le projet retrouve ses fichiers si l'on déplace le dossier entier.

Sans projet, rien n'est perdu non plus : **Back to the last session** rouvre ce qui était à l'écran avant la fermeture.

### Album

Plusieurs fichiers forment un album, dans l'ordre de leurs noms. Tous reçoivent le même gain et les mêmes réglages : les écarts entre les pistes restent ceux des mixages. Avec **By loudness**, la sonie demandée est celle de l'album entier. **Limit loudness range** s'applique à chaque piste séparément. Un master n'est jamais écrit par-dessus un fichier de l'album.

## Rendre un fichier

    oreades-render file.wav --gain 4 --ceiling -1 --smoothness 25
    oreades-render file.wav --gain 4 --ceiling -1 --selectivity 60 --clip 2 --softness 50 --mid-side --protect 60

`--style transparent` (par défaut) ou `selective` choisit le style ; `--attack 12` et `--release-time 50` sont les temps du style Transparent, en millisecondes ; `--selectivity`, `--release`, `--mid-side` et `--protect` choisissent Selective d'eux-mêmes. `--release steady`, `short` ou `fitted` choisit le retour. `--short-peak 1 --long-peak 3.5` change les deux durées de l'écrêteur du style Selective, en millisecondes, pour les essayer à l'oreille.

Écrit `file.master.wav` et `file.delta.wav` à côté du fichier (master + delta = le fichier avec son gain), et affiche la crête vraie et la sonie avant et après, la sonie prise par le limiteur, la part d'échantillons modifiés, le niveau de ce qui est retiré et la réduction la plus forte. Fichiers mono ou stéréo, 16, 24 ou 32 bits, RF64 compris. Sortie en 32 bits flottant, ou avec dither en `--bits 24` ou `--bits 16`. `--folder` choisit le dossier. Un rendu précédent n'est pas écrasé, sauf avec `--overwrite`. Sans réglage, la commande affiche la liste complète.

### Plage de sonie (LRA)

    oreades-render file.wav --range 20

`--range 20` demande une plage de sonie (LRA, EBU Tech 3342) de 20 LU au plus. La LRA est une statistique du programme entier : le plugin l'affiche (**Loudness range**), mais seul l'outil sur fichier peut la garantir, parce qu'il lit tout le fichier avant de toucher à un échantillon.

1. Lecture de la sonie de chaque dixième de seconde du fichier, et de sa LRA.
2. Si elle dépasse la cible, calcul d'une courbe de gain lente : les passages au niveau du haut de la plage gardent leur niveau, ceux du bas sont remontés de ce que la plage doit perdre, et entre les deux en proportion. Plus bas que le bas de la plage, le gain ne monte plus : le silence n'est pas déterré. La courbe est lissée sur 6 secondes (`--range-time`), comme une main sur un fader. Sa force est trouvée par essais sur la sonie du fichier, pas estimée.
3. Application de la courbe, puis limiteur, puis mesure de la LRA du master. Si elle dépasse encore, la courbe est recalculée et le rendu refait, deux fois au plus.

`--range-from loud` baisse les passages forts au lieu de remonter les faibles ; `--range-from both` fait moitié-moitié. Si la cible ne peut pas être atteinte avec des mouvements aussi lents, l'outil le dit en toutes lettres et sort avec le code 3.

Avec `--range`, le delta est ce que le limiteur retire après la courbe de gain : master + delta = le fichier avec son gain et sa courbe.

### Remonter les passages faibles

    oreades-render file.wav --lift 6

`--lift-below`, `--lift-strength`, `--lift-floor` et `--lift-time` correspondent à **Quiet**, **strength**, **Room** et **over** dans l'application.

### Album et proposition

    oreades-render 01.wav 02.wav 03.wav --loudness -16
    oreades-render 01.wav 02.wav 03.wav --suggest

Plusieurs fichiers reçoivent le même gain. `--loudness` cherche celui qui donne la sonie voulue à l'ensemble ; `--suggest` prend le gain et le plafond proposés.

## Compiler

    cmake -S . -B build -A x64
    cmake --build build --config Release --parallel
    ctest --test-dir build -C Release --output-on-failure

`src/Engine.*`, `Pulses`, `Masking`, `Clipper`, `Fft`, `GainSmoother`, `Ring`, `TruePeak`, `Loudness`, `Rider` et `tools/render.cpp` ne dépendent pas de JUCE. `plugin_test image.png` écrit une image de la fenêtre.

JUCE 8 est sous licence AGPLv3 ou commerciale. Police Figtree : SIL Open Font License, voir `assets/Figtree-LICENSE.txt`.
