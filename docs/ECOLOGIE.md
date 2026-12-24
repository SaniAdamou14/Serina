# L'écologie : ce que fait la vie, ce que fait Serina, ce que fait le moteur

Document de travail. La barre fixée par le propriétaire : au moins la rigueur de l'étude *World of Serina* et
de la vidéo d'Ego, *Serina : Le Grand Simulateur d'Évolution*, en s'appuyant sur ce que l'évolution a fait
dans la réalité.

Origine des affirmations : **[V]** transcription de la vidéo, lue en entier ; **[S]** pages du site de l'étude,
lues à travers des résumés automatiques, à vérifier sur la page avant de les citer ; **[L]** travaux
scientifiques, vus par extraits de recherche et non lus en entier ; **[C]** connaissances générales, à sourcer ;
**[M]** mesuré dans ce dépôt.

## Les mondes qui se vidaient, ou perdaient leurs prédateurs

- [M] 90 à 97 % des rencontres de chasse ont lieu avec un membre de sa propre espèce : les espèces vivent
  séparées.
- [M] Avec l’ancienne règle (est une proie tout semblable un peu moins carnivore), plus un animal est
  carnivore, plus il élève de petits : le régime glisse vers la viande jusqu'à l'extinction.
- [M] Sans cannibalisme, les mondes durent, mais les carnivores disparaissent : chasser les autres espèces,
  trop rares à côté d'eux, ne rapporte rien.
- [L] C'est un « suicide évolutif » : un trait avantageux pour l'individu mène la population à sa perte
  ([Dercole et Rinaldi](https://pure.iiasa.ac.at/6731)).

Une règle n'est acceptée que si elle remplit les quatre conditions, fixées avant les essais :

1. aucun des 8 mondes d'une case ne se vide à 60 000 ticks, et le monde par défaut garde ses oiseaux ;
2. une niche carnivore dans autant de graines qu'aujourd'hui, et des proies tuées du même ordre ;
3. le régime moyen se stabilise au lieu de monter sans fin ;
4. les trois tiennent sur des graines qui n'ont pas servi à choisir la règle.

### Essais (2026-12-24)

| Frein essayé | Résultat [M] |
|---|---|
| Aucun cannibalisme | les mondes durent, les carnivores disparaissent |
| Chasse entre espèces plus efficace (x2, x4), proie cherchée hors de l'espèce | les carnivores ne reviennent pas |
| Blessure, taille, famille, mort au combat, maladie, meute (formes simples) | la course continue, ou les carnivores restent très rares |
| Jeunes seuls comme proies | les carnivores disparaissent |
| Herbivores seuls comme proies (régime < 0,35) | carnivores conservés ; 6 mondes d'une case sur 8 durent 60 000 ticks |
| + refuge des plantes (10 % hors d'atteinte) | 7 sur 8 |
| + vieillesse variable (durée de vie ±30 %) | 8 sur 8, régime stable entre 0,42 et 0,49 |

Les deux mondes qui se vidaient avec le seuil seul ne mouraient pas de la chasse : surpâturage, plus aucune
naissance, puis une génération entière mourait de vieillesse au même moment.

### La règle retenue, mesurée sur le moteur réel

Au sein d'une espèce, seuls les herbivores (régime sous 0,35) sont des proies, d'un animal plus carnivore qu'eux
d'au moins 0,1 (`preyDietMax`, `preyDietGap`). Chaque individu vit sa durée de vie à 30 % près, tirée à la
naissance et sauvegardée.

| Mesure [M] | Ancienne règle | Nouvelle |
|---|---|---|
| Mondes d'une case vivants à 60 000 ticks (16) | 0 sur 8 essayés | 16 sur 16, régime 0,41 à 0,54 |
| Graines 401 à 412, 8000 ticks : deux niches ou plus | 9 sur 12 | 11 sur 12 |
| Graines 401 à 412 : mondes avec oiseaux / poissons | 9 / 7 | 11 / 11 |
| Graines 401 à 412 : proies tuées (médiane) | 5451 | 5724 |
| Graines 401 à 412 : étendue des régimes chez les oiseaux (médiane) | 0,41 | 0,16 |
| Monde par défaut, graines 11 à 34, 5000 ticks : sans oiseaux / sans poissons | 5 / 5 | 8 / 4 |
| Planètes 11 à 18, 40 000 ticks : oiseaux vivants | | 8 sur 8, régime 0,43 à 0,50 |

Le monde par défaut du moteur individuel n'a pas été mené aux 40 000 ticks prévus, faute de mémoire sur la
machine de développement : la graine 14 garde ses oiseaux à 30 000 ticks (715, en hausse), les graines 11 à 13
à 10 000 ticks. Aucune comparaison de l'ancienne règle n'a été faite à ces durées.

Ce que la règle ne règle pas :

- les groupes fondateurs s'éteignent encore tôt dans une partie des mondes, à peu près aussi souvent qu'avant ;
- les oiseaux couvrent moins de régimes différents ;
- la métapopulation s'écarte davantage des individus sur les effectifs (voir
  [PLANET_DESIGN.md](PLANET_DESIGN.md)) ;
- le seuil de 0,35 est une règle posée, pas un mécanisme : dans la nature, c'est le coût et le risque de
  chasser un semblable qui limitent. Les stades de vie, les maladies et la défense des proies devront le
  remplacer.

La maladie, la meute et la famille n'ont été essayées que sous une forme rudimentaire, comme freins. Elles
restent à faire comme systèmes complets.

## Ce que fait la vie réelle

| Fait | Origine | Dans le moteur |
|---|---|---|
| Le cannibalisme est surtout asymétrique : le grand mange le petit ou le jeune | [L] [Polis 1981](https://polydora.github.io/General-ecology/Literature/polis1981%20evolution%20of%20cannibalism.pdf) | non : l'âge et la taille ne comptent pas |
| Il monte avec la faim et la densité | [L] Fox 1975, Polis 1981 | en partie : on ne chasse qu'affamé |
| Manger sa famille coûte ; certains la reconnaissent | [L] [Riesch et al. 2022](https://gambusia.zo.ncsu.edu/Riesch%20et%20al%202022.pdf), Pfennig | non |
| Il peut transmettre des maladies | [L] mêmes sources | non |
| La proie se défend et peut blesser ou tuer | [C] | non : une chasse ratée ne coûte rien |
| La chasse en groupe permet de prendre plus gros que soi | [L] [Hansen 2023](https://onlinelibrary.wiley.com/doi/10.1111/brv.12973) | non |
| La chasse en groupe peut aussi épuiser les proies et s'éteindre | [L] modèles proie-prédateur | non |
| Une maladie se transmet d'autant mieux que la densité est forte | [L] Anderson et May | non |
| Virulence et transmission se paient l'une l'autre ; résister coûte | [L] | non |
| La taille du prédateur borne celle de la proie | [C] | non |

## Ce que montre Serina

| Fait | Origine | Dans le moteur |
|---|---|---|
| La première prédation est le vol d'œufs au sol, par des canaris insectivores | [V] | non : ni œufs ni nids |
| Les petits meurent massivement (85 % en trois semaines chez les grands oiseaux des îles) | [V] | non : un petit est aussi solide qu'un adulte |
| Parents qui protègent, qui nourrissent ; le gigantisme met l'adulte à l'abri | [V] [S] | non |
| Sans prédateur, le vol se perd et la taille grandit | [V] | pas encore de vol héritable |
| Arbres et brouteurs grandissent l'un contre l'autre | [V] | non : les plantes sont un stock |
| Mutualisme (oiseaux nettoyeurs de géants) | [V] [S] | non |
| Parasitisme de couvée et mimétisme, course aux armements | [V] | non |
| La vie aquatique vient de la nourriture ; convergence entre oiseaux, mollusques et poissons | [V] | en partie : pas de passage progressif à l'eau |
| Cerveau petit et dense, une intelligence rare | [V] | cerveau sans poids ni coût |
| Une espèce intelligente anéantie par les maladies d'un milieu devenu humide | [V] | non : aucun pathogène |
| Désert d'ombre qui redevient forêt | [V] | relief et pluie faits, climat qui change à faire |
| Petits prédateurs en meute, sur des proies bien plus grosses | [S] | non |
| Défenses : troupeau, petits au centre, cornes, fuite, charge | [S] | en partie : vitesse ou résistance |
| Contre les géants, les parasites comptent plus que les prédateurs | [S] | non |
| Décomposeurs introduits dès le départ pour recycler | [S] | en partie : les cadavres se décomposent tout seuls |

## Ordre des travaux

1. **Les mondes qui se vidaient** : réglé par la règle ci-dessus.
2. **Les âges de la vie** : œufs ou petits vulnérables, soins parentaux, compromis entre nombre et soin.
3. **Les maladies** : agents (virus, bactéries, parasites) avec transmission, virulence et résistance
   héritable, propres aux milieux.
4. **Attaque et défense** : blessures, meutes, troupeaux.
5. **Relations** : mutualisme, parasitisme, plantes qui évoluent.

Chaque mécanisme doit exister aux deux échelles (individus et métapopulation) et être mesuré avant et après.

## Les âges de la vie

Aujourd'hui un animal est adulte à 10 ticks et naît à sa taille adulte : il n'y a pas de jeunesse. La durée
prévue va de 500 à 2000 ticks selon la longévité, à 30 % près selon l'individu, et la faim, la chasse et les
catastrophes en abrègent beaucoup.

Premier pas : une maturité proportionnelle à la longévité (`maturityShare`) et une croissance depuis une petite
taille (`newbornSize`). Un jeune attaque moins, fuit moins vite, coûte moins et fait un moindre repas. Neutre
par défaut tant que ces conditions, fixées avant les essais, ne sont pas remplies sur des graines neuves :

1. les oiseaux et les poissons ne disparaissent pas dans plus de mondes qu'aujourd'hui ;
2. au moins deux niches dans autant de mondes qu'aujourd'hui ;
3. les jeunes meurent nettement plus que les adultes ;
4. les mondes d'une case durent toujours 60 000 ticks.

Ensuite la maturité devra devenir un trait héritable : là où l'on meurt jeune, se reproduire tôt doit payer.

