#pragma once

// Le protocole du daemon (voir docs/SERINA_DAEMON_PROTOCOL.md) : un registre
// thread-safe de UnifiedWorldSimulator vivants, et le dispatch de commandes
// JSON qui les pilote. Extrait dans un header (plutôt que gardé dans
// serina_daemon.cpp) pour que Catch2 puisse tester handleCommand()
// directement, sans ouvrir de vraie socket. N'est inclus que par
// serina_daemon.cpp et ses tests, jamais par les headers de simulation
// principaux, pour ne pas leur ajouter la dépendance nlohmann/json.

#include "NetSocket.hpp"
#include "WorldSimulation.hpp"
#include "Planet.hpp"
#include "SimulationSerialization.hpp"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace Serina::Daemon
{
    /// À augmenter quand une réponse change de forme, avec REQUIRED_PROTOCOL dans
    /// api/services/simulationEngine.js : un ancien moteur est refusé, pas affiché à moitié.
    inline constexpr int PROTOCOL_VERSION = 10;

    using json = nlohmann::json;

    inline json errorJson(const std::string &msg)
    {
        json j;
        j["status"] = "error";
        j["error"] = msg;
        return j;
    }

    inline json successJson()
    {
        json j;
        j["status"] = "success";
        return j;
    }

    inline json regionToJson(const Simulation::RegionSnapshot &r)
    {
        return {
            {"gridX", r.gridX},
            {"gridY", r.gridY},
            {"environmentType", static_cast<int>(r.environmentType)},
            {"environmentName", r.environmentName},
            {"temperature", r.temperature},
            {"primaryProducers", r.primaryProducers},
            {"predationPressure", r.predationPressure},
            {"competitionIntensity", r.competitionIntensity},
            {"climaticStress", r.climaticStress},
            {"population", r.population},
            {"plants", r.plants},
            {"carrion", r.carrion},
            {"rain", r.rain},
            {"moisture", r.moisture},
            {"fire", r.fire},
            {"scorch", r.scorch}};
    }

    inline json individualToJson(const Simulation::IndividualSnapshot &ind)
    {
        return {
            {"id", ind.id},
            {"species", ind.species},
            {"x", ind.x},
            {"y", ind.y},
            {"energy", ind.energy},
            {"age", ind.age},
            {"biologicalType", static_cast<int>(ind.biologicalType)},
            {"sizeScale", ind.sizeScale},
            {"elongation", ind.elongation},
            {"camouflage", ind.camouflage},
            {"ornamentTier", ind.ornamentTier},
            {"sensoryProminence", ind.sensoryProminence},
            {"patternTier", ind.patternTier},
                    {"insulation", ind.insulation},
                    {"diet", ind.diet}};
    }

    inline json lineageToJson(const Simulation::LineageSnapshot &l, const Simulation::UnifiedWorldSimulator &sim)
    {
        const auto &t = l.averageTraits;
        return {
            {"speciesName", l.speciesName},
            {"biologicalType", static_cast<int>(l.biologicalType)},
            {"population", l.population},
            {"averageFitness", l.averageFitness},
            {"geneticDiversity", l.geneticDiversity},
            {"regionsOccupied", l.regionsOccupied},
            {"adaptations", l.adaptations},
            {"innovations", l.innovations},
            {"tally", {{"births", l.tally.births},
                       {"starved", l.tally.starved},
                       {"oldAge", l.tally.oldAge},
                       {"eaten", l.tally.eaten},
                       {"burned", l.tally.burned},
                       {"disaster", l.tally.disaster}}},
            {"hasBrain", sim.hasBrain(l.speciesName)},
            {"brainComplexity", sim.getBrainComplexity(l.speciesName)},
            // Moyenne réelle des 12 traits diploïdes sur tous les individus
            // vivants de cette lignée (valeurs réelles bornées, voir
            // Genetics::TRAIT_BOUNDS -- pas [0,1]) -- pour une fiche
            // d'espèce complète, pas seulement les quelques traits déjà
            // utilisés pour le rendu visuel des individus sur la carte.
            {"averageTraits", {{"size", t.size},
                                {"speed", t.speed},
                                {"energyEfficiency", t.energyEfficiency},
                                {"reproductionRate", t.reproductionRate},
                                {"aggression", t.aggression},
                                {"intelligence", t.intelligence},
                                {"longevity", t.longevity},
                                {"resistance", t.resistance},
                                {"visionRange", t.visionRange},
                                {"hearingAcuity", t.hearingAcuity},
                                {"camouflage", t.camouflage},
                                {"socialBehavior", t.socialBehavior},
                                {"insulation", t.insulation},
                                {"diet", t.diet}}}};
    }

    inline json speciationEventToJson(const Simulation::SpeciationEvent &e)
    {
        return {
            {"parentSpecies", e.parentSpecies},
            {"newSpecies", e.newSpecies},
            {"generation", e.generation},
            {"geneticDistanceAtSplit", e.geneticDistanceAtSplit}};
    }

    /// @brief Un signal de convergence évolutive candidat (Chantier G2) --
    /// voir Simulation::ConvergenceSignal pour ce qu'il représente et ne
    /// représente pas.
    inline json convergenceSignalToJson(const Simulation::ConvergenceSignal &s)
    {
        return {
            {"speciesA", s.speciesA},
            {"speciesB", s.speciesB},
            {"generation", s.generation},
            {"traitDistance", s.traitDistance},
            {"geneticDistance", s.geneticDistance},
            {"traitDistanceDelta", s.traitDistanceDelta},
            {"geneticDistanceDelta", s.geneticDistanceDelta}};
    }

    /// @brief Un moment marquant, tel que le moteur l'a vu (voir Simulation::Moment).
    inline json momentToJson(const Simulation::Moment &m)
    {
        return {
            {"generation", m.generation},
            {"kind", m.kind},
            {"species", m.species},
            {"relatedSpecies", m.relatedSpecies},
            {"biologicalType", m.biologicalType},
            {"gridX", m.gridX},
            {"gridY", m.gridY},
            {"individualId", m.individualId},
            {"before", m.before},
            {"after", m.after},
            {"cause", m.cause},
            {"importance", m.importance}};
    }

    /// Rangs de planète acceptés à la création : de 162 à 2 621 442 tuiles.
    inline constexpr int MIN_PLANET_FREQUENCY = 4;

    /// @brief Base64 (RFC 4648), pour les champs binaires des réponses.
    inline std::string base64(const std::vector<uint8_t> &bytes)
    {
        static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string out;
        out.reserve((bytes.size() + 2) / 3 * 4);
        for (size_t i = 0; i < bytes.size(); i += 3)
        {
            const size_t left = bytes.size() - i;
            const uint32_t v = (static_cast<uint32_t>(bytes[i]) << 16) |
                               (left > 1 ? static_cast<uint32_t>(bytes[i + 1]) << 8 : 0u) |
                               (left > 2 ? static_cast<uint32_t>(bytes[i + 2]) : 0u);
            out += alphabet[v >> 18];
            out += alphabet[(v >> 12) & 63];
            out += left > 1 ? alphabet[(v >> 6) & 63] : '=';
            out += left > 2 ? alphabet[v & 63] : '=';
        }
        return out;
    }

    /// @brief La planète en neuf octets par tuile. Le client reconstruit la grille lui-même, qui ne
    /// dépend que du rang (web/src/map/geodesicGrid.ts). Entiers petit-boutistes.
    inline json encodePlanet(const Planet::Planet &planet)
    {
        const auto &tiles = planet.tiles();
        std::vector<uint8_t> biome, elevation, temperature, rainfall, river, downstream, plate;
        biome.reserve(tiles.size());
        river.reserve(tiles.size());
        downstream.reserve(tiles.size());
        plate.reserve(tiles.size());
        elevation.reserve(2 * tiles.size());
        temperature.reserve(tiles.size());
        rainfall.reserve(2 * tiles.size());
        auto rounded = [](double value, long low, long high) { return std::clamp(std::lround(value), low, high); };
        auto push16 = [](std::vector<uint8_t> &out, long value) {
            const auto bits = static_cast<uint16_t>(value);
            out.push_back(static_cast<uint8_t>(bits & 0xFF));
            out.push_back(static_cast<uint8_t>(bits >> 8));
        };
        for (const auto &t : tiles)
        {
            biome.push_back(static_cast<uint8_t>(t.biome));
            push16(elevation, rounded(t.elevationKm * 1000.0, -32768, 32767)); // mètres
            temperature.push_back(static_cast<uint8_t>(static_cast<int8_t>(rounded(t.temperature, -128, 127))));
            push16(rainfall, rounded(t.rainfall, 0, 65535)); // mm par an
            // Rivière : 0 sans, puis 1 à 255 selon le débit, en échelle logarithmique.
            const bool flowing = !t.water && t.flow >= Planet::RIVER_FLOW;
            river.push_back(flowing ? static_cast<uint8_t>(rounded(1.0 + 254.0 * Det::log(t.flow / Planet::RIVER_FLOW) / Det::log(32.0), 1, 255)) : 0);
            // Aval : rang de la voisine parmi les voisines triées, 255 s'il n'y en a pas.
            const auto at = std::find(t.neighbors.begin(), t.neighbors.end(), t.downstream);
            downstream.push_back(at == t.neighbors.end() ? 255 : static_cast<uint8_t>(at - t.neighbors.begin()));
            plate.push_back(static_cast<uint8_t>(t.plate | static_cast<int>(t.boundary) << 5));
        }
        return {{"frequency", planet.settings().frequency},
                {"tileCount", tiles.size()},
                {"home", planet.homeTile()},
                {"biome", base64(biome)},
                {"elevation", base64(elevation)},
                {"temperature", base64(temperature)},
                {"rainfall", base64(rainfall)},
                {"river", base64(river)},
                {"downstream", base64(downstream)},
                {"plate", base64(plate)}};
    }

    /// @brief Une simulation vivante gérée par le daemon : son état réel,
    /// un mutex propre (le fil de tick et les fils de requête client y
    /// accèdent concurremment) et le rythme auquel elle avance seule quand
    /// elle est en lecture ("play").
    struct ManagedSimulation
    {
        std::unique_ptr<Simulation::UnifiedWorldSimulator> sim;
        std::mutex mutex;
        /// La planète encodée, calculée à la première demande. Elle ne dépend que de la graine et
        /// du rang, fixés à la création : sa génération ne bloque donc pas les ticks.
        std::mutex planetMutex;
        json planet;
        std::atomic<bool> running{false};
        std::atomic<int> tickIntervalMs{500};
        std::chrono::steady_clock::time_point lastTick{std::chrono::steady_clock::now()};
    };

    /// @brief Registre thread-safe des simulations actives. Deux niveaux de
    /// verrouillage : `registryMutex_` protège la table elle-même (création/
    /// destruction/liste), le mutex propre à chaque `ManagedSimulation`
    /// protège son état pendant qu'on la fait avancer ou qu'on la lit.
    class SimulationRegistry
    {
    public:
        json create(const std::string &id, uint32_t founderCount, bool hasSeed, uint32_t seed,
                    int planetFrequency = 16)
        {
            if (planetFrequency < MIN_PLANET_FREQUENCY || planetFrequency > Planet::MAX_FREQUENCY)
                return errorJson("planetFrequency must be between " + std::to_string(MIN_PLANET_FREQUENCY) +
                                 " and " + std::to_string(Planet::MAX_FREQUENCY));

            std::lock_guard<std::mutex> lock(registryMutex_);
            if (sims_.count(id))
                return errorJson("simulation '" + id + "' already exists");

            auto managed = std::make_shared<ManagedSimulation>();
            Simulation::WorldSimulationParameters params{};
            params.planetFrequency = planetFrequency;
            managed->sim = hasSeed
                               ? std::make_unique<Simulation::UnifiedWorldSimulator>(params, seed)
                               : std::make_unique<Simulation::UnifiedWorldSimulator>(params);
            managed->sim->seedFounderSpecies(founderCount);

            json result = successJson();
            result["simulationId"] = id;
            result["generation"] = managed->sim->getGeneration();
            result["population"] = managed->sim->getPopulationCount();
            sims_.emplace(id, std::move(managed));
            return result;
        }

        /// @brief Reconstruit une simulation vivante à partir d'un instantané
        /// JSON complet produit par `save` (voir
        /// UnifiedWorldSimulator::toJson()/fromJson(),
        /// SimulationSerialization.hpp) -- pour reprendre une simulation
        /// sauvegardée après un arrêt ou un redémarrage du daemon.
        json load(const std::string &id, const json &snapshot)
        {
            std::lock_guard<std::mutex> lock(registryMutex_);
            if (sims_.count(id))
                return errorJson("simulation '" + id + "' already exists");

            auto managed = std::make_shared<ManagedSimulation>();
            managed->sim = Simulation::UnifiedWorldSimulator::fromJson(snapshot);

            json result = successJson();
            result["simulationId"] = id;
            result["generation"] = managed->sim->getGeneration();
            result["population"] = managed->sim->getPopulationCount();
            sims_.emplace(id, std::move(managed));
            return result;
        }

        json destroy(const std::string &id)
        {
            std::lock_guard<std::mutex> lock(registryMutex_);
            auto it = sims_.find(id);
            if (it == sims_.end())
                return errorJson("simulation '" + id + "' not found");
            sims_.erase(it);
            return successJson();
        }

        json list()
        {
            std::lock_guard<std::mutex> lock(registryMutex_);
            json result = successJson();
            result["simulations"] = json::array();
            for (auto &[id, managed] : sims_)
            {
                std::lock_guard<std::mutex> simLock(managed->mutex);
                result["simulations"].push_back({{"id", id},
                                                   {"running", managed->running.load()},
                                                   {"generation", managed->sim->getGeneration()},
                                                   {"population", managed->sim->getPopulationCount()}});
            }
            return result;
        }

        /// @brief La simulation elle-même, pour un travail qui ne doit pas bloquer ses ticks.
        std::shared_ptr<ManagedSimulation> find(const std::string &id)
        {
            std::lock_guard<std::mutex> lock(registryMutex_);
            auto it = sims_.find(id);
            return it == sims_.end() ? nullptr : it->second;
        }

        /// @brief Localise, verrouille et opère sur une simulation ; sinon
        /// une erreur JSON claire plutôt qu'un plantage.
        template <typename Fn>
        json withSimulation(const std::string &id, Fn &&fn)
        {
            std::shared_ptr<ManagedSimulation> managed;
            {
                std::lock_guard<std::mutex> lock(registryMutex_);
                auto it = sims_.find(id);
                if (it == sims_.end())
                    return errorJson("simulation '" + id + "' not found");
                managed = it->second; // copie : garde l'objet vivant même si destroy() retire l'entrée entre-temps
            }
            std::lock_guard<std::mutex> simLock(managed->mutex);
            return fn(*managed);
        }

        /// @brief Appelé en boucle par le fil planificateur : fait avancer
        /// chaque simulation en lecture dont l'intervalle configuré s'est
        /// écoulé, une vraie boucle temps réel, pas seulement un pas par
        /// requête client.
        void tickAll()
        {
            std::vector<std::shared_ptr<ManagedSimulation>> candidates;
            {
                std::lock_guard<std::mutex> lock(registryMutex_);
                for (auto &[id, managed] : sims_)
                    if (managed->running.load())
                        candidates.push_back(managed); // copie : voir le commentaire sur sims_
            }

            auto now = std::chrono::steady_clock::now();
            for (auto &managed : candidates)
            {
                std::lock_guard<std::mutex> simLock(managed->mutex);
                if (!managed->running.load())
                    continue;
                auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - managed->lastTick).count();
                if (elapsedMs >= managed->tickIntervalMs.load())
                {
                    managed->sim->step();
                    managed->lastTick = now;
                    // Extinction totale : rien à faire avancer. Sans ça,
                    // `step()` continue d'incrémenter la génération sur un
                    // monde vide indéfiniment (observé en production :
                    // ~4200 générations "avancées" pour rien après une
                    // vraie extinction, jusqu'à un arrêt manuel). La mise
                    // en pause automatique est visible côté client dès le
                    // prochain sondage (`status.running`, voir
                    // SimulationContext.tsx).
                    if (managed->sim->getPopulationCount() == 0)
                        managed->running = false;
                }
            }
        }

        size_t count() const
        {
            std::lock_guard<std::mutex> lock(registryMutex_);
            return sims_.size();
        }

    private:
        mutable std::mutex registryMutex_;
        // shared_ptr, pas unique_ptr : withSimulation() et tickAll() relâchent
        // registryMutex_ avant d'utiliser l'entrée (pour ne jamais bloquer tout
        // le registre pendant qu'une simulation avance), donc destroy() peut
        // retirer une entrée de la table pendant qu'un autre fil la tient déjà
        // en main. Avec un unique_ptr, ce retrait détruisait l'objet (mutex
        // compris) sous les pieds de l'autre fil -- use-after-free réel observé
        // en production (crash du daemon, code de sortie 0xC0000005) quand deux
        // `stop` arrivaient à quelques millisecondes d'écart. Une copie du
        // shared_ptr, prise sous registryMutex_ avant de le relâcher, garde
        // l'objet vivant tant que ce fil s'en sert, quoi que fasse destroy().
        std::unordered_map<std::string, std::shared_ptr<ManagedSimulation>> sims_;
    };

    /// @brief Traite une requête JSON-lines déjà parsée et renvoie la
    /// réponse, fonction pure testable sans ouvrir de socket réelle.
    inline json handleCommand(SimulationRegistry &registry, const json &request)
    {
        json response;
        response["id"] = request.value("id", 0);

        std::string command = request.value("command", "");
        std::string simulationId = request.value("simulationId", "");

        json result;
        if (command == "create")
        {
            uint32_t founderCount = request.value("founderCount", 40u);
            bool hasSeed = request.contains("seed");
            uint32_t seed = hasSeed ? request.at("seed").get<uint32_t>() : 0u;
            int planetFrequency = request.value("planetFrequency", 16);
            result = registry.create(simulationId, founderCount, hasSeed, seed, planetFrequency);
        }
        else if (command == "destroy")
        {
            result = registry.destroy(simulationId);
        }
        else if (command == "save")
        {
            result = registry.withSimulation(simulationId, [&](ManagedSimulation &m)
                                              {
                json r = successJson();
                r["snapshot"] = m.sim->toJson();
                return r; });
        }
        else if (command == "load")
        {
            if (!request.contains("snapshot"))
                result = errorJson("load requires a 'snapshot' field");
            else
                result = registry.load(simulationId, request.at("snapshot"));
        }
        else if (command == "list")
        {
            result = registry.list();
        }
        else if (command == "play")
        {
            int ticksPerSecond = request.value("ticksPerSecond", 2);
            result = registry.withSimulation(simulationId, [&](ManagedSimulation &m)
                                              {
                m.tickIntervalMs = std::max(10, 1000 / std::max(1, ticksPerSecond));
                m.running = true;
                return successJson(); });
        }
        else if (command == "pause")
        {
            result = registry.withSimulation(simulationId, [&](ManagedSimulation &m)
                                              {
                m.running = false;
                return successJson(); });
        }
        else if (command == "step")
        {
            uint32_t count = request.value("count", 1u);
            result = registry.withSimulation(simulationId, [&](ManagedSimulation &m)
                                              {
                for (uint32_t i = 0; i < count; ++i)
                {
                    m.sim->step();
                    // Extinction totale : inutile de continuer à avancer un
                    // monde vide sur le reste du compte demandé (voir le
                    // même garde-fou dans tickAll()).
                    if (m.sim->getPopulationCount() == 0)
                    {
                        m.running = false;
                        break;
                    }
                }
                json r = successJson();
                r["generation"] = m.sim->getGeneration();
                return r; });
        }
        else if (command == "status")
        {
            result = registry.withSimulation(simulationId, [&](ManagedSimulation &m)
                                              {
                json r = successJson();
                r["generation"] = m.sim->getGeneration();
                r["population"] = m.sim->getPopulationCount();
                r["running"] = m.running.load();
                r["year"] = m.sim->getYear();
                r["season"] = m.sim->getSeason();
                r["climateOffset"] = m.sim->getClimateOffset();
                auto lineages = m.sim->getLineageSnapshots();
                r["speciesCount"] = lineages.size();
                r["lineages"] = json::array();
                for (const auto &l : lineages)
                    r["lineages"].push_back(lineageToJson(l, *m.sim));
                // Un compte, pas la liste complète (voir la commande
                // "lineages" pour l'historique détaillé) -- nommé
                // différemment pour ne pas faire porter deux formes
                // différentes (nombre ici, tableau là-bas) au même nom de
                // champ dans le protocole.
                r["speciationEventCount"] = m.sim->getSpeciationEvents().size();
                return r; });
        }
        else if (command == "regions")
        {
            result = registry.withSimulation(simulationId, [&](ManagedSimulation &m)
                                              {
                json r = successJson();
                r["gridWidth"] = m.sim->getGrid().getWidth();
                r["gridHeight"] = m.sim->getGrid().getHeight();
                r["cellSize"] = m.sim->getCellSize();
                r["regions"] = json::array();
                for (const auto &region : m.sim->getRegionSnapshots())
                    r["regions"].push_back(regionToJson(region));
                r["lightning"] = json::array();
                for (const auto &strike : m.sim->getLightningSnapshots())
                    r["lightning"].push_back({{"x", strike.x}, {"y", strike.y}, {"age", strike.age}, {"ignited", strike.ignited}});
                return r; });
        }
        else if (command == "individuals")
        {
            result = registry.withSimulation(simulationId, [&](ManagedSimulation &m)
                                              {
                json r = successJson();
                r["individuals"] = json::array();
                for (const auto &ind : m.sim->getIndividualSnapshots())
                    r["individuals"].push_back(individualToJson(ind));
                r["corpses"] = json::array();
                for (const auto &corpse : m.sim->getCorpseSnapshots())
                    r["corpses"].push_back({{"id", corpse.id},
                                            {"species", corpse.species},
                                            {"x", corpse.x},
                                            {"y", corpse.y},
                                            {"biologicalType", static_cast<int>(corpse.biologicalType)},
                                            {"sizeScale", corpse.sizeScale},
                                            {"age", corpse.age},
                                            {"eaten", corpse.eaten}});
                return r; });
        }
        else if (command == "lineages")
        {
            result = registry.withSimulation(simulationId, [&](ManagedSimulation &m)
                                              {
                json r = successJson();
                r["lineages"] = json::array();
                for (const auto &l : m.sim->getLineageSnapshots())
                    r["lineages"].push_back(lineageToJson(l, *m.sim));
                r["speciationEvents"] = json::array();
                for (const auto &e : m.sim->getSpeciationEvents())
                    r["speciationEvents"].push_back(speciationEventToJson(e));
                r["extinctionEvents"] = json::array();
                for (const auto &e : m.sim->getExtinctionEvents())
                    r["extinctionEvents"].push_back({{"species", e.species}, {"generation", e.generation}, {"lastPopulation", e.lastPopulation}});
                r["interventions"] = json::array();
                for (const auto &i : m.sim->getInterventions())
                    r["interventions"].push_back({{"generation", i.generation}, {"kind", i.kind}, {"gridX", i.gridX}, {"gridY", i.gridY}, {"value", i.value}, {"outcome", i.outcome}});
                r["moments"] = json::array();
                for (const auto &moment : m.sim->getMoments())
                    r["moments"].push_back(momentToJson(moment));
                r["convergenceSignals"] = json::array();
                for (const auto &s : m.sim->getConvergenceSignals())
                    r["convergenceSignals"].push_back(convergenceSignalToJson(s));
                return r; });
        }
        else if (command == "history")
        {
            result = registry.withSimulation(simulationId, [&](ManagedSimulation &m)
                                              {
                json r = successJson();
                r["samples"] = json::array();
                for (const auto &h : m.sim->getHistory())
                    r["samples"].push_back({{"tick", h.generation},
                                            {"population", h.population},
                                            {"species", h.speciesCount},
                                            {"energy", h.totalEnergy},
                                            {"diversity", h.meanDiversity},
                                            {"bySpecies", h.bySpecies}});
                return r; });
        }
        else if (command == "intervene")
        {
            result = registry.withSimulation(simulationId, [&](ManagedSimulation &m)
                                              {
                auto [ok, message] = m.sim->intervene(request.value("kind", std::string()), request.value("gridX", -1),
                                                      request.value("gridY", -1), request.value("value", 0.0), request.value("group", 0));
                json r = ok ? successJson() : errorJson(message);
                r["outcome"] = message;
                return r; });
        }
        else if (command == "planet")
        {
            if (auto managed = registry.find(simulationId))
            {
                std::lock_guard<std::mutex> lock(managed->planetMutex);
                if (managed->planet.is_null())
                {
                    // La planète se régénère depuis la graine du monde : rien à sauvegarder.
                    Planet::Settings settings;
                    settings.frequency = managed->sim->getParams().planetFrequency;
                    managed->planet = encodePlanet(Planet::Planet(managed->sim->getSeed(), settings));
                }
                result = successJson();
                result.update(managed->planet);
            }
            else
                result = errorJson("simulation '" + simulationId + "' not found");
        }
        else if (command == "ping")
        {
            result = successJson();
            result["protocolVersion"] = PROTOCOL_VERSION;
        }
        else
        {
            result = errorJson("unknown command '" + command + "'");
        }

        for (auto it = result.begin(); it != result.end(); ++it)
            response[it.key()] = it.value();
        return response;
    }

    /// @brief Une connexion partagée entre le fil qui la lit (une ligne à
    /// la fois, jamais concurrent avec lui-même) et les fils qui y écrivent
    /// une réponse (protégés par writeMutex, jamais deux écritures
    /// entrelacées). recv()/send() sur un même socket depuis des fils
    /// différents est sûr côté OS ; seule l'écriture doit être sérialisée
    /// pour ne jamais mélanger deux lignes JSON.
    struct SharedConnection
    {
        Net::TcpConnection conn;
        std::mutex writeMutex;
        explicit SharedConnection(Net::TcpConnection c) : conn(std::move(c)) {}
    };

    /// @brief Traite une ligne déjà lue sur son propre fil, pour qu'une
    /// commande lente sur une simulation (un step() qui met du temps à
    /// cause d'une population nombreuse, par exemple) ne bloque jamais la
    /// lecture de la ligne suivante -- l'ancien design traitait chaque
    /// requête en série sur le fil de lecture, si bien qu'une seule
    /// simulation lente ou bloquée pouvait affamer toutes les autres, y
    /// compris une nouvelle commande "create" (bug réel observé : deux
    /// simulations abandonnées ont fini par empêcher toute nouvelle
    /// simulation de démarrer).
    inline void handleLine(SimulationRegistry &registry, std::shared_ptr<SharedConnection> shared, std::string line)
    {
        json response;
        try
        {
            json request = json::parse(line);
            response = handleCommand(registry, request);
        }
        catch (const std::exception &e)
        {
            response = errorJson(std::string("malformed request: ") + e.what());
        }

        std::lock_guard<std::mutex> lock(shared->writeMutex);
        shared->conn.writeLine(response.dump());
    }

    /// @brief Boucle de connexion réelle : lit une ligne, dispatch son
    /// traitement sur un fil détaché, boucle immédiatement sur la ligne
    /// suivante sans attendre la réponse. Utilisée par serina_daemon.cpp ET
    /// par les tests, pour que les tests exercent exactement le code qui
    /// tourne réellement plutôt qu'une version simplifiée dupliquée.
    inline void handleConnection(SimulationRegistry &registry, Net::TcpConnection connection)
    {
        auto shared = std::make_shared<SharedConnection>(std::move(connection));
        std::string line;
        while (shared->conn.readLine(line))
        {
            if (line.empty())
                continue;
            std::thread(handleLine, std::ref(registry), shared, line).detach();
        }
    }

} // namespace Serina::Daemon
