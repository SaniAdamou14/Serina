#include <catch2/catch_test_macros.hpp>
#include "Serina/Planet.hpp"
#include <map>
#include <set>

using namespace Serina;

namespace {
    /// FNV-1a sur les octets, identique à celui que le client web applique à sa grille.
    uint32_t fnv1a(uint32_t h, const void *data, size_t size) {
        const unsigned char *bytes = static_cast<const unsigned char *>(data);
        for (size_t i = 0; i < size; ++i) {
            h ^= bytes[i];
            h *= 16777619u;
        }
        return h;
    }
    constexpr uint32_t FNV_START = 2166136261u;
}

TEST_CASE("the default planet stays the same from one version to the next", "[planet]") {
    Planet::Planet planet(42);
    uint32_t h = FNV_START;
    for (const auto &t : planet.tiles()) {
        h = fnv1a(h, t.center.data(), sizeof(double) * 3);
        for (int n : t.neighbors)
            h = fnv1a(h, &n, sizeof n);
        h = fnv1a(h, &t.elevationKm, sizeof t.elevationKm);
        h = fnv1a(h, &t.temperature, sizeof t.temperature);
        h = fnv1a(h, &t.rainfall, sizeof t.rainfall);
        const int biome = static_cast<int>(t.biome);
        h = fnv1a(h, &biome, sizeof biome);
        h = fnv1a(h, &t.plate, sizeof t.plate);
        h = fnv1a(h, &t.downstream, sizeof t.downstream);
    }
    CHECK(h == 0x4dbe12fdu);
}

TEST_CASE("the geodesic grid numbering is the one the web client rebuilds", "[planet]") {
    Planet::Settings settings;
    settings.frequency = 4;
    Planet::Planet planet(1, settings);
    uint32_t h = FNV_START;
    for (const auto &t : planet.tiles())
        h = fnv1a(h, t.center.data(), sizeof(double) * 3);
    for (const auto &triangle : planet.triangles())
        h = fnv1a(h, triangle.data(), sizeof(int) * 3);
    CHECK(h == 0x23f36730u);
}

TEST_CASE("the planet is tiled by hexagons and twelve pentagons", "[planet]") {
    Planet::Settings settings;
    settings.frequency = 8;
    Planet::Planet planet(42, settings);
    const auto &tiles = planet.tiles();
    REQUIRE(tiles.size() == static_cast<size_t>(10 * 8 * 8 + 2));

    int pentagons = 0;
    for (size_t i = 0; i < tiles.size(); ++i) {
        const auto &t = tiles[i];
        CHECK((t.neighbors.size() == 5 || t.neighbors.size() == 6));
        pentagons += t.neighbors.size() == 5 ? 1 : 0;
        // Les voisinages sont réciproques.
        for (int n : t.neighbors) {
            const auto &back = tiles[n].neighbors;
            CHECK(std::find(back.begin(), back.end(), static_cast<int>(i)) != back.end());
        }
        const double len2 = t.center[0] * t.center[0] + t.center[1] * t.center[1] + t.center[2] * t.center[2];
        CHECK(std::abs(len2 - 1.0) < 1e-9);
    }
    CHECK(pentagons == 12);
}

TEST_CASE("a seed always gives the same planet, another seed another one", "[planet]") {
    Planet::Planet a(7), b(7), c(8);
    REQUIRE(a.tiles().size() == b.tiles().size());
    bool sameAsOther = true;
    for (size_t i = 0; i < a.tiles().size(); ++i) {
        CHECK(a.tiles()[i].biome == b.tiles()[i].biome);
        CHECK(a.tiles()[i].elevationKm == b.tiles()[i].elevationKm);
        sameAsOther = sameAsOther && a.tiles()[i].water == c.tiles()[i].water;
    }
    CHECK_FALSE(sameAsOther);
}

TEST_CASE("land, climate and biomes follow the physics of a world", "[planet]") {
    Planet::Planet planet(3);
    CHECK(std::abs(planet.landShare() - planet.settings().landFraction) < 0.02);

    double equator = 0.0, pole = 0.0;
    int equatorN = 0, poleN = 0;
    std::set<Ecosystem::EnvironmentType> biomes;
    for (const auto &t : planet.tiles()) {
        biomes.insert(t.biome);
        if (t.water)
            continue;
        if (std::abs(t.center[1]) < 0.2) { equator += t.temperature; equatorN++; }
        if (std::abs(t.center[1]) > 0.85) { pole += t.temperature; poleN++; }
        // Un désert est sec, une forêt tropicale chaude et humide.
        if (t.biome == Ecosystem::EnvironmentType::DESERT)
            CHECK(t.rainfall < 320.0);
        if (t.biome == Ecosystem::EnvironmentType::TROPICAL) {
            CHECK(t.temperature > 20.0);
            CHECK(t.rainfall > 1500.0);
        }
    }
    if (equatorN > 0 && poleN > 0)
        CHECK(equator / equatorN > pole / poleN);
    CHECK(biomes.count(Ecosystem::EnvironmentType::OCEAN) == 1);
    CHECK(biomes.size() >= 5);
}

TEST_CASE("nearest tile finds the tile under a point", "[planet]") {
    Planet::Planet planet(5);
    for (size_t i = 0; i < planet.tiles().size(); i += 97)
        CHECK(planet.nearestTile(planet.tiles()[i].center) == static_cast<int>(i));
}

TEST_CASE("mountains rise where plates push against each other", "[planet]") {
    Planet::Settings settings;
    settings.frequency = 32;
    Planet::Planet planet(7, settings);
    const auto &tiles = planet.tiles();
    CHECK(planet.plates().size() == 12);
    std::set<int> plates;
    std::set<Planet::Boundary> boundaries;
    std::vector<size_t> convergent;
    for (size_t i = 0; i < tiles.size(); ++i) {
        plates.insert(tiles[i].plate);
        boundaries.insert(tiles[i].boundary);
        if (tiles[i].boundary == Planet::Boundary::CONVERGENT)
            convergent.push_back(i);
    }
    CHECK(plates.size() == 12);
    CHECK(boundaries.size() == 4);

    int mountains = 0, nearConvergent = 0;
    for (const auto &t : tiles) {
        if (t.water || t.elevationKm <= 2.0)
            continue;
        ++mountains;
        for (size_t c : convergent) {
            double d2 = 0.0;
            for (int axis = 0; axis < 3; ++axis)
                d2 += (tiles[c].center[axis] - t.center[axis]) * (tiles[c].center[axis] - t.center[axis]);
            if (d2 < 0.12 * 0.12) {
                ++nearConvergent;
                break;
            }
        }
    }
    REQUIRE(mountains > 50);
    CHECK(nearConvergent > 0.95 * mountains);
}

TEST_CASE("every land drains to water, and rivers only grow downstream", "[planet]") {
    Planet::Settings settings;
    settings.frequency = 32;
    Planet::Planet planet(301, settings);
    const auto &tiles = planet.tiles();
    int rivers = 0, lakes = 0, sinks = 0;
    for (size_t i = 0; i < tiles.size(); ++i) {
        const auto &t = tiles[i];
        rivers += !t.water && t.flow >= Planet::RIVER_FLOW ? 1 : 0;
        lakes += t.water && t.biome == Ecosystem::EnvironmentType::FRESHWATER ? 1 : 0;
        if (t.downstream < 0) {
            // Une rivière ne s'arrête sur terre qu'au fond d'une cuvette, plus bas que ses voisines.
            if (!t.water)
                for (int n : t.neighbors)
                    CHECK(tiles[n].elevationKm >= t.elevationKm);
            sinks += t.water ? 0 : 1;
            continue;
        }
        CHECK(std::find(t.neighbors.begin(), t.neighbors.end(), t.downstream) != t.neighbors.end());
        CHECK(tiles[t.downstream].flow >= t.flow);
        // Pas de boucle : on arrive à la mer.
        size_t steps = 0;
        for (int at = t.downstream; tiles[at].downstream >= 0 && steps <= tiles.size(); at = tiles[at].downstream)
            ++steps;
        CHECK(steps <= tiles.size());
    }
    CHECK(rivers > 20);
    CHECK(lakes > 20);
    CHECK(sinks > 0); // dans les déserts, l'eau s'évapore avant d'atteindre la mer
}

TEST_CASE("mountains catch the rain: their downwind side is drier", "[planet]") {
    double windward = 0.0, leeward = 0.0;
    int samples = 0;
    for (uint32_t seed : {1u, 3u, 7u, 42u, 301u}) {
        Planet::Settings settings;
        settings.frequency = 32;
        Planet::Planet planet(seed, settings);
        for (const auto &t : planet.tiles()) {
            const double lat = std::abs(t.center[1]); // sinus de la latitude
            const bool trades = lat < 0.4, westerlies = lat > 0.55 && lat < 0.75;
            if (t.water || t.elevationKm < 2.0 || !(trades || westerlies))
                continue;
            // Les alizés viennent de l'est, les vents d'ouest de l'ouest.
            const double step = trades ? 0.08 : -0.08;
            const double ex = t.center[2], ez = -t.center[0], el = std::sqrt(ex * ex + ez * ez);
            auto besides = [&](double s) {
                Planet::Vec3 q{t.center[0] + s * ex / el, t.center[1], t.center[2] + s * ez / el};
                const double length = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
                return planet.nearestTile({q[0] / length, q[1] / length, q[2] / length});
            };
            const auto &up = planet.tiles()[besides(step)], &down = planet.tiles()[besides(-step)];
            if (up.water || down.water || up.elevationKm > 1.5 || down.elevationKm > 1.5)
                continue;
            windward += up.rainfall;
            leeward += down.rainfall;
            ++samples;
        }
    }
    REQUIRE(samples > 30);
    CHECK(windward > 1.2 * leeward);
}
