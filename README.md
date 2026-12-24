# Serina

[![CI](https://github.com/SaniAdamou14/Serina/actions/workflows/ci.yml/badge.svg)](https://github.com/SaniAdamou14/Serina/actions/workflows/ci.yml)

An evolutionary ecosystem simulator: a C++20 engine, a Node.js/PostgreSQL API
and a React dashboard. It starts from the premise of *Serina: A World Without
Humans*: five founder species (canaries, tropical fish, crickets, fire ants,
giant land snails) are introduced to an empty world and left to diversify.

The long-term goal is the systemic depth of Dwarf Fortress, applied to
evolution, on the real Earth, with the interface and robustness of RimWorld or
better. The project is far from that today. [`docs/ROADMAP.md`](docs/ROADMAP.md) has the measured
starting point and the plan.


## Screenshots

All captured from the running game, with real engine data.

![The whole planet as a globe of tiles, with real cell data and the atmosphere](docs/images/planet.jpg)

*The planet, as in RimWorld: the engine generates an arc-shaped supercontinent, oceans, islands, climate and
biomes, on as many tiles as chosen when the world is created (2 562 to 655 362 in the interface; shown here, the
smallest). Press P and drag to turn it. Only the marked tile has its map so far: every tile will get its own in a
later step (see docs/PLANET_DESIGN.md).*

![A world seen from above: biomes, plants, creatures and a fire started by lightning](docs/images/map.jpg)

*The whole map. Each creature is a real individual, and plants follow each cell's real level.*

![Canaries, ants, trees and the dead up close](docs/images/creatures.jpg)

*Up close: the dead stay where they fell, turn brown, then leave bones.*

![A fire burning through a cell](docs/images/fire.jpg)

*A fire lit by lightning, not scripted. It burns the plants of the cell and hurts creatures on the ground.*

![The Genetics window and the genome of the canary](docs/images/genome.jpg)

*Genome of a species: the average of its real diploid traits.*

![Population of each species over time](docs/images/graphs.jpg)

*Population by species, recorded by the engine.*

## What works today

**The engine** (`UnifiedWorldSimulator`, `include/Serina/WorldSimulation.hpp`):

- Individuals with diploid genomes (12 traits, crossover, mutation), on a
  12×9 grid of procedurally placed biomes.
- One NEAT brain per lineage, shared by its individuals, driving movement and
  hunting, evasion and foraging effort.
- Foraging with density regulation, predation as an energy transfer, and
  competition between species.
- Speciation when two regional groups of a species stay genetically divergent.
- Full save and resume, bit-identical to a run that was never interrupted.
- A seed gives the same world under GCC and MSVC (`tests/test_determinism.cpp`).
- Life over the whole planet (`include/Serina/Metapopulation.hpp`), not yet shown in the web app: per tile and
  species, a count and the mean and spread of each trait, under the same energy rules as the individuals.
  `tools/serina_meta_bench.cpp` compares both on the same cell.

**The web stack:**

- A map of the real grid and individuals with zoom, overlays, a minimap and
  inspection panels.
- A phylogenetic tree built from real speciation events, a species comparison
  view, an event journal and history charts.
- Live speed control, save and restore.

## Known limitations

These are measured or read from the code. See the roadmap for the details.

- **Adaptation to climate works between species, not inside one**: insulation moves
  towards what the climate demands (mean gap 0.25 without selection, 0.12 with it on
  unseen seeds), but each species lives in a narrow range of climates, so there is no
  measurable local adaptation within a species. Biomes never change.
- **Hunting inside a species follows a fixed rule**: only herbivores (diet below 0.35) can be eaten by their
  own kind. It keeps predators without the runaway to all-meat that used to empty worlds, but it stands in for
  mechanisms that do not exist yet (life stages, disease, prey that fight back).
- **Founder groups still die out early in some worlds**: birds were gone by tick 5,000 in 8 of 24 default
  worlds (5 of 24 before the hunting rule, a gap within noise) and in 1 of 12 benchmark worlds at tick 8,000.
- **Few species**: a split needs real geographic isolation, and a 12×9 map has few real barriers.
- **Several traits have no direct effect on survival** yet: intelligence, hearing,
  camouflage, social behavior and reproduction rate.
- **Climate is measured only on tuning seeds**: latitude, seasons, long cold and warm
  periods, storms and fire are simulated. Local adaptation to temperature appears, but
  the figures have not been checked on unseen seeds yet.
- **The food chain is young**: plants limit each cell, though they stay about 80%
  full. Canaries radiate into about 2 bird species over 20000 ticks, up to 3, holding
  2 diet niches out of 3, never all three.
- **The engine does not scale to a planet**: about 5 µs per individual per tick
  on one core, and 2.7 KB of memory per individual.
- **The API has no authentication**, so it should only run locally.

## Architecture

```
serina_daemon (C++, persistent)
  keeps UnifiedWorldSimulator instances in memory, steps them on its own thread
  TCP JSON-lines on 127.0.0.1:7331
        ^
        | persistent TCP (api/services/daemonClient.js)
        |
api (Node, Express, Socket.IO)
  polls the daemon, stores snapshots and history in PostgreSQL when connected
        |
        | Socket.IO + REST (/api/serina/*, /api/simulations/*)
        v
web (React, TypeScript, Vite)
```

Protocol reference: [`docs/SERINA_DAEMON_PROTOCOL.md`](docs/SERINA_DAEMON_PROTOCOL.md).
Engine design: [`docs/UNIFIED_ENGINE_DESIGN.md`](docs/UNIFIED_ENGINE_DESIGN.md).

## Running it

Build the engine and run its tests:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build --output-on-failure -C Release
```

Start the API and the dashboard:

```bash
npm install   # at the repository root, this installs the api and web workspaces
npm run dev   # api on port 3001, web on port 3000
```

`npm run dev` rebuilds `serina_daemon` when the C++ code is newer than the executable, and the
API starts it if it is not already running. An engine with the wrong protocol version is refused.

PostgreSQL is optional. Without it, live simulation still works, but history
and saved simulations are unavailable. Connection settings are in
`api/.env.example`.

## Changing the model

`tests/test_determinism.cpp` pins a hash of the world produced by one seed. When
you change the model on purpose, update that value in the same commit, and check
that CI gives the same value on Linux and Windows. Use `Det::` from
`include/Serina/DeterministicRandom.hpp` instead of `std::` distributions,
`std::shuffle`, `std::exp` or `std::tanh`, and don't let results depend on the
iteration order of an `unordered_map`.

## License

MIT, see [`LICENSE`](LICENSE).
