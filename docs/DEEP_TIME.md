# Le temps profond : géologie, climat, vie et intelligence

Conçu le 2026-12-23 à la demande du propriétaire : une simulation complète, du premier canari à la fin, avec la fonte
des glaciers, la dérive des plaques, les catastrophes, des évolutions complexes et, rarement, une forme
d'intelligence. Ce document décrit comment ; presque rien n'est encore codé.

## Où en est le moteur

Le relief de la planète naît de plaques tectoniques, encore fixes, avec des vents, une ombre des pluies, des rivières
et des lacs (voir [PLANET_DESIGN.md](PLANET_DESIGN.md)). Sur la carte : saisons, époques climatiques (jusqu'à ±8 °C tous les 30 000 ticks), orages qui se déplacent et
incendies que la foudre allume ; le joueur peut en plus déclencher orage, feu, météorite, changement de climat et ajout
d'espèces. Il n'y a **ni dérive des plaques, ni glaciers, ni niveau de la mer variable, ni volcans**. Chaque espèce a un petit réseau de
neurones qui évolue et guide déplacement, chasse, fuite et cueillette ; le trait « intelligence » du génome se transmet
mais n'a ni effet ni coût, et il n'y a pas de culture.

## Le principe : un état, des conséquences

La planète garde un **état** que le temps modifie : les plaques (leur croûte et leur rotation), l'altitude, la glace, le
CO2 et le niveau de la mer. L'eau, la température, la pluie, les rivières et les biomes se **recalculent** depuis cet
état. La géologie n'a qu'à faire évoluer l'état ; le climat et la vie suivent. C'est pourquoi le relief naît déjà des
plaques : la dérive n'aura qu'à les faire tourner.

## Deux horloges

- **La carte ouverte** vit au jour le jour, individu par individu, comme aujourd'hui.
- **La planète** avance par grands pas, d'une génération à plusieurs milliers d'années (réglable), avec des populations
  résumées. Des millions d'années deviennent des milliers de pas. Le joueur peut « laisser passer les âges » : seule la
  planète avance alors.

## La géologie

| Processus | Mécanisme | Ce que la vie subit |
|---|---|---|
| Tectonique | Chaque plaque tourne autour d'un axe, à quelques cm par an. Sa croûte reste dans son propre repère et on la relit à chaque pas : les erreurs ne s'accumulent pas. Deux plaques au même endroit : collision ; aucune : océan neuf | Continents qui se séparent ou se rejoignent, isolement, invasions |
| Montagnes et érosion | Les collisions élèvent, la pluie et la pente usent | Barrières, altitudes froides, rivières neuves |
| Volcans | Aux zones de subduction et sur des points chauds (chapelets d'îles) ; rares épanchements géants | Îles neuves ; hivers puis réchauffement, extinctions de masse |
| Climat long | CO2 ajouté par les volcans, retiré par l'altération des roches (un thermostat) ; cycles orbitaux périodiques ; position des continents | Âges chauds et âges froids |
| Glaciers et mer | La neige qui ne fond pas l'été s'accumule ; la glace renvoie la lumière et refroidit encore ; l'eau stockée fait baisser la mer (environ 120 m au dernier maximum glaciaire terrestre), la fonte la fait remonter | Ponts entre les terres, puis îles isolées et côtes noyées |
| Météorites | Tirées au sort, rares, de tailles variées | Extinctions, puis radiations des survivants |

Aucun de ces événements n'est daté à l'avance : ils viennent de l'état de la planète et d'un tirage fixé par la graine.

## La vie au temps long

La métapopulation de [PLANET_DESIGN.md](PLANET_DESIGN.md) : sur chaque tuile et pour chaque espèce, un effectif, la
moyenne et la variance de chaque trait. La sélection suit les mêmes coûts que les individus (équation du sélectionneur,
variance entretenue par les mutations), avec la dérive des petits effectifs, la migration freinée par les vraies
barrières (mer, montagnes, glace), la spéciation par isolement et l'extinction. Le vol et la vie aquatique deviennent
des traits héritables, avec leurs coûts.

## L'intelligence : possible, rare, jamais écrite

- **Le cerveau coûte** de l'énergie, et du poids pour qui vole.
- **Il rapporte** quand le milieu change souvent, quand la vie est sociale et longue, avec des soins aux petits.
- **Au-delà d'un seuil, l'apprentissage social** : une culture propre à chaque population, qui s'accumule si la
  population est grande et connectée, et se perd quand elle s'isole ou s'effondre.
- **Des outils** demandent de quoi manipuler (bec, patte, langue), un trait héritable de plus.
- Une lignée intelligente est une culture cumulative qui dure. On ne la programme pas, on **compte** : sur beaucoup de
  mondes et de très longues durées, combien la voient apparaître. Rare, mais pas impossible.

## La mémoire du monde

Comme le mode Légendes de Dwarf Fortress : chaque isthme, glaciation, extinction, radiation et naissance d'une culture
est consigné, avec ses causes, et les âges prennent un nom d'après ce qui s'y passe.

## Comment on saura que ça marche

- L'eau se conserve (océans et glace), le résultat est identique sous Linux et Windows, quel que soit le nombre de
  cœurs, et la sauvegarde reprend exactement.
- Sur des graines neuves : part des mondes qui connaissent une glaciation, une extinction de masse suivie d'une
  radiation, une culture ; diversité des histoires d'un monde à l'autre.
- Le coût d'un pas, sur une petite et sur une grosse machine.

## Ordre de travail

1. Planète vaste (taille réglable, affichage à toute échelle). **Fait.**
2. Relief né des plaques, rivières, vents et pluie, construit pour pouvoir bouger. **Fait.**
3. Métapopulation, validée contre le moteur individuel sur une même tuile.
4. La planète vivante sur le globe : lecture, pause, répartition des espèces.
5. Temps profond : dérive, érosion, climat long, glaciers, mer, volcans, météorites.
6. Ouvrir une tuile et sa carte locale.
7. Vol et vie aquatique héritables.
8. Cerveau, culture et intelligence ; puis fresques et légendes.
