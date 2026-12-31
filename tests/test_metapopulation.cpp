#include <catch2/catch_test_macros.hpp>
#include "Serina/Metapopulation.hpp"

#include <cmath>

using namespace Serina;

namespace {
    Meta::PlanetLife lifeOn(uint32_t seed, int frequency, unsigned threads = 0) {
        Planet::Settings ps;
        ps.frequency = frequency;
        const Planet::Planet planet(seed, ps);
        Meta::Settings settings;
        settings.threads = threads;
        auto life = Meta::PlanetLife::onPlanet(planet, Simulation::WorldSimulationParameters{}, seed, settings);
        life.seedFounders(planet.homeTile(), 40.0);
        return life;
    }

    /// Effectifs entiers et définis, traits dans [0,1], variances positives.
    bool sound(const Meta::PlanetLife &life) {
        for (size_t t = 0; t < life.tileCount(); ++t)
            for (const auto &p : life.at(static_cast<int>(t))) {
                if (!std::isfinite(p.count) || p.count < 1.5f || !std::isfinite(p.deathRate) || p.deathRate < 0.0f)
                    return false;
                for (size_t k = 0; k < Meta::TRAITS; ++k)
                    if (!(p.mean[k] >= 0.0f && p.mean[k] <= 1.0f) || !(p.var[k] >= 0.0f && p.var[k] <= 1.0f))
                        return false;
            }
        return true;
    }

    size_t occupiedTiles(const Meta::PlanetLife &life) {
        size_t n = 0;
        for (size_t t = 0; t < life.tileCount(); ++t)
            n += life.at(static_cast<int>(t)).empty() ? 0 : 1;
        return n;
    }
}

TEST_CASE("the founders settle their home and spread over the planet", "[metapopulation]") {
    auto life = lifeOn(2, 16);
    const double founders = life.totalPopulation();
    REQUIRE(founders > 0.0);
    const size_t start = occupiedTiles(life);
    life.step(16000.0 / 4);
    life.step(16000.0 / 4);
    life.step(16000.0 / 4);
    life.step(16000.0 / 4);
    CHECK(sound(life));
    CHECK(life.totalPopulation() > 5.0 * founders);
    CHECK(occupiedTiles(life) > 5 * start);
    bool birds = false;
    for (size_t t = 0; t < life.tileCount(); ++t)
        for (const auto &p : life.at(static_cast<int>(t)))
            birds = birds || life.species()[p.species].type == Taxonomy::BiologicalType::BIRD;
    CHECK(birds);
}

TEST_CASE("life only lives where it can", "[metapopulation]") {
    auto life = lifeOn(5, 16);
    for (int i = 0; i < 24; ++i)
        life.step(1000.0);
    for (size_t t = 0; t < life.tileCount(); ++t) {
        const auto &env = life.environment(static_cast<int>(t));
        for (const auto &p : life.at(static_cast<int>(t))) {
            const auto type = life.species()[p.species].type;
            const bool swims = type == Taxonomy::BiologicalType::FISH || type == Taxonomy::BiologicalType::CNIDARIAN;
            const auto suit = Habitat::suitabilityOf(type, env.biome);
            CHECK(((suit.passable && suit.foraging > 0.0) || (swims && env.river)));
        }
    }
}

TEST_CASE("a one-tile strait connects bird populations but a wider one isolates them", "[metapopulation]") {
    const Meta::TileEnvironment land{};
    Meta::TileEnvironment sea;
    sea.biome = Ecosystem::EnvironmentType::OCEAN;
    sea.water = true;
    Meta::Settings settings;
    settings.jumpRate = 0.0; // Tester la connectivité sans les vols aléatoires au large.
    const Simulation::WorldSimulationParameters rules{};
    Meta::PlanetLife life({land, sea, land, sea, sea, land},
                          {{1}, {0, 2}, {1, 3}, {2, 4}, {3, 5}, {4}},
                          {-1, -1, -1, -1, -1, -1}, 1.0, rules, 42, settings);
    const auto birds = life.addSpecies("Canary", Taxonomy::BiologicalType::BIRD, -1, 0);
    life.introduce(birds, 0, 100.0);
    life.introduce(birds, 2, 20.0);
    life.introduce(birds, 5, 20.0);
    life.step(500.0); // Premier bilan d'isolement.

    for (int island : {0, 2, 5}) {
        REQUIRE(life.at(island).size() == 1);
        REQUIRE(life.at(island).front().count >= rules.speciationMinCellPopulation);
    }
    CHECK(life.at(0).front().isolated == 0.0f);
    CHECK(life.at(2).front().isolated == 0.0f);
    CHECK(life.at(5).front().isolated > 0.0f);
}

TEST_CASE("no population becomes negative or undefined on a large planet", "[metapopulation]") {
    // Une tête de pont prise sur une population trop petite a déjà produit des effectifs
    // négatifs puis des variances négatives sur cette planète, vers 5000 ticks.
    auto life = lifeOn(1, 64);
    for (int i = 0; i < 10; ++i) {
        life.step(1000.0);
        REQUIRE(sound(life));
    }
}

TEST_CASE("the life of a planet stays the same from one version to the next", "[metapopulation]") {
    // Comme pour la géographie : la même graine doit raconter la même histoire sous Linux et
    // Windows. Un changement voulu des règles change cette empreinte, à mettre à jour avec lui.
    auto life = lifeOn(42, 16);
    for (int i = 0; i < 8; ++i)
        life.step(1000.0);
    CHECK(life.hash() == 0xe38336c25c92b9f4ULL);
}

TEST_CASE("the history of a planet does not depend on the number of cores", "[metapopulation]") {
    auto alone = lifeOn(3, 32, 1);
    auto together = lifeOn(3, 32, 7);
    for (int i = 0; i < 4; ++i) {
        alone.step(1000.0);
        together.step(1000.0);
    }
    CHECK(alone.hash() == together.hash());
    CHECK(alone.species().size() == together.species().size());
}
