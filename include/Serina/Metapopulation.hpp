#pragma once

// La vie à l'échelle de la planète : une métapopulation. Chaque tuile porte, pour chaque espèce,
// un effectif, et la moyenne et la variance de chaque trait. Les règles sont celles du moteur
// individuel (Energetics.hpp, Habitat.hpp, TraitEcology.hpp), appliquées à des moyennes : le banc
// tools/serina_meta_bench.cpp mesure l'écart entre les deux échelles sur une même case.
//
// Un pas avance l'horloge de la planète en ticks, l'unité du moteur individuel. Il calcule chaque
// tuile à partir du seul état précédent : le résultat ne dépend pas du nombre de cœurs.

#include "Planet.hpp"
#include "WorldSimulation.hpp"

#include <algorithm>
#include <cstring>
#include <thread>

namespace Serina::Meta
{
    inline constexpr size_t TRAITS = static_cast<size_t>(Genetics::TraitType::TRAIT_COUNT);
    using TraitArray = std::array<float, TRAITS>;

    /// @brief Ce que la métapopulation ne peut pas lire dans le moteur individuel : les valeurs
    /// que les cerveaux et la mutation y prennent. Mesurées sur des cases seules.
    struct Settings
    {
        double forageEffort = 0.55; ///< sortie typique des cerveaux pour chercher à manger
        double behaviourSpread = 0.1; ///< d'une lignée à l'autre, son cerveau cherche plus ou moins
        double huntEffort = 0.6;    ///< sortie typique pour chasser
        double evasion = 0.28;      ///< chance typique d'échapper à une attaque
        double preyEnergy = 27.0;   ///< réserves moyennes d'une proie
        /// Écart type (traits normalisés) que mutation et brassage entretiennent au sein d'une
        /// espèce, mesuré chez les individus, dans l'ordre de Genetics::TraitType.
        std::array<double, TRAITS> traitSpread = {0.083, 0.077, 0.036, 0.088, 0.08, 0.08, 0.096,
                                                  0.079, 0.08, 0.08, 0.08, 0.08, 0.085, 0.062};
        double stepTicks = 250.0;     ///< un pas plus long est découpé en sous-pas
        int maxSubSteps = 16;
        double riverShare = 0.25;    ///< eau douce d'une tuile traversée par une rivière, en tuile de lac
        double jumpRate = 0.0005;    ///< chance par génération qu'une population d'oiseaux côtière passe la mer
        unsigned threads = 0;        ///< 0 : tous les cœurs
    };

    /// @brief Le milieu d'une tuile, seule chose que la vie voit de la géographie.
    struct TileEnvironment
    {
        Ecosystem::EnvironmentType biome = Ecosystem::EnvironmentType::GRASSLAND;
        double temperature = 15.0;   ///< moyenne annuelle, °C
        double precipitation = 800.0; ///< mm par an
        bool water = false;           ///< mer ou lac
        bool river = false;           ///< terre traversée par une rivière
    };

    /// @brief Une espèce sur une tuile.
    struct Population
    {
        uint32_t species = 0;
        float count = 0.0f;
        float deathRate = 0.001f; ///< morts de faim ou de vieillesse par individu et par tick
        float isolated = 0.0f;    ///< ticks passés coupée de la plus grande population de l'espèce
        TraitArray mean{};        ///< traits normalisés [0,1]
        TraitArray var{};
    };

    struct Species
    {
        std::string name;
        Taxonomy::BiologicalType type = Taxonomy::BiologicalType::BIRD;
        int parent = -1;
        double born = 0.0;
        double extinct = -1.0; ///< -1 tant qu'elle vit
        int originTile = -1;
        double effort = 0.55; ///< comment son cerveau cherche à manger, hérité de sa lignée
    };

    struct Event
    {
        double tick = 0.0;
        std::string kind; ///< "new_species" ou "extinction"
        uint32_t species = 0;
        int related = -1; ///< l'espèce mère pour une naissance
        int tile = -1;
    };

    /// @brief La vie sur toute la planète.
    class PlanetLife
    {
    public:
        PlanetLife(std::vector<TileEnvironment> environments, std::vector<std::vector<int>> neighbors,
                   std::vector<int> downstream, double spacing, const Simulation::WorldSimulationParameters &rules,
                   uint32_t seed, const Settings &settings = {})
            : environments_(std::move(environments)), neighbors_(std::move(neighbors)), downstream_(std::move(downstream)),
              spacing_(spacing), rules_(rules), settings_(settings), seed_(seed), tiles_(environments_.size()),
              definitions_(seed), constraints_(seed), taxonomy_(seed)
        {
            prepareGroups();
            prepareBiomes();
        }

        static PlanetLife onPlanet(const Planet::Planet &planet, const Simulation::WorldSimulationParameters &rules,
                                   uint32_t seed, const Settings &settings = {})
        {
            const auto &tiles = planet.tiles();
            std::vector<TileEnvironment> environments;
            std::vector<std::vector<int>> neighbors;
            std::vector<int> downstream;
            environments.reserve(tiles.size());
            neighbors.reserve(tiles.size());
            downstream.reserve(tiles.size());
            for (const auto &t : tiles)
            {
                TileEnvironment e;
                e.biome = t.biome;
                e.temperature = t.temperature;
                e.precipitation = t.rainfall;
                e.water = t.water;
                e.river = !t.water && t.flow >= Planet::RIVER_FLOW;
                environments.push_back(e);
                neighbors.push_back(t.neighbors);
                downstream.push_back(t.downstream);
            }
            const double spacing = Planet::ICOSAHEDRON_EDGE / planet.settings().frequency;
            return PlanetLife(std::move(environments), std::move(neighbors), std::move(downstream), spacing, rules, seed, settings);
        }

        /// @brief Les fondateurs du moteur individuel, posés près d'une tuile de départ.
        void seedFounders(int home, double individuals = 40.0)
        {
            struct Founder
            {
                const char *name;
                Taxonomy::BiologicalType type;
                Ecosystem::EnvironmentType biome;
            };
            static const Founder founders[] = {
                {"Serinus canaria", Taxonomy::BiologicalType::BIRD, Ecosystem::EnvironmentType::GRASSLAND},
                {"Xiphophorus hellerii", Taxonomy::BiologicalType::FISH, Ecosystem::EnvironmentType::FRESHWATER},
                {"Gryllus seriensis", Taxonomy::BiologicalType::ARTHROPOD, Ecosystem::EnvironmentType::GRASSLAND},
                {"Solenopsis invicta", Taxonomy::BiologicalType::ARTHROPOD, Ecosystem::EnvironmentType::FOREST},
                {"Achatina fulica", Taxonomy::BiologicalType::MOLLUSC, Ecosystem::EnvironmentType::WETLAND},
            };
            for (const auto &founder : founders)
            {
                const uint32_t id = addSpecies(founder.name, founder.type, -1, -1);
                // Les trois tuiles habitables les plus proches, du biome préféré de préférence.
                const std::vector<int> spots = closestHomes(home, founder.type, founder.biome, 3);
                for (int tile : spots)
                    introduce(id, tile, individuals);
                if (!spots.empty())
                    species_[id].originTile = spots.front();
                else
                    species_[id].extinct = clock_;
            }
        }

        /// @brief Ajoute une espèce avec la génétique d'un fondateur, sans la placer.
        uint32_t addSpecies(const std::string &name, Taxonomy::BiologicalType type, int parent, int originTile)
        {
            Species s;
            s.name = name;
            s.type = type;
            s.parent = parent;
            s.born = clock_;
            s.originTile = originTile;
            // Un cerveau par lignée, comme dans le moteur individuel : celui des fondateurs est
            // tiré autour de la sortie typique, celui d'une fille hérite et dérive un peu.
            Draws rng = draws(0xB0B0B0B0ULL, species_.size());
            Det::Normal noise(0.0, 1.0);
            const double base = parent >= 0 ? species_[static_cast<size_t>(parent)].effort : settings_.forageEffort;
            const double spread = parent >= 0 ? settings_.behaviourSpread * 0.3 : settings_.behaviourSpread;
            s.effort = std::clamp(base + spread * noise(rng), 0.25, 0.8);
            species_.push_back(std::move(s));
            return static_cast<uint32_t>(species_.size() - 1);
        }

        /// @brief Pose des individus de départ : allèles tirés uniformément dans les limites du groupe.
        void introduce(uint32_t species, int tile, double individuals)
        {
            const Group &group = groups_[static_cast<size_t>(species_[species].type)];
            Population p;
            p.species = species;
            p.count = static_cast<float>(individuals);
            Draws rng = draws(static_cast<uint64_t>(tile), 0xF00000000ULL | species);
            Det::Normal noise(0.0, 1.0);
            for (size_t k = 0; k < TRAITS; ++k)
            {
                const double span = group.founderHigh[k] - group.founderLow[k];
                p.var[k] = static_cast<float>(span * span / 18.0);
                // Quelques dizaines d'individus : leur moyenne est déjà un tirage.
                const double mean = group.founderLow[k] + 0.5 * span + std::sqrt(p.var[k] / std::max(individuals, 1.0)) * noise(rng);
                p.mean[k] = static_cast<float>(bounded(group, k, mean, p.var[k]));
            }
            absorb(tiles_[tile], p);
        }

        /// @brief Avance l'horloge de `ticks` : démographie, sélection, dérive, migration, spéciation.
        void step(double ticks)
        {
            if (ticks <= 0.0)
                return;
            const int substeps = std::clamp(static_cast<int>(std::ceil(ticks / settings_.stepTicks)), 1, settings_.maxSubSteps);
            const double h = ticks / substeps;
            for (int i = 0; i < substeps; ++i)
            {
                ++stepIndex_;
                forEachTile([&](size_t tile) { liveAndSelect(tile, h); });
                migrate(h);
                jumpAcrossWater(h);
                clock_ += h;
                checkSpeciation(h);
                checkExtinction();
            }
        }

        double clock() const { return clock_; }
        size_t tileCount() const { return tiles_.size(); }
        const std::vector<Population> &at(int tile) const { return tiles_[tile]; }
        const std::vector<Species> &species() const { return species_; }
        const std::vector<Event> &events() const { return events_; }
        const TileEnvironment &environment(int tile) const { return environments_[tile]; }

        double totalPopulation() const
        {
            double total = 0.0;
            for (const auto &tile : tiles_)
                for (const auto &p : tile)
                    total += p.count;
            return total;
        }

        size_t livingSpecies() const
        {
            size_t n = 0;
            for (const auto &s : species_)
                n += s.extinct < 0.0 ? 1 : 0;
            return n;
        }

        /// @brief Effectif total et traits moyens d'une espèce.
        std::pair<double, std::array<double, TRAITS>> summary(uint32_t species) const
        {
            double total = 0.0;
            std::array<double, TRAITS> mean{};
            for (const auto &tile : tiles_)
                for (const auto &p : tile)
                    if (p.species == species)
                    {
                        total += p.count;
                        for (size_t k = 0; k < TRAITS; ++k)
                            mean[k] += static_cast<double>(p.count) * p.mean[k];
                    }
            if (total > 0.0)
                for (auto &m : mean)
                    m /= total;
            return {total, mean};
        }

        /// @brief Empreinte de tout l'état, pour vérifier la reproductibilité.
        uint64_t hash() const
        {
            uint64_t h = 1469598103934665603ULL;
            const auto feed = [&h](uint64_t v) { h = (h ^ v) * 1099511628211ULL; };
            const auto feedFloat = [&](float v) { uint32_t bits; std::memcpy(&bits, &v, sizeof bits); feed(bits); };
            for (size_t t = 0; t < tiles_.size(); ++t)
                for (const auto &p : tiles_[t])
                {
                    feed(t);
                    feed(p.species);
                    feedFloat(p.count);
                    for (float m : p.mean)
                        feedFloat(m);
                }
            for (const auto &s : species_)
                for (char c : s.name)
                    feed(static_cast<unsigned char>(c));
            return h;
        }

    private:
        /// Règles d'un groupe, en traits normalisés.
        struct Group
        {
            std::array<double, TRAITS> low{}, high{}, founderLow{}, founderHigh{};
            double dispersal = 0.0; ///< diffusion en rad² par génération, à vitesse 1
        };

        /// Les traits d'un individu moyen, en unités réelles et normalisées.
        struct Pheno
        {
            double efficiency, size, sizeN, speed, speedN, aggressionN, visionN, resistanceN, insulation, diet, longevity, reproduction;
        };

        /// Ce qu'une tuile offre.
        struct Context
        {
            double resource = 0.0, stress = 0.0, idealInsulation = 0.5;
            double capacity[2] = {0.0, 0.0}; ///< plantes (terre ou mer) et eau douce des rivières
            double growth[2] = {0.0, 0.0};
        };

        struct Member
        {
            size_t index = 0;
            Taxonomy::BiologicalType type = Taxonomy::BiologicalType::BIRD;
            Pheno x{};
            double count = 0.0;
            double habitat = 0.0; ///< part de la ressource accessible
            double forage = 0.685; ///< effort de recherche de sa lignée
            int stock = 0;        ///< 0 : plantes de la tuile, 1 : rivière
            double resource = 0.0;
            double competition = 1.0;
            double dietSpread = 0.05; ///< écart type du régime
        };

        struct Budget
        {
            double net = 0.0;       ///< énergie gagnée par tick, coûts déduits
            double predation = 0.0; ///< chances par tick d'être mangé
            double litter = 1.0;
            double life = 1000.0;
        };

        struct Food
        {
            double plantResponse[2] = {0.0, 0.0};
            double carrionResponse = 0.0;
            double returned = 0.0; ///< énergie des cadavres décomposés rendue aux plantes
            double total = 0.0;    ///< individus sur la tuile
        };

        /// Générateur sans état persistant : chaque tirage dépend de la graine, du pas, de la tuile.
        struct Draws
        {
            uint64_t state;
            uint32_t operator()()
            {
                state += 0x9E3779B97F4A7C15ULL;
                uint64_t z = state;
                z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
                z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
                return static_cast<uint32_t>((z ^ (z >> 31)) >> 32);
            }
        };

        std::vector<TileEnvironment> environments_;
        std::vector<std::vector<int>> neighbors_;
        std::vector<int> downstream_;
        double spacing_;
        Simulation::WorldSimulationParameters rules_;
        Settings settings_;
        uint32_t seed_;
        std::vector<std::vector<Population>> tiles_;
        Environment::SerinaEnvironmentManager definitions_;
        Evolution::SerinaEvolutionaryConstraints constraints_;
        Taxonomy::EcosystemTaxonomy taxonomy_;
        std::vector<Species> species_;
        std::vector<Event> events_;
        std::array<Group, 8> groups_{};
        std::array<double, 16> producers_{}, stress_{};
        double clock_ = 0.0;
        double sinceSpeciation_ = 0.0;
        uint64_t stepIndex_ = 0;

        Draws draws(uint64_t a, uint64_t b) const
        {
            uint64_t s = seed_;
            for (uint64_t v : {stepIndex_, a, b})
                s = (s ^ (v + 0x632BE59BD9B4E019ULL + (s << 6) + (s >> 2))) * 0xFF51AFD7ED558CCDULL;
            return Draws{s};
        }

        static double normalized(Genetics::TraitType trait, double real)
        {
            const auto &b = Genetics::TRAIT_BOUNDS[static_cast<size_t>(trait)];
            return std::clamp((real - b.min) / (b.max - b.min), 0.0, 1.0);
        }

        static double realValue(Genetics::TraitType trait, double n)
        {
            const auto &b = Genetics::TRAIT_BOUNDS[static_cast<size_t>(trait)];
            return b.min + n * (b.max - b.min);
        }

        void prepareGroups()
        {
            using Type = Taxonomy::BiologicalType;
            for (size_t g = 0; g < groups_.size(); ++g)
            {
                Group &group = groups_[g];
                group.low.fill(0.0);
                group.high.fill(1.0);
                const auto type = static_cast<Type>(g);
                if (const auto *rules = constraints_.getBiologicalGroupRules(type))
                    for (const auto &[trait, limits] : rules->traitLimits)
                    {
                        group.low[static_cast<size_t>(trait)] = normalized(trait, limits.first);
                        group.high[static_cast<size_t>(trait)] = normalized(trait, limits.second);
                    }
                group.founderLow = group.low;
                group.founderHigh = group.high;
                const auto diet = Habitat::founderDietRange(type);
                group.founderLow[static_cast<size_t>(Genetics::TraitType::DIET)] = diet.first;
                group.founderHigh[static_cast<size_t>(Genetics::TraitType::DIET)] = diet.second;
                group.dispersal = type == Type::BIRD ? 1e-3 : type == Type::MOLLUSC ? 2e-5 : 2e-4;
            }
        }

        void prepareBiomes()
        {
            for (size_t b = 0; b < producers_.size(); ++b)
            {
                const auto *env = definitions_.getEnvironment(static_cast<Ecosystem::EnvironmentType>(b));
                producers_[b] = env ? env->resources.primaryProducers : 0.5;
                stress_[b] = env ? env->pressures.climaticStress : 0.2;
            }
        }

        Context context(size_t tile) const
        {
            const TileEnvironment &e = environments_[tile];
            const size_t b = static_cast<size_t>(e.biome);
            Context c;
            c.resource = producers_[b];
            c.stress = stress_[b];
            c.idealInsulation = Habitat::idealInsulation(e.temperature);
            const bool openWater = e.water;
            c.capacity[0] = rules_.plantCapacityPerResource * c.resource;
            c.growth[0] = rules_.plantGrowthRate * Energetics::plantGrowth(e.temperature, e.precipitation, 0.5, openWater);
            if (e.river)
            {
                const double river = producers_[static_cast<size_t>(Ecosystem::EnvironmentType::FRESHWATER)];
                c.capacity[1] = rules_.plantCapacityPerResource * river * settings_.riverShare;
                c.growth[1] = rules_.plantGrowthRate * Energetics::plantGrowth(e.temperature, e.precipitation, 0.5, true);
            }
            return c;
        }

        /// @brief Où un groupe peut s'établir : la case, ou la rivière pour ce qui nage.
        double habitability(Taxonomy::BiologicalType type, size_t tile, int *stock = nullptr) const
        {
            const TileEnvironment &e = environments_[tile];
            const auto suit = Habitat::suitabilityOf(type, e.biome);
            if (stock)
                *stock = 0;
            if (suit.passable && suit.foraging > 0.0)
                return suit.foraging;
            const bool swims = type == Taxonomy::BiologicalType::FISH || type == Taxonomy::BiologicalType::CNIDARIAN;
            if (swims && e.river)
            {
                if (stock)
                    *stock = 1;
                return 1.0;
            }
            return 0.0;
        }

        /// @brief Deux tuiles voisines communiquent-elles pour ce groupe ? Les poissons suivent
        /// l'eau : d'une mer ou d'un lac à l'autre, et le long des rivières.
        bool connected(Taxonomy::BiologicalType type, size_t from, size_t to) const
        {
            if (habitability(type, to) <= 0.0)
                return false;
            const bool swims = type == Taxonomy::BiologicalType::FISH || type == Taxonomy::BiologicalType::CNIDARIAN;
            if (!swims)
                return true;
            const TileEnvironment &a = environments_[from], &b = environments_[to];
            const bool marsh = a.biome == Ecosystem::EnvironmentType::WETLAND || b.biome == Ecosystem::EnvironmentType::WETLAND;
            if ((a.water && b.water) || (marsh && (a.water || b.water)))
                return true;
            return downstream_[from] == static_cast<int>(to) || downstream_[to] == static_cast<int>(from);
        }

        std::vector<int> closestHomes(int home, Taxonomy::BiologicalType type, Ecosystem::EnvironmentType preferred, size_t wanted) const
        {
            std::vector<int> best, other, frontier{std::max(home, 0)};
            std::vector<uint8_t> seen(tiles_.size(), 0);
            if (tiles_.empty())
                return best;
            seen[frontier.front()] = 1;
            for (size_t head = 0; head < frontier.size() && best.size() < wanted; ++head)
            {
                const int t = frontier[head];
                if (habitability(type, t) > 0.0)
                {
                    if (environments_[t].biome == preferred)
                        best.push_back(t);
                    else if (other.size() < wanted)
                        other.push_back(t);
                }
                for (int n : neighbors_[t])
                    if (!seen[n])
                    {
                        seen[n] = 1;
                        frontier.push_back(n);
                    }
            }
            for (size_t i = 0; i < other.size() && best.size() < wanted; ++i)
                best.push_back(other[i]);
            return best;
        }

        template <typename Work>
        void forEachTile(Work work) const
        {
            const unsigned hardware = std::max(1u, std::thread::hardware_concurrency());
            const size_t threads = std::min<size_t>(settings_.threads ? settings_.threads : hardware, std::max<size_t>(tiles_.size() / 64, 1));
            if (threads <= 1)
            {
                for (size_t t = 0; t < tiles_.size(); ++t)
                    work(t);
                return;
            }
            // Des tranches entrelacées : les océans vides ne tombent pas tous sur le même cœur.
            std::vector<std::thread> pool;
            pool.reserve(threads);
            for (size_t w = 0; w < threads; ++w)
                pool.emplace_back([&, w]
                                  {
                    for (size_t start = w * 32; start < tiles_.size(); start += threads * 32)
                        for (size_t t = start; t < std::min(start + 32, tiles_.size()); ++t)
                            work(t); });
            for (auto &t : pool)
                t.join();
        }

        static Pheno phenotype(const TraitArray &m)
        {
            using T = Genetics::TraitType;
            const auto real = [&](T t) { return realValue(t, m[static_cast<size_t>(t)]); };
            const auto n = [&](T t) { return static_cast<double>(m[static_cast<size_t>(t)]); };
            Pheno x{};
            x.efficiency = real(T::ENERGY_EFFICIENCY);
            x.size = real(T::SIZE);
            x.sizeN = n(T::SIZE);
            x.speed = real(T::SPEED);
            x.speedN = n(T::SPEED);
            x.aggressionN = n(T::AGGRESSION);
            x.visionN = n(T::VISION_RANGE);
            x.resistanceN = n(T::RESISTANCE);
            x.insulation = real(T::INSULATION);
            x.diet = real(T::DIET);
            x.longevity = real(T::LONGEVITY);
            x.reproduction = real(T::REPRODUCTION_RATE);
            return x;
        }

        /// Fonction de répartition normale, approchée par une logistique.
        static double below(double z) { return 1.0 / (1.0 + Det::exp(-1.702 * z)); }

        static double forageShare(double effort)
        {
            constexpr double floor = Simulation::WorldSimulationParameters::MIN_FORAGE_EFFORT_FLOOR;
            return floor + (1.0 - floor) * effort;
        }

        /// Ce qu'un individu tirerait de la ressource à plein, sans son régime.
        double intake(const Member &m, const Pheno &x) const
        {
            return m.resource * x.efficiency * rules_.foragingRate * m.habitat * m.forage * m.competition;
        }

        double huntChance(const Pheno &x, double others) const
        {
            return rules_.huntRate * x.diet * (0.5 + 0.5 * settings_.huntEffort) * std::min(1.0, std::max(others, 0.0) / Ecology::DEFAULT_SATURATION_POPULATION);
        }

        /// Part d'une population de sa propre espèce qui peut être une proie : herbivore, et
        /// nettement moins carnivore que le chasseur.
        double preyShare(double hunterDiet, double preyDiet, double spread) const
        {
            if (rules_.preyDietGap > 1.0)
                return 0.0; // pas de cannibalisme
            const double eaten = std::min(hunterDiet - rules_.preyDietGap, rules_.preyDietMax);
            return below((eaten - preyDiet) / std::max(spread, 0.01));
        }

        /// @brief La nourriture de la tuile aux effectifs actuels, à l'équilibre : les plantes et les
        /// cadavres changent bien plus vite que les populations.
        Food currentFood(const Context &c, const std::vector<Member> &members, const std::vector<Population> &pops) const
        {
            double grazing[2] = {0.0, 0.0}, scavenging = 0.0, dead = 0.0, total = 0.0;
            for (const Member &m : members)
            {
                const double base = intake(m, m.x);
                grazing[m.stock] += m.count * base * Energetics::dietEfficiency(rules_.dietSpecialization, 1.0 - m.x.diet);
                scavenging += m.count * base * Energetics::dietEfficiency(rules_.dietSpecialization, m.x.diet);
                dead += m.count * pops[m.index].deathRate * (Energetics::BODY_ENERGY_PER_SIZE * m.x.size + 0.5 * settings_.preyEnergy);
                total += m.count;
            }

            Food food;
            food.total = total;
            const double decay = std::max(rules_.carrionDecayRate, 1e-6);
            const double half = rules_.carrionHalfSaturation;
            const double b = decay * half + scavenging - dead;
            const double carrion = (-b + std::sqrt(b * b + 4.0 * decay * dead * half)) / (2.0 * decay);
            food.carrionResponse = carrion / std::max(carrion + half, 1e-9);
            // Une part des cadavres décomposés retourne aux plantes.
            food.returned = 0.5 * decay * carrion;

            for (int s = 0; s < 2; ++s)
                if (c.capacity[s] > 0.0)
                    food.plantResponse[s] = plantResponse(c, s, plantBalance(c, s, food.returned, [&](double p)
                                                                             { return grazing[s] * plantResponse(c, s, p); }));
            return food;
        }

        /// Ce que rapporte une case de plantes selon sa biomasse, comme dans le moteur individuel.
        double plantResponse(const Context &c, int stock, double plants) const
        {
            const double h = rules_.plantHalfSaturation;
            return plants * (1.0 + h) / std::max(plants + h * c.capacity[stock], 1e-9);
        }

        /// @brief La biomasse où la repousse égale ce qui est mangé, par la méthode de la fausse
        /// position (« Illinois ») : `eaten` croît avec la biomasse, la repousse finit par baisser.
        template <typename Eaten>
        double plantBalance(const Context &c, int stock, double returned, const Eaten &eaten) const
        {
            const double capacity = c.capacity[stock];
            const auto surplus = [&](double p)
            {
                return c.growth[stock] * std::max(p, capacity * 0.02) * (1.0 - p / capacity) + (stock == 0 ? returned : 0.0) - eaten(p);
            };
            double low = 0.0, high = capacity;
            double atLow = surplus(low), atHigh = surplus(high);
            if (atHigh >= 0.0)
                return capacity;
            if (atLow <= 0.0)
                return 0.0;
            double p = high;
            int side = 0;
            for (int i = 0; i < 40 && high - low > capacity * 1e-4; ++i)
            {
                p = high - atHigh * (high - low) / (atHigh - atLow);
                const double value = surplus(p);
                if (value == 0.0)
                    break;
                if (value < 0.0)
                {
                    high = p;
                    atHigh = value;
                    if (side == -1)
                        atLow *= 0.5;
                    side = -1;
                }
                else
                {
                    low = p;
                    atLow = value;
                    if (side == 1)
                        atHigh *= 0.5;
                    side = 1;
                }
            }
            return p;
        }

        /// Accroissement par tick d'un membre quand la nourriture est celle-ci.
        double rateWith(const Context &c, const std::vector<Member> &members, size_t i, const Food &food, double count) const
        {
            const Member &m = members[i];
            const Budget b = budget(c, members, i, m.x, food);
            return increase(b.net, b.litter, b.life, partnerWait(count, m.dietSpread)) - b.predation - starvation(b.net);
        }

        /// @brief Le pas implicite : l'abondance de plantes qui équilibre la repousse et ce que
        /// mangeront les effectifs d'arrivée, eux-mêmes fixés par cette abondance. Stable quel que
        /// soit le pas, même au bord de l'effondrement des plantes.
        void settle(const Context &c, const std::vector<Member> &members, double h, Food &food, std::vector<double> &counts) const
        {
            const auto grow = [&](size_t i, const Food &f)
            {
                return members[i].count * Det::exp(std::clamp(h * rateWith(c, members, i, f, members[i].count), -3.0, 3.0));
            };
            for (size_t i = 0; i < members.size(); ++i)
                counts[i] = 0.0;
            for (int s = 0; s < 2; ++s)
            {
                if (c.capacity[s] <= 0.0 || std::none_of(members.begin(), members.end(), [s](const Member &m) { return m.stock == s; }))
                    continue;
                Food trial = food;
                const auto eaten = [&](double p)
                {
                    trial.plantResponse[s] = plantResponse(c, s, p);
                    double sum = 0.0;
                    for (size_t i = 0; i < members.size(); ++i)
                        if (members[i].stock == s)
                        {
                            const Member &m = members[i];
                            sum += grow(i, trial) * intake(m, m.x) * Energetics::dietEfficiency(rules_.dietSpecialization, 1.0 - m.x.diet);
                        }
                    return sum * trial.plantResponse[s];
                };
                food.plantResponse[s] = plantResponse(c, s, plantBalance(c, s, food.returned, eaten));
            }
            for (size_t i = 0; i < members.size(); ++i)
                counts[i] = grow(i, food);
        }

        Budget budget(const Context &c, const std::vector<Member> &members, size_t who, const Pheno &x, const Food &food) const
        {
            const Member &self = members[who];
            const double base = intake(self, x);
            double gain = base * (Energetics::dietEfficiency(rules_.dietSpecialization, 1.0 - x.diet) * food.plantResponse[self.stock] +
                                  Energetics::dietEfficiency(rules_.dietSpecialization, x.diet) * food.carrionResponse);
            Budget out;
            const double others = food.total - 1.0;
            if (food.total > 1.0)
            {
                // Chasse : une proie tirée au hasard sur la tuile, comme dans le moteur individuel.
                const double chance = huntChance(x, others);
                const double attack = Energetics::attack(x.aggressionN, x.sizeN, x.visionN);
                const double defense = Energetics::defense(x.speedN, x.resistanceN);
                for (size_t j = 0; j < members.size(); ++j)
                {
                    const Member &other = members[j];
                    const double share = other.count / food.total;
                    const double eats = j == who ? preyShare(x.diet, other.x.diet, self.dietSpread) : 1.0;
                    const double success = Energetics::huntSuccess(attack, Energetics::defense(other.x.speedN, other.x.resistanceN), settings_.evasion);
                    gain += chance * share * eats * success * Energetics::huntGain(settings_.preyEnergy, other.x.size);

                    const double eaten = j == who ? preyShare(other.x.diet, x.diet, self.dietSpread) : 1.0;
                    const double caught = Energetics::huntSuccess(Energetics::attack(other.x.aggressionN, other.x.sizeN, other.x.visionN), defense, settings_.evasion);
                    out.predation += huntChance(other.x, others) * share * eaten * caught;
                }
            }
            const double step = 0.765 * rules_.movementNoise * rules_.cellSize * x.speed * rules_.movementScale;
            const double costs = Energetics::metabolism(x.efficiency) +
                                 Energetics::climateCost(rules_.climateCostRate, x.resistanceN, c.stress) +
                                 Energetics::thermalCost(rules_.thermalCostRate, x.insulation, c.idealInsulation) +
                                 rules_.sizeCostRate * x.sizeN +
                                 rules_.movementCost * Habitat::locomotionCostFactor(self.type) * x.size * step;
            out.net = gain - costs;
            out.litter = 1.0 + x.reproduction * rules_.litterScale;
            out.life = x.longevity * Energetics::TICKS_PER_LONGEVITY;
            return out;
        }

        /// @brief Taux d'accroissement par tick qui résout l'équation d'Euler-Lotka : des portées
        /// de `litter` petits, la première à maturité puis à chaque fois que l'énergie est regagnée,
        /// jusqu'à la mort de vieillesse. `wait` allonge l'intervalle quand les partenaires manquent.
        double increase(double net, double litter, double life, double wait, double *generation = nullptr) const
        {
            const double oldAge = -1.0 / life;
            if (net <= 1e-6 || wait <= 0.0)
                return oldAge;
            const double child = Energetics::childEnergy(litter);
            const double cost = Energetics::parentCost(litter);
            const double mature = std::max(Energetics::BREEDING_AGE, (Energetics::BREEDING_ENERGY - child) / net);
            const double between = cost / net * wait;
            if (mature >= life)
                return oldAge;
            // Nombre moyen de portées avant la mort, continu jusqu'à zéro quand la maturité
            // approche la fin de la vie.
            const double fit = (life - mature) / between;
            const double litters = fit + std::min(fit, 0.5);
            if (generation)
                *generation = mature + between * std::max(0.0, litters - 1.0) * 0.5;

            const double half = 0.5 * litter;
            const double span = mature + between * std::max(0.0, litters - 1.0) * 0.5;
            double rate = Det::log(std::max(half * litters, 1e-9)) / span;
            for (int i = 0; i < 6; ++i)
            {
                // Le logarithme de la somme des portées actualisées, et leur rang moyen. Le calcul
                // passe par |a| : exp(+a) déborderait quand la population décline vite.
                const double a = rate * between;
                double logSum, meanIndex;
                if (litters <= 1.0)
                {
                    logSum = Det::log(std::max(litters, 1e-12));
                    meanIndex = 0.0;
                }
                else if (std::abs(a) < 1e-4)
                {
                    logSum = Det::log(litters);
                    meanIndex = 0.5 * (litters - 1.0);
                }
                else
                {
                    const double b = std::abs(a);
                    const double q = Det::exp(-b);
                    const double qk = Det::exp(-b * litters);
                    logSum = Det::log((1.0 - qk) / (1.0 - q));
                    meanIndex = q / (1.0 - q) - litters * qk / (1.0 - qk);
                    if (a < 0.0)
                    {
                        logSum += b * (litters - 1.0);
                        meanIndex = (litters - 1.0) - meanIndex;
                    }
                }
                const double error = Det::log(half) - rate * mature + logSum;
                const double slope = mature + between * std::max(meanIndex, 0.0);
                rate = std::clamp(rate + error / slope, -1.0, 1.0);
            }
            return std::max(rate, oldAge);
        }

        /// Allonge l'intervalle entre portées quand il y a peu de partenaires compatibles.
        double partnerWait(double count, double spread) const
        {
            if (count < 2.0)
                return 0.0;
            const double compatible = std::max(2.0 * below(rules_.assortativeMatingGap / (1.4142135623730951 * std::max(spread, 0.01))) - 1.0, 0.05);
            return 1.0 + 1.0 / (compatible * (count - 1.0));
        }

        static double starvation(double net) { return net < 0.0 ? -net / 20.0 : 0.0; }

        /// @brief Une tuile : nourriture, chasse, naissances et morts, puis sélection et dérive.
        void liveAndSelect(size_t tile, double h)
        {
            std::vector<Population> &pops = tiles_[tile];
            if (pops.empty())
                return;
            const Context c = context(tile);

            std::vector<Member> members;
            members.reserve(pops.size());
            for (size_t i = 0; i < pops.size(); ++i)
            {
                const Population &p = pops[i];
                Member m;
                m.index = i;
                m.type = species_[p.species].type;
                m.x = phenotype(p.mean);
                m.count = p.count;
                m.habitat = habitability(m.type, tile, &m.stock);
                m.forage = forageShare(species_[p.species].effort);
                m.resource = m.stock == 1 ? producers_[static_cast<size_t>(Ecosystem::EnvironmentType::FRESHWATER)] : c.resource;
                m.dietSpread = std::sqrt(static_cast<double>(p.var[static_cast<size_t>(Genetics::TraitType::DIET)]));
                members.push_back(m);
            }
            // La compétition entre espèces, avec la même classification que le moteur individuel.
            const auto profile = [](const Member &m)
            {
                Ecology::RegionalSpeciesProfile r;
                r.population = static_cast<uint32_t>(m.count);
                r.avgSize = m.x.sizeN;
                r.avgAggression = m.x.aggressionN;
                r.avgVision = m.x.visionN;
                r.avgSpeed = m.x.speedN;
                r.avgResistance = m.x.resistanceN;
                return r;
            };
            for (size_t i = 0; i < members.size(); ++i)
                for (size_t j = i + 1; j < members.size(); ++j)
                {
                    const auto relation = Ecology::classifyRelation(profile(members[i]), profile(members[j]));
                    if (relation.relation != Ecology::EcologicalRelation::COMPETITION)
                        continue;
                    members[i].competition *= 1.0 - Ecology::competitionForagingPenalty(relation.dominanceGap, static_cast<uint32_t>(members[j].count));
                    members[j].competition *= 1.0 - Ecology::competitionForagingPenalty(relation.dominanceGap, static_cast<uint32_t>(members[i].count));
                }

            Food food = currentFood(c, members, pops);
            std::vector<double> counts(members.size());
            settle(c, members, h, food, counts);

            std::vector<Population> next = pops;
            for (size_t i = 0; i < members.size(); ++i)
                advance(c, members, i, food, counts[i], tile, h, pops, next[i]);

            next.erase(std::remove_if(next.begin(), next.end(), [](const Population &p) { return p.count < 1.5f; }), next.end());
            pops = std::move(next);
        }

        void advance(const Context &c, const std::vector<Member> &members, size_t i, const Food &food, double count,
                     size_t tile, double h, const std::vector<Population> &pops, Population &out) const
        {
            const Member &m = members[i];
            const Population &p = pops[m.index];
            const Group &group = groups_[static_cast<size_t>(m.type)];
            const double wait = partnerWait(m.count, m.dietSpread);

            const Budget now = budget(c, members, i, m.x, food);
            double generation = now.life * 0.5;
            const double births = increase(now.net, now.litter, now.life, wait, &generation);
            const double rate = births - now.predation - starvation(now.net);

            Draws rng = draws(tile, p.species);
            Det::Normal noise(0.0, 1.0);
            // Le hasard des naissances et des morts, qui pèse sur les petits effectifs.
            if (count < 200.0)
                count += std::sqrt(count * std::min(2.0 * h / now.life, 1.0)) * noise(rng);
            out.count = static_cast<float>(std::max(count, 0.0));
            // Les morts qui laissent un cadavre : la faim, et la vieillesse selon la pyramide des âges
            // d'une population qui croît au taux des naissances.
            const double hunger = starvation(now.net);
            const double growing = rate + now.predation + hunger;
            const double a = growing * now.life;
            const double oldAge = std::abs(a) < 1e-6 ? 1.0 / now.life : growing / (Det::exp(std::min(a, 700.0)) - 1.0);
            out.deathRate = static_cast<float>(std::clamp(oldAge + hunger, 0.0, 0.05));

            // Sélection : pente du taux d'accroissement selon chaque trait, pour l'individu moyen.
            const double netSlope = (increase(now.net * 1.05, now.litter, now.life, wait) - increase(now.net * 0.95, now.litter, now.life, wait)) /
                                    (0.1 * std::max(std::abs(now.net), 1e-9));
            const double litterSlope = (increase(now.net, now.litter + 0.1, now.life, wait) - births) / 0.1;
            const double lifeSlope = (increase(now.net, now.litter, now.life * 1.05, wait) - births) / (0.05 * now.life);
            const auto fitness = [&](const Budget &b)
            {
                return births + netSlope * (b.net - now.net) + litterSlope * (b.litter - now.litter) + lifeSlope * (b.life - now.life) -
                       b.predation - starvation(b.net);
            };
            // Sans naissances possibles, seule la survie départage : une faim moins forte dure plus longtemps.
            const bool starving = now.net <= 1e-6;

            static constexpr Genetics::TraitType SELECTED[] = {
                Genetics::TraitType::SIZE, Genetics::TraitType::SPEED, Genetics::TraitType::ENERGY_EFFICIENCY,
                Genetics::TraitType::REPRODUCTION_RATE, Genetics::TraitType::AGGRESSION, Genetics::TraitType::LONGEVITY,
                Genetics::TraitType::RESISTANCE, Genetics::TraitType::VISION_RANGE, Genetics::TraitType::INSULATION,
                Genetics::TraitType::DIET};
            constexpr double DELTA = 0.02;
            const double value = fitness(now);
            for (const auto trait : SELECTED)
            {
                const size_t k = static_cast<size_t>(trait);
                TraitArray up = p.mean, down = p.mean;
                up[k] = static_cast<float>(up[k] + DELTA);
                down[k] = static_cast<float>(down[k] - DELTA);
                const Budget high = budget(c, members, i, phenotype(up), food);
                const Budget low = budget(c, members, i, phenotype(down), food);
                double fUp = fitness(high), fDown = fitness(low);
                if (starving)
                {
                    fUp = -starvation(high.net) - high.predation;
                    fDown = -starvation(low.net) - low.predation;
                }
                const double slope = (fUp - fDown) / (2.0 * DELTA);
                const double curve = starving ? 0.0 : (fUp - 2.0 * value + fDown) / (DELTA * DELTA);
                const double v = p.var[k];
                const double move = h * v * slope / (1.0 + h * v * std::max(0.0, -curve));
                out.mean[k] = static_cast<float>(p.mean[k] + std::clamp(move, -0.1, 0.1));
            }

            // Dérive : le hasard des héritages, d'autant plus fort que la population est petite.
            const double generations = h / std::max(generation, 1.0);
            const double breeders = std::max(count, 2.0);
            const double keep = Det::exp(-generations / 4.0);
            const double thinned = breeders / (breeders + 10.0);
            for (size_t k = 0; k < TRAITS; ++k)
            {
                const double drift = std::min(std::sqrt(p.var[k] * generations / breeders), 0.05) * noise(rng);
                const double target = settings_.traitSpread[k] * settings_.traitSpread[k] * thinned;
                out.var[k] = static_cast<float>(target + (p.var[k] - target) * keep);
                out.mean[k] = static_cast<float>(bounded(group, k, out.mean[k] + drift, out.var[k]));
            }
        }

        /// Une population dispersée ne peut pas avoir sa moyenne sur la limite de son groupe :
        /// il resterait des individus au-delà.
        static double bounded(const Group &group, size_t k, double mean, double variance)
        {
            const double margin = std::min(std::sqrt(std::max(variance, 0.0)), 0.5 * (group.high[k] - group.low[k]));
            return std::clamp(mean, group.low[k] + margin, group.high[k] - margin);
        }

        /// Ajoute une population à une tuile, fondue avec la même espèce.
        static void absorb(std::vector<Population> &tile, const Population &in)
        {
            auto it = std::lower_bound(tile.begin(), tile.end(), in.species,
                                       [](const Population &p, uint32_t id) { return p.species < id; });
            if (it == tile.end() || it->species != in.species)
            {
                tile.insert(it, in);
                return;
            }
            const double a = it->count, b = in.count, total = a + b;
            if (total <= 0.0)
                return;
            for (size_t k = 0; k < TRAITS; ++k)
            {
                const double mean = (a * it->mean[k] + b * in.mean[k]) / total;
                const double da = it->mean[k] - mean, db = in.mean[k] - mean;
                it->var[k] = static_cast<float>((a * (it->var[k] + da * da) + b * (in.var[k] + db * db)) / total);
                it->mean[k] = static_cast<float>(mean);
            }
            it->deathRate = static_cast<float>((a * it->deathRate + b * in.deathRate) / total);
            it->isolated = std::min(it->isolated, in.isolated);
            it->count = static_cast<float>(total);
        }

        /// Part d'une population qui passe chez chaque voisine au cours d'un pas.
        double hopShare(const Population &p, double h) const
        {
            const Group &group = groups_[static_cast<size_t>(species_[p.species].type)];
            const double speed = realValue(Genetics::TraitType::SPEED, p.mean[static_cast<size_t>(Genetics::TraitType::SPEED)]);
            const double generations = h / (realValue(Genetics::TraitType::LONGEVITY, p.mean[static_cast<size_t>(Genetics::TraitType::LONGEVITY)]) * Energetics::TICKS_PER_LONGEVITY * 0.5);
            return std::min(0.3, 1.0 - Det::exp(-generations * group.dispersal * speed / (spacing_ * spacing_)));
        }

        bool holds(size_t tile, uint32_t species) const
        {
            const auto &pops = tiles_[tile];
            const auto it = std::lower_bound(pops.begin(), pops.end(), species,
                                             [](const Population &p, uint32_t id) { return p.species < id; });
            return it != pops.end() && it->species == species;
        }

        /// @brief Ce que chaque voisine de `from` reçoit de la population `p` pendant un pas. La
        /// même fonction sert aux départs et aux arrivées : rien ne se perd ni ne se crée, et au
        /// moins deux individus restent sur place.
        void departures(size_t from, const Population &p, double h, std::array<double, 8> &out) const
        {
            out.fill(0.0);
            const auto &next = neighbors_[from];
            const auto type = species_[p.species].type;
            const double each = p.count * hopShare(p, h) / static_cast<double>(next.size());
            double left = p.count - 2.0;
            for (size_t i = 0; i < next.size() && left > 0.0; ++i)
            {
                const size_t to = static_cast<size_t>(next[i]);
                if (!connected(type, from, to))
                    continue;
                const bool there = holds(to, p.species);
                double count = each;
                if (!there && count < 2.0)
                {
                    // Une tête de pont : au moins deux individus, sinon rien.
                    Draws rng = draws((static_cast<uint64_t>(from + 1) << 32) | to, p.species);
                    if (Det::unit(rng) >= count / 2.0)
                        continue;
                    count = 2.0;
                }
                count = std::min(count, left);
                if (!there && count < 2.0)
                    continue;
                out[i] = count;
                left -= count;
            }
        }

        /// Les migrants tels qu'ils arrivent : une colonie nouvelle n'emporte pas la moyenne exacte.
        Population arriving(size_t from, size_t to, const Population &p, double count) const
        {
            Population out = p;
            out.count = static_cast<float>(count);
            if (!holds(to, p.species))
            {
                Draws rng = draws((static_cast<uint64_t>(from + 1) << 32) | to, 0x20000000000ULL | p.species);
                Det::Normal noise(0.0, 1.0);
                const Group &group = groups_[static_cast<size_t>(species_[p.species].type)];
                for (size_t k = 0; k < TRAITS; ++k)
                    out.mean[k] = static_cast<float>(bounded(group, k, p.mean[k] + std::sqrt(p.var[k] / count) * noise(rng), p.var[k]));
            }
            return out;
        }

        void migrate(double h)
        {
            std::vector<std::vector<Population>> next(tiles_.size());
            forEachTile([&](size_t tile)
                        {
                std::vector<Population> result = tiles_[tile];
                std::array<double, 8> out;
                // Les départs.
                for (auto &p : result)
                {
                    departures(tile, p, h, out);
                    for (double count : out)
                        p.count -= static_cast<float>(count);
                }
                // Les arrivées.
                for (int n : neighbors_[tile])
                {
                    const size_t from = static_cast<size_t>(n);
                    const auto &back = neighbors_[from];
                    const size_t slot = static_cast<size_t>(std::find(back.begin(), back.end(), static_cast<int>(tile)) - back.begin());
                    for (const auto &p : tiles_[from])
                    {
                        departures(from, p, h, out);
                        if (out[slot] > 0.0)
                            absorb(result, arriving(from, tile, p, out[slot]));
                    }
                }
                result.erase(std::remove_if(result.begin(), result.end(), [](const Population &p) { return p.count < 1.5f; }), result.end());
                next[tile] = std::move(result); });
            tiles_ = std::move(next);
        }

        /// @brief Quelques oiseaux passent parfois la mer et fondent une population ailleurs.
        void jumpAcrossWater(double h)
        {
            struct Jump
            {
                size_t from, to;
                Population group;
            };
            std::vector<Jump> jumps;
            for (size_t tile = 0; tile < tiles_.size(); ++tile)
                for (const auto &p : tiles_[tile])
                {
                    if (species_[p.species].type != Taxonomy::BiologicalType::BIRD || p.count < 20.0f)
                        continue;
                    Draws rng = draws(tile, 0x10000000000ULL | p.species);
                    const double generations = h / 1000.0;
                    if (Det::unit(rng) >= settings_.jumpRate * generations)
                        continue;
                    // Le vol part vers le large, puis erre jusqu'à la première terre.
                    std::vector<int> open;
                    for (int n : neighbors_[tile])
                        if (environments_[n].water)
                            open.push_back(n);
                    if (open.empty())
                        continue;
                    size_t at = open[Det::UniformInt<size_t>(0, open.size() - 1)(rng)];
                    for (int leg = 0; leg < 8 && environments_[at].water; ++leg)
                        at = neighbors_[at][Det::UniformInt<size_t>(0, neighbors_[at].size() - 1)(rng)];
                    if (at == tile || environments_[at].water || habitability(Taxonomy::BiologicalType::BIRD, at) <= 0.0)
                        continue;
                    Population few = p;
                    few.count = 4.0f;
                    few.isolated = 0.0f;
                    jumps.push_back({tile, at, few});
                }
            for (const auto &j : jumps)
            {
                for (auto &p : tiles_[j.from])
                    if (p.species == j.group.species)
                        p.count -= j.group.count;
                absorb(tiles_[j.to], j.group);
            }
        }

        /// @brief Les populations d'une espèce sans contact avec la principale accumulent leur
        /// isolement ; assez longtemps et assez différentes, elles deviennent une espèce.
        void checkSpeciation(double h)
        {
            sinceSpeciation_ += h;
            if (sinceSpeciation_ < 500.0)
                return;
            const double elapsed = sinceSpeciation_;
            sinceSpeciation_ = 0.0;

            const size_t speciesCount = species_.size();
            std::vector<std::vector<int>> home(speciesCount);
            for (size_t t = 0; t < tiles_.size(); ++t)
                for (const auto &p : tiles_[t])
                    home[p.species].push_back(static_cast<int>(t));

            std::vector<int> mark(tiles_.size(), -1);
            for (size_t s = 0; s < speciesCount; ++s)
            {
                if (home[s].size() < 2)
                    continue;
                const uint32_t id = static_cast<uint32_t>(s);
                const auto type = species_[s].type;
                const auto find = [&](int tile) -> Population *
                {
                    for (auto &p : tiles_[tile])
                        if (p.species == id)
                            return &p;
                    return nullptr;
                };
                const auto occupied = [&](int tile)
                {
                    const Population *p = find(tile);
                    return p && p->count >= rules_.speciationMinCellPopulation;
                };

                std::vector<std::vector<int>> parts;
                for (int start : home[s])
                {
                    if (mark[start] >= 0 || !occupied(start))
                        continue;
                    std::vector<int> part{start};
                    mark[start] = static_cast<int>(parts.size());
                    const bool flies = type == Taxonomy::BiologicalType::BIRD;
                    for (size_t head = 0; head < part.size(); ++head)
                    {
                        const int t = part[head];
                        for (int n : neighbors_[t])
                        {
                            const auto visit = [&](int to)
                            {
                                if (mark[to] < 0 && occupied(to))
                                {
                                    mark[to] = static_cast<int>(parts.size());
                                    part.push_back(to);
                                }
                            };
                            if (connected(type, t, n))
                                visit(n);
                            // Un bras de mer d'une tuile n'arrête pas les oiseaux.
                            if (flies && environments_[n].water)
                                for (int m : neighbors_[n])
                                    visit(m);
                        }
                    }
                    parts.push_back(std::move(part));
                }
                for (int t : home[s])
                    mark[t] = -1;
                if (parts.size() < 2)
                {
                    for (int t : home[s])
                        if (Population *p = find(t))
                            p->isolated = 0.0f;
                    continue;
                }

                struct Sum
                {
                    double count = 0.0, isolated = 1e18;
                    std::array<double, TRAITS> mean{}, square{}, var{};
                };
                const auto sum = [&](const std::vector<int> &part)
                {
                    Sum out;
                    for (int t : part)
                    {
                        const Population &p = *find(t);
                        out.count += p.count;
                        out.isolated = std::min<double>(out.isolated, p.isolated);
                        for (size_t k = 0; k < TRAITS; ++k)
                        {
                            out.mean[k] += static_cast<double>(p.count) * p.mean[k];
                            out.square[k] += static_cast<double>(p.count) * p.mean[k] * p.mean[k];
                            out.var[k] += static_cast<double>(p.count) * p.var[k];
                        }
                    }
                    for (size_t k = 0; k < TRAITS; ++k)
                    {
                        out.mean[k] /= out.count;
                        out.var[k] = out.var[k] / out.count + std::max(0.0, out.square[k] / out.count - out.mean[k] * out.mean[k]);
                    }
                    return out;
                };

                size_t main = 0;
                std::vector<double> sizes(parts.size(), 0.0);
                for (size_t i = 0; i < parts.size(); ++i)
                    for (int t : parts[i])
                        sizes[i] += find(t)->count;
                for (size_t i = 1; i < parts.size(); ++i)
                    if (sizes[i] > sizes[main])
                        main = i;
                for (int t : parts[main])
                    find(t)->isolated = 0.0f;
                for (size_t i = 0; i < parts.size(); ++i)
                    if (i != main)
                        for (int t : parts[i])
                            find(t)->isolated += static_cast<float>(elapsed);

                const Sum core = sum(parts[main]);
                for (size_t i = 0; i < parts.size(); ++i)
                {
                    if (i == main || sizes[i] < rules_.speciationMinPopulation)
                        continue;
                    const Sum apart = sum(parts[i]);
                    if (apart.isolated < rules_.speciationIsolationGenerations)
                        continue;
                    // La même mesure que le moteur individuel : écart entre groupes moins écart interne.
                    double between = 0.0, withinA = 0.0, withinB = 0.0;
                    for (size_t k = 0; k < TRAITS; ++k)
                    {
                        const double d = core.mean[k] - apart.mean[k];
                        between += d * d + core.var[k] + apart.var[k];
                        withinA += 2.0 * core.var[k];
                        withinB += 2.0 * apart.var[k];
                    }
                    const double distance = std::sqrt(between / TRAITS);
                    const double within = 0.5 * (std::sqrt(withinA / TRAITS) + std::sqrt(withinB / TRAITS));
                    if (distance - within < rules_.speciationDivergenceMargin)
                        continue;
                    split(id, parts[i]);
                }
            }
        }

        void split(uint32_t parent, const std::vector<int> &part)
        {
            const auto type = species_[parent].type;
            const std::string name = taxonomy_.registerNewSpecies(type, {}, "", species_[parent].name);
            int heart = part.front();
            float most = 0.0f;
            for (int t : part)
                for (const auto &p : tiles_[t])
                    if (p.species == parent && p.count > most)
                    {
                        most = p.count;
                        heart = t;
                    }
            const uint32_t id = addSpecies(name, type, static_cast<int>(parent), heart);
            for (int t : part)
            {
                auto &tile = tiles_[t];
                for (size_t i = 0; i < tile.size(); ++i)
                    if (tile[i].species == parent)
                    {
                        Population moved = tile[i];
                        tile.erase(tile.begin() + i);
                        moved.species = id;
                        moved.isolated = 0.0f;
                        absorb(tile, moved);
                        break;
                    }
            }
            events_.push_back({clock_, "new_species", id, static_cast<int>(parent), heart});
        }

        void checkExtinction()
        {
            std::vector<uint8_t> alive(species_.size(), 0);
            for (const auto &tile : tiles_)
                for (const auto &p : tile)
                    alive[p.species] = 1;
            for (size_t s = 0; s < species_.size(); ++s)
                if (!alive[s] && species_[s].extinct < 0.0)
                {
                    species_[s].extinct = clock_;
                    events_.push_back({clock_, "extinction", static_cast<uint32_t>(s), -1, species_[s].originTile});
                }
        }
    };

} // namespace Serina::Meta
