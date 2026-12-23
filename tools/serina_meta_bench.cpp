// Banc de la métapopulation : la même case, simulée individu par individu puis en population,
// sur les mêmes graines. Il dit où les deux échelles racontent la même histoire, et de combien
// elles s'écartent. Le rapport des effectifs ne compte que les milieux habités par les deux
// (au moins 10 individus en moyenne) : un milieu vide d'un côté compte dans l'écart de survie.
//
//   serina_meta_bench [première graine] [nombre de graines] [ticks]

#include "Serina/Metapopulation.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace Serina;
using Biome = Ecosystem::EnvironmentType;
using Trait = Genetics::TraitType;

namespace
{
    constexpr int GROUPS = 4;
    const Taxonomy::BiologicalType GROUP[GROUPS] = {Taxonomy::BiologicalType::BIRD, Taxonomy::BiologicalType::FISH,
                                                    Taxonomy::BiologicalType::ARTHROPOD, Taxonomy::BiologicalType::MOLLUSC};
    const char *GROUP_NAME[GROUPS] = {"oiseaux", "poissons", "arthropodes", "mollusques"};
    constexpr Trait SHOWN[] = {Trait::ENERGY_EFFICIENCY, Trait::SIZE, Trait::INSULATION, Trait::DIET,
                               Trait::REPRODUCTION_RATE, Trait::LONGEVITY, Trait::SPEED, Trait::RESISTANCE};
    const char *SHOWN_NAME[] = {"efficacité", "taille", "isolation", "régime", "reproduction", "longévité", "vitesse", "résistance"};
    constexpr int SHOWN_COUNT = 8;

    struct Result
    {
        double population[GROUPS] = {};            ///< moyenne après le premier quart de la durée
        bool alive[GROUPS] = {};                   ///< à la fin
        double traits[GROUPS][SHOWN_COUNT] = {};   ///< moyenne normalisée à la fin
        double spread[SHOWN_COUNT] = {};           ///< écart type au sein d'une espèce, chez les individus
        double spreadWeight = 0.0;
    };

    int groupOf(Taxonomy::BiologicalType type)
    {
        for (int g = 0; g < GROUPS; ++g)
            if (GROUP[g] == type)
                return g;
        return 0;
    }

    double normalized(const Genetics::AdvancedGenome &genome, Trait trait)
    {
        const auto &b = Genetics::TRAIT_BOUNDS[static_cast<size_t>(trait)];
        return (genome.getTrait(trait) - b.min) / (b.max - b.min);
    }

    Result individuals(Biome biome, uint32_t seed, int ticks)
    {
        Simulation::WorldSimulationParameters params;
        params.gridWidth = 1;
        params.gridHeight = 1;
        params.latitudeRange = 0.0;
        params.seasonAmplitude = 0.0;
        params.climateEpochAmplitude = 0.0;
        params.stormCount = 0;
        Simulation::UnifiedWorldSimulator world(params, seed);
        world.setEnvironment(0, 0, biome);
        world.seedFounderSpecies(40);

        std::map<std::string, int> groups = {{"Serinus canaria", 0}, {"Xiphophorus hellerii", 1},
                                             {"Gryllus seriensis", 2}, {"Solenopsis invicta", 2}, {"Achatina fulica", 3}};
        // Une espèce née d'une scission garde le groupe de sa mère.
        const auto group = [&](const std::string &species)
        {
            auto it = groups.find(species);
            if (it == groups.end())
            {
                for (const auto &l : world.getLineageSnapshots())
                    groups[l.speciesName] = groupOf(l.biologicalType);
                it = groups.find(species);
            }
            return it == groups.end() ? 0 : it->second;
        };

        Result out;
        int samples = 0;
        for (int t = 1; t <= ticks; ++t)
        {
            world.step();
            if (t % 250 == 0 && t > ticks / 4)
            {
                for (const auto &organism : world.organisms())
                    out.population[group(organism.getSpecies())] += 1.0;
                ++samples;
            }
        }
        for (auto &p : out.population)
            p /= std::max(samples, 1);

        double count[GROUPS] = {};
        std::map<std::string, std::vector<const Evolution::Organism *>> bySpecies;
        for (const auto &organism : world.organisms())
        {
            const int g = group(organism.getSpecies());
            out.alive[g] = true;
            for (int k = 0; k < SHOWN_COUNT; ++k)
                out.traits[g][k] += normalized(organism.getGenome(), SHOWN[k]);
            count[g] += 1.0;
            bySpecies[organism.getSpecies()].push_back(&organism);
        }
        for (int g = 0; g < GROUPS; ++g)
            for (auto &v : out.traits[g])
                v /= std::max(count[g], 1.0);

        for (const auto &[name, members] : bySpecies)
        {
            if (members.size() < 10)
                continue;
            for (int k = 0; k < SHOWN_COUNT; ++k)
            {
                double sum = 0.0, square = 0.0;
                for (const auto *o : members)
                {
                    const double x = normalized(o->getGenome(), SHOWN[k]);
                    sum += x;
                    square += x * x;
                }
                const double mean = sum / members.size();
                out.spread[k] += std::sqrt(std::max(square / members.size() - mean * mean, 0.0)) * members.size();
            }
            out.spreadWeight += static_cast<double>(members.size());
        }
        return out;
    }

    Result population(Biome biome, uint32_t seed, int ticks, const Meta::Settings &settings)
    {
        const Environment::SerinaEnvironmentManager definitions(seed);
        const auto *env = definitions.getEnvironment(biome);
        Meta::TileEnvironment tile;
        tile.biome = biome;
        tile.temperature = env->climate.temperature;
        tile.precipitation = env->climate.precipitation;
        tile.water = biome == Biome::OCEAN || biome == Biome::FRESHWATER;
        Meta::PlanetLife life({tile}, {{}}, {-1}, 1.0, Simulation::WorldSimulationParameters{}, seed, settings);
        life.seedFounders(0, 40.0);

        Result out;
        int samples = 0;
        for (int t = 250; t <= ticks; t += 250)
        {
            life.step(250.0);
            if (t > ticks / 4)
            {
                for (const auto &p : life.at(0))
                    out.population[groupOf(life.species()[p.species].type)] += p.count;
                ++samples;
            }
        }
        for (auto &p : out.population)
            p /= std::max(samples, 1);

        double count[GROUPS] = {};
        for (const auto &p : life.at(0))
        {
            const int g = groupOf(life.species()[p.species].type);
            out.alive[g] = true;
            for (int k = 0; k < SHOWN_COUNT; ++k)
                out.traits[g][k] += static_cast<double>(p.count) * p.mean[static_cast<size_t>(SHOWN[k])];
            count[g] += p.count;
        }
        for (int g = 0; g < GROUPS; ++g)
            for (auto &v : out.traits[g])
                v /= std::max(count[g], 1.0);
        return out;
    }
}

int main(int argc, char **argv)
{
    const uint32_t first = argc > 1 ? static_cast<uint32_t>(std::atoi(argv[1])) : 1;
    const int seeds = argc > 2 ? std::atoi(argv[2]) : 8;
    const int ticks = argc > 3 ? std::atoi(argv[3]) : 12000;
    const std::pair<Biome, const char *> biomes[] = {
        {Biome::GRASSLAND, "prairie"}, {Biome::FOREST, "forêt"}, {Biome::WETLAND, "marais"},
        {Biome::TROPICAL, "tropiques"}, {Biome::FRESHWATER, "eau douce"}, {Biome::OCEAN, "océan"},
        {Biome::DESERT, "désert"}, {Biome::ARCTIC, "arctique"}};

    double ratios = 0.0, gaps = 0.0, survivalGap = 0.0;
    int ratioCount = 0, gapCount = 0, survivalCount = 0;
    double spreads[SHOWN_COUNT] = {}, spreadWeight = 0.0;
    double traitGap[SHOWN_COUNT] = {};
    int traitGapCount = 0;
    std::string apart;
    for (const auto &[biome, name] : biomes)
    {
        double popI = 0.0, popM = 0.0, popGI[GROUPS] = {}, popGM[GROUPS] = {};
        double traitsI[GROUPS][SHOWN_COUNT] = {}, traitsM[GROUPS][SHOWN_COUNT] = {};
        int aliveI[GROUPS] = {}, aliveM[GROUPS] = {}, both[GROUPS] = {};
        for (uint32_t seed = first; seed < first + static_cast<uint32_t>(seeds); ++seed)
        {
            const Result a = individuals(biome, seed, ticks);
            const Result b = population(biome, seed, ticks, Meta::Settings{});
            for (int k = 0; k < SHOWN_COUNT; ++k)
                spreads[k] += a.spread[k];
            spreadWeight += a.spreadWeight;
            for (int g = 0; g < GROUPS; ++g)
            {
                popGI[g] += a.population[g];
                popGM[g] += b.population[g];
                popI += a.population[g];
                popM += b.population[g];
                aliveI[g] += a.alive[g];
                aliveM[g] += b.alive[g];
                if (a.alive[g] && b.alive[g])
                {
                    ++both[g];
                    for (int k = 0; k < SHOWN_COUNT; ++k)
                    {
                        traitsI[g][k] += a.traits[g][k];
                        traitsM[g][k] += b.traits[g][k];
                    }
                }
            }
        }
        std::printf("%-10s effectif individus %6.0f | population %6.0f\n", name, popI / seeds, popM / seeds);
        if (popI / seeds >= 10.0 && popM / seeds >= 10.0)
        {
            ratios += std::abs(Det::log((popM / seeds) / (popI / seeds)));
            ++ratioCount;
        }
        else if (popI + popM > 0.0)
            apart += " " + std::string(name) + " " + std::to_string(static_cast<int>(popI / seeds + 0.5)) + "|" +
                     std::to_string(static_cast<int>(popM / seeds + 0.5));
        for (int g = 0; g < GROUPS; ++g)
        {
            if (aliveI[g] + aliveM[g] == 0)
                continue;
            survivalGap += std::abs(aliveI[g] - aliveM[g]) / static_cast<double>(seeds);
            ++survivalCount;
            std::printf("  %-12s vivants %d|%d  effectif %4.0f|%4.0f", GROUP_NAME[g], aliveI[g], aliveM[g], popGI[g] / seeds, popGM[g] / seeds);
            if (both[g] > 0)
                for (int k = 0; k < SHOWN_COUNT; ++k)
                {
                    const double i = traitsI[g][k] / both[g], m = traitsM[g][k] / both[g];
                    std::printf("  %s %.2f|%.2f", SHOWN_NAME[k], i, m);
                    gaps += std::abs(i - m) * both[g];
                    gapCount += both[g];
                    traitGap[k] += (m - i) * both[g];
                }
            traitGapCount += both[g];
            std::printf("\n");
        }
    }
    std::printf("\nBiais moyen (population - individus) :");
    for (int k = 0; k < SHOWN_COUNT; ++k)
        std::printf("  %s %+.3f", SHOWN_NAME[k], traitGap[k] / std::max(traitGapCount, 1));
    std::printf("\nDispersion chez les individus :");
    for (int k = 0; k < SHOWN_COUNT; ++k)
        std::printf("  %s %.3f", SHOWN_NAME[k], spreads[k] / std::max(spreadWeight, 1.0));
    std::printf("\nÉcarts : effectif x%.2f, survie %.2f, traits %.3f (échelle 0..1)\n",
                Det::exp(ratios / std::max(ratioCount, 1)), survivalGap / std::max(survivalCount, 1), gaps / std::max(gapCount, 1));
    if (!apart.empty())
        std::printf("Hors du rapport des effectifs (individus|population) :%s\n", apart.c_str());
    return 0;
}
