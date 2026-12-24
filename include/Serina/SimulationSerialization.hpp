#pragma once

// Sérialisation complète (aller-retour) d'une simulation vivante, pour la
// sauvegarde/reprise (Chantier H du plan de refonte RimWorld). Délibérément
// séparé de WorldSimulation.hpp/AdvancedGenetics.hpp/NEAT.hpp/
// PopulationManager.hpp : ces headers de simulation ne dépendent pas de
// nlohmann/json (seul ce fichier et DaemonProtocol.hpp le font), pour ne pas
// imposer cette dépendance à l'ancien pipeline (SerinaSimulator.hpp) ni aux
// tests qui n'en ont pas besoin.
//
// À la différence de DaemonProtocol.hpp (qui ne construit que des résumés à
// sens unique pour le protocole réseau -- IndividualSnapshot, RegionSnapshot,
// etc., déjà allégés), tout ce qui est sérialisé ici doit reconstruire un
// état RÉELLEMENT équivalent : génomes diploïdes complets (24 allèles par
// organisme, pas seulement le phénotype), topologie NEAT complète avec son
// propre générateur aléatoire, et le générateur aléatoire du simulateur
// lui-même -- voir le plan pour le détail de ce qui est sciemment REGÉNÉRÉ
// plutôt que sérialisé (grid_/environments_/constraints_/taxonomy_,
// déterministes à partir de (params, seed) depuis la correction du bug de
// reproductibilité du générateur de noms d'espèces -- voir le constructeur
// de UnifiedWorldSimulator). Le membre interactions_
// (EcologicalInteractionManager, déjà inerte pour ce moteur) a depuis été
// retiré entièrement de UnifiedWorldSimulator au profit d'une classification
// par traits réels sans état à sérialiser -- voir TraitEcology.hpp
// (Chantier F). ecologicalPressure_/lastConvergenceSample_/
// convergenceSignals_ (Chantiers F/G1/G2) SONT en revanche sérialisés : le
// premier est une vraie entrée du cerveau de chaque lignée au step suivant
// (omis initialement, trouvé en vérifiant empiriquement qu'une reprise
// restait bit-identique à une simulation jamais interrompue -- elle ne
// l'était pas, précisément à cause de cet oubli), les deux autres pour ne
// pas perdre un signal de convergence en cours de détection ni l'historique
// déjà observé.

#include "WorldSimulation.hpp"
#include <nlohmann/json.hpp>
#include <sstream>

namespace Serina::Simulation
{
    using json = nlohmann::json;

    // === Genetics::Allele / GeneticTrait / AdvancedGenome ===

    inline json alleleToJson(const Genetics::Allele &a)
    {
        return json{{"value", a.value}, {"dominance", a.dominance}, {"isDominant", a.isDominant}, {"generation", a.generation}};
    }

    inline Genetics::Allele alleleFromJson(const json &j)
    {
        return Genetics::Allele(j.at("value").get<double>(), j.at("dominance").get<double>(),
                                 j.at("isDominant").get<bool>(), j.at("generation").get<uint32_t>());
    }

    inline json geneticTraitToJson(const Genetics::GeneticTrait &t)
    {
        return json{{"type", static_cast<int>(t.type)},
                     {"maternal", alleleToJson(t.alleles.first)},
                     {"paternal", alleleToJson(t.alleles.second)}};
    }

    inline Genetics::GeneticTrait geneticTraitFromJson(const json &j)
    {
        return Genetics::GeneticTrait(static_cast<Genetics::TraitType>(j.at("type").get<int>()),
                                       alleleFromJson(j.at("maternal")), alleleFromJson(j.at("paternal")));
    }

    /// @brief Les 24 allèles complets (12 traits x 2), pas seulement le
    /// phénotype -- perdre la dominance/l'origine de chaque allèle
    /// romprait un croisement ou une mutation futurs corrects. Inclut aussi
    /// l'état exact du générateur propre à ce génome (rng_, voir
    /// AdvancedGenetics.hpp) -- sans lui, une lignée reprise muterait de
    /// façon imprévisible plutôt que de continuer son propre flux
    /// déterministe là où la sauvegarde l'a interrompu.
    inline json genomeToJson(const Genetics::AdvancedGenome &g)
    {
        json traits = json::array();
        for (const auto &t : g.getTraits())
            traits.push_back(geneticTraitToJson(t));
        return json{{"traits", traits}, {"generation", g.getGeneration()}, {"lineageId", g.getLineageId()},
                    {"fitness", g.getFitness()}, {"rngState", g.getRngState()}};
    }

    inline Genetics::AdvancedGenome genomeFromJson(const json &j)
    {
        std::vector<Genetics::GeneticTrait> traits;
        for (const auto &tj : j.at("traits"))
            traits.push_back(geneticTraitFromJson(tj));
        // generateNewLineageId=false : voir le commentaire sur ce paramètre
        // dans AdvancedGenetics.hpp -- on restaure l'id exact juste en
        // dessous, pas la peine d'en tirer un nouveau.
        Genetics::AdvancedGenome genome(traits, j.at("generation").get<uint32_t>(), /*generateNewLineageId=*/false);
        genome.setFitness(j.value("fitness", 0.0));
        genome.setLineageId(j.at("lineageId").get<std::string>());
        // "" par défaut : rétrocompatibilité avec une sauvegarde locale
        // antérieure à ce champ -- le génome garde alors la graine non
        // déterministe de son constructeur plutôt que de planter.
        std::string rngState = j.value("rngState", "");
        if (!rngState.empty())
            genome.setRngState(rngState);
        return genome;
    }

    // === Evolution::Organism ===

    inline json organismToJson(const Evolution::Organism &o)
    {
        return json{
            {"id", o.getId()},
            {"species", o.getSpecies()},
            {"genome", genomeToJson(o.getGenome())},
            {"energy", o.getEnergy()},
            {"age", o.getAge()},
            {"lifespan", o.getLifespanFactor()},
            {"alive", o.isAlive()},
            {"x", o.getX()},
            {"y", o.getY()},
            {"vx", o.getVX()},
            {"vy", o.getVY()}};
    }

    inline Evolution::Organism organismFromJson(const json &j)
    {
        auto genome = std::make_unique<Genetics::AdvancedGenome>(genomeFromJson(j.at("genome")));
        Evolution::Organism org(std::move(genome), j.at("species").get<std::string>());
        org.setId(j.at("id").get<uint64_t>());
        org.setEnergy(j.at("energy").get<double>());
        org.setAge(j.at("age").get<double>());
        org.setPosition(j.at("x").get<double>(), j.at("y").get<double>());
        org.setVelocity(j.value("vx", 0.0), j.value("vy", 0.0));
        org.setAlive(j.at("alive").get<bool>());
        // L'âge limite se recalcule du trait LONGEVITY et de la part propre à l'individu ;
        // les parties d'avant ce réglage vivent exactement la durée de leur trait.
        org.setLifespanFactor(j.value("lifespan", 1.0));
        return org;
    }

    // === NEAT::NodeGene / ConnectionGene / NEATGenome ===

    inline json nodeGeneToJson(const NEAT::NodeGene &n)
    {
        return json{{"nodeId", n.nodeId}, {"type", static_cast<int>(n.type)}, {"activation", static_cast<int>(n.activation)}, {"bias", n.bias}, {"layer", n.layer}};
    }

    inline NEAT::NodeGene nodeGeneFromJson(const json &j)
    {
        NEAT::NodeGene n(j.at("nodeId").get<uint32_t>(), static_cast<NEAT::NodeType>(j.at("type").get<int>()),
                          static_cast<NEAT::ActivationType>(j.at("activation").get<int>()));
        n.bias = j.value("bias", 0.0);
        n.layer = j.value("layer", 0);
        return n;
    }

    inline json connectionGeneToJson(const NEAT::ConnectionGene &c)
    {
        return json{{"inNode", c.inNode}, {"outNode", c.outNode}, {"weight", c.weight}, {"enabled", c.enabled}, {"innovation", c.innovation}};
    }

    inline NEAT::ConnectionGene connectionGeneFromJson(const json &j)
    {
        NEAT::ConnectionGene c(j.at("inNode").get<uint32_t>(), j.at("outNode").get<uint32_t>(),
                                j.at("weight").get<double>(), j.at("innovation").get<uint32_t>());
        c.enabled = j.value("enabled", true);
        return c;
    }

    /// @brief Topologie NEAT complète, y compris son propre générateur
    /// aléatoire (état exact, pas juste une graine -- avancé à chaque
    /// mutation réelle du cerveau).
    inline json neatGenomeToJson(const NEAT::NEATGenome &g)
    {
        json nodes = json::array();
        for (const auto &n : g.getNodeGenes())
            nodes.push_back(nodeGeneToJson(n));
        json conns = json::array();
        for (const auto &c : g.getConnectionGenes())
            conns.push_back(connectionGeneToJson(c));
        return json{
            {"inputCount", g.getInputCount()},
            {"outputCount", g.getOutputCount()},
            {"fitness", g.getFitness()},
            {"speciesId", g.getSpeciesId()},
            {"nodeGenes", nodes},
            {"connectionGenes", conns},
            {"rngState", g.getRngState()}};
    }

    inline NEAT::NEATGenome neatGenomeFromJson(const json &j)
    {
        // La graine passée ici ne sert qu'à construire une topologie de
        // départ jetable (immédiatement écrasée juste en dessous, RNG
        // compris) -- son état lui-même n'a donc aucune importance.
        NEAT::NEATGenome genome(j.at("inputCount").get<uint32_t>(), j.at("outputCount").get<uint32_t>(), 1u);

        std::vector<NEAT::NodeGene> nodes;
        for (const auto &nj : j.at("nodeGenes"))
            nodes.push_back(nodeGeneFromJson(nj));
        genome.setNodeGenes(std::move(nodes));

        std::vector<NEAT::ConnectionGene> conns;
        for (const auto &cj : j.at("connectionGenes"))
            conns.push_back(connectionGeneFromJson(cj));
        genome.setConnectionGenes(std::move(conns));

        genome.setFitness(j.value("fitness", 0.0));
        genome.setSpeciesId(j.value("speciesId", 0u));
        genome.setRngState(j.at("rngState").get<std::string>());
        return genome;
    }

    // === Taxonomy::TaxonomicInfo ===

    inline json taxonomicInfoToJson(const Taxonomy::TaxonomicInfo &t)
    {
        return json{{"kingdom", t.kingdom}, {"phylum", t.phylum}, {"class", t.class_}, {"order", t.order},
                    {"family", t.family}, {"genus", t.genus}, {"species", t.species}, {"subspecies", t.subspecies},
                    {"commonName", t.commonName}, {"type", static_cast<int>(t.type)}, {"generation", t.generation}};
    }

    inline Taxonomy::TaxonomicInfo taxonomicInfoFromJson(const json &j)
    {
        Taxonomy::TaxonomicInfo t;
        t.kingdom = j.value("kingdom", std::string{});
        t.phylum = j.value("phylum", std::string{});
        t.class_ = j.value("class", std::string{});
        t.order = j.value("order", std::string{});
        t.family = j.value("family", std::string{});
        t.genus = j.value("genus", std::string{});
        t.species = j.value("species", std::string{});
        t.subspecies = j.value("subspecies", std::string{});
        t.commonName = j.value("commonName", std::string{});
        t.type = static_cast<Taxonomy::BiologicalType>(j.at("type").get<int>());
        t.generation = j.value("generation", 0u);
        return t;
    }

    // === LineageBrain / SpeciationEvent ===

    inline json lineageBrainToJson(const LineageBrain &lb)
    {
        return json{{"brain", neatGenomeToJson(lb.brain)}, {"stableBrain", neatGenomeToJson(lb.stableBrain)}, {"fitnessAtCheckpoint", lb.fitnessAtCheckpoint}, {"hasCheckpoint", lb.hasCheckpoint}};
    }

    inline LineageBrain lineageBrainFromJson(const json &j)
    {
        LineageBrain lb(neatGenomeFromJson(j.at("brain")));
        lb.stableBrain = neatGenomeFromJson(j.at("stableBrain"));
        lb.fitnessAtCheckpoint = j.value("fitnessAtCheckpoint", 0.0);
        lb.hasCheckpoint = j.value("hasCheckpoint", false);
        return lb;
    }

    // Nommé différemment de DaemonProtocol.hpp::speciationEventToJson (même
    // fonction en substance) pour éviter une ambiguïté de surcharge : les
    // deux sont trouvables par ADL sur un Simulation::SpeciationEvent depuis
    // n'importe quel appelant qui inclut les deux headers (DaemonProtocol.hpp
    // inclut celui-ci pour save/load).
    inline json serializeSpeciationEvent(const SpeciationEvent &e)
    {
        return json{{"parentSpecies", e.parentSpecies}, {"newSpecies", e.newSpecies}, {"generation", e.generation}, {"geneticDistanceAtSplit", e.geneticDistanceAtSplit}};
    }

    // Même raison que ci-dessus (ADL) : nommé différemment de
    // DaemonProtocol.hpp::convergenceSignalToJson.
    inline json serializeConvergenceSignal(const ConvergenceSignal &s)
    {
        return json{{"speciesA", s.speciesA}, {"speciesB", s.speciesB}, {"generation", s.generation},
                    {"traitDistance", s.traitDistance}, {"geneticDistance", s.geneticDistance},
                    {"traitDistanceDelta", s.traitDistanceDelta}, {"geneticDistanceDelta", s.geneticDistanceDelta}};
    }

    inline ConvergenceSignal convergenceSignalFromJson(const json &j)
    {
        ConvergenceSignal s;
        s.speciesA = j.at("speciesA").get<std::string>();
        s.speciesB = j.at("speciesB").get<std::string>();
        s.generation = j.at("generation").get<uint32_t>();
        s.traitDistance = j.at("traitDistance").get<double>();
        s.geneticDistance = j.at("geneticDistance").get<double>();
        s.traitDistanceDelta = j.at("traitDistanceDelta").get<double>();
        s.geneticDistanceDelta = j.at("geneticDistanceDelta").get<double>();
        return s;
    }

    inline SpeciationEvent speciationEventFromJson(const json &j)
    {
        SpeciationEvent e;
        e.parentSpecies = j.at("parentSpecies").get<std::string>();
        e.newSpecies = j.at("newSpecies").get<std::string>();
        e.generation = j.at("generation").get<uint32_t>();
        e.geneticDistanceAtSplit = j.at("geneticDistanceAtSplit").get<double>();
        return e;
    }

    // === UnifiedWorldSimulator (point d'entrée) ===

    inline json UnifiedWorldSimulator::toJson() const
    {
        json j;
        j["seed"] = seed_;
        j["generation"] = generation_;

        // Seuls les champs scalaires de premier niveau de
        // WorldSimulationParameters sont sérialisés -- mutation_/crossover_/
        // neat_ restent aux valeurs par défaut à la reprise. Vérifié avant
        // d'écrire ce module : SimulationRegistry::create() (DaemonProtocol.hpp)
        // construit toujours `WorldSimulationParameters params{};` sans jamais
        // les personnaliser aujourd'hui -- si ça change un jour, ce module
        // devra être étendu en conséquence.
        j["params"] = {
            {"gridWidth", params_.gridWidth},
            {"gridHeight", params_.gridHeight},
            {"cellSize", params_.cellSize},
            {"speciationDistanceThreshold", params_.speciationDistanceThreshold},
            {"speciationIsolationGenerations", params_.speciationIsolationGenerations},
            {"maxAttemptsPerConstraintRetry", params_.maxAttemptsPerConstraintRetry},
            {"brainEvolutionInterval", params_.brainEvolutionInterval},
            {"foragingRate", params_.foragingRate},
            {"convergenceCheckInterval", params_.convergenceCheckInterval},
            {"carryingCapacityPerResource", params_.carryingCapacityPerResource},
            {"speciationDivergenceMargin", params_.speciationDivergenceMargin},
            {"movementScale", params_.movementScale},
            {"movementNoise", params_.movementNoise},
            {"movementCost", params_.movementCost},
            {"reflectAtBorders", params_.reflectAtBorders},
            {"climateCostRate", params_.climateCostRate},
            {"thermalCostRate", params_.thermalCostRate},
            {"plantHalfSaturation", params_.plantHalfSaturation},
            {"carrionHalfSaturation", params_.carrionHalfSaturation},
            {"dietSpecialization", params_.dietSpecialization},
            {"litterScale", params_.litterScale},
            {"yearTicks", params_.yearTicks},
            {"latitudeRange", params_.latitudeRange},
            {"seasonAmplitude", params_.seasonAmplitude},
            {"climateEpochAmplitude", params_.climateEpochAmplitude},
            {"climateEpochTicks", params_.climateEpochTicks},
            {"stormCount", params_.stormCount},
            {"stormRadius", params_.stormRadius},
            {"lightningChance", params_.lightningChance},
            {"fireMoistureLimit", params_.fireMoistureLimit},
            {"fireDamage", params_.fireDamage},
            {"fireSpreadChance", params_.fireSpreadChance},
            {"huntRate", params_.huntRate},
            {"huntSatiety", params_.huntSatiety},
            {"preyDietGap", params_.preyDietGap},
            {"preyDietMax", params_.preyDietMax},
            {"maturityShare", params_.maturityShare},
            {"newbornSize", params_.newbornSize},
            {"newbornForage", params_.newbornForage},
            {"assortativeMatingGap", params_.assortativeMatingGap},
            {"nicheSplitGap", params_.nicheSplitGap},
            {"nicheSplitDuration", params_.nicheSplitDuration},
            {"plantCapacityPerResource", params_.plantCapacityPerResource},
            {"plantGrowthRate", params_.plantGrowthRate},
            {"carrionDecayRate", params_.carrionDecayRate},
            {"sizeCostRate", params_.sizeCostRate},
            {"speciationMinCellPopulation", params_.speciationMinCellPopulation},
            {"speciationMinPopulation", params_.speciationMinPopulation},
            {"planetFrequency", params_.planetFrequency}};

        json population = json::array();
        for (const auto &org : population_)
            population.push_back(organismToJson(org));
        j["population"] = population;

        json bioType = json::object();
        for (const auto &[name, type] : biologicalTypeOf_)
            bioType[name] = static_cast<int>(type);
        j["biologicalTypeOf"] = bioType;

        json divergent = json::object();
        for (const auto &[name, streak] : divergentStreak_)
            divergent[name] = streak;
        j["divergentStreak"] = divergent;

        json brains = json::object();
        for (const auto &[name, brain] : brains_)
            brains[name] = lineageBrainToJson(brain);
        j["brains"] = brains;

        json events = json::array();
        for (const auto &e : speciationEvents_)
            events.push_back(serializeSpeciationEvent(e));
        j["speciationEvents"] = events;

        json extinctions = json::array();
        for (const auto &e : extinctionEvents_)
            extinctions.push_back({{"species", e.species}, {"generation", e.generation}, {"lastPopulation", e.lastPopulation}});
        j["extinctionEvents"] = extinctions;

        json lastCounts = json::object();
        for (const auto &[name, count] : lastCounts_)
            lastCounts[name] = count;
        j["lastCounts"] = lastCounts;

        json history = json::array();
        for (const auto &h : history_)
            history.push_back({{"generation", h.generation},
                               {"population", h.population},
                               {"speciesCount", h.speciesCount},
                               {"totalEnergy", h.totalEnergy},
                               {"meanDiversity", h.meanDiversity},
                               {"bySpecies", h.bySpecies}});
        j["history"] = history;
        j["historyInterval"] = historyInterval_;
        j["plants"] = plants_;
        j["carrion"] = carrion_;
        j["rain"] = rain_;
        j["moisture"] = moisture_;
        j["fire"] = fire_;
        j["scorch"] = scorch_;
        j["ignitions"] = ignitions_;
        j["climateOffset"] = climateOffset_;
        j["climateTarget"] = climateTarget_;
        json storms = json::array();
        for (const auto &storm : storms_)
            storms.push_back({{"x", storm.x}, {"y", storm.y}, {"vx", storm.vx}, {"vy", storm.vy}, {"life", storm.life}});
        j["storms"] = storms;
        json nicheStreak = json::object();
        for (const auto &[name, streak] : nicheStreak_)
            nicheStreak[name] = streak;
        j["nicheStreak"] = nicheStreak;
        json tallies = json::object();
        for (const auto &[name, t] : tallies_)
            tallies[name] = {t.births, t.starved, t.oldAge, t.eaten, t.burned, t.disaster};
        j["tallies"] = tallies;
        json interventions = json::array();
        for (const auto &i : interventions_)
            interventions.push_back({{"generation", i.generation}, {"kind", i.kind}, {"gridX", i.gridX}, {"gridY", i.gridY}, {"value", i.value}, {"outcome", i.outcome}});
        j["interventions"] = interventions;
        json moments = json::array();
        for (const auto &m : moments_)
            moments.push_back({{"generation", m.generation},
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
                               {"importance", m.importance}});
        j["moments"] = moments;
        json peaks = json::object();
        for (const auto &[name, p] : peaks_)
            peaks[name] = {p.count, p.generation, p.tally.births, p.tally.starved, p.tally.oldAge, p.tally.eaten, p.tally.burned, p.tally.disaster, p.collapsedFrom};
        j["peaks"] = peaks;

        // Chantier F/G1 : pression écologique réelle mesurée à la DERNIÈRE
        // génération avant la sauvegarde -- lue par buildBrainInputs() au
        // step suivant (entrée "recentPredationPressure"). Sans elle, une
        // reprise changerait silencieusement une entrée réelle du cerveau
        // de chaque lignée (repartirait à "aucune pression" au lieu de
        // l'état réel juste avant la coupure), avec un effet en cascade sur
        // le mouvement -- trouvé en vérifiant empiriquement qu'une reprise
        // reste bit-identique à une simulation jamais interrompue.
        json pressure = json::object();
        for (const auto &[name, summary] : ecologicalPressure_)
            pressure[name] = {{"isPreyOfSomeone", summary.isPreyOfSomeone}, {"isInCompetition", summary.isInCompetition}};
        j["ecologicalPressure"] = pressure;

        // Chantier G2 : dernier échantillon connu par paire de lignées
        // (nécessaire pour détecter une tendance à la PROCHAINE vérification
        // après reprise -- sans lui, un signal de convergence légitime juste
        // après reprise serait manqué faute de point de comparaison) et
        // l'historique des signaux déjà détectés (comme speciationEvents_,
        // un fait mesuré une fois reste un fait).
        json lastSamples = json::object();
        for (const auto &[pairKey, sample] : lastConvergenceSample_)
            lastSamples[pairKey] = {{"generation", sample.generation}, {"traitDistance", sample.traitDistance}, {"geneticDistance", sample.geneticDistance}};
        j["lastConvergenceSample"] = lastSamples;

        json convergence = json::array();
        for (const auto &s : convergenceSignals_)
            convergence.push_back(serializeConvergenceSignal(s));
        j["convergenceSignals"] = convergence;

        // taxonomy_/constraints_ sont reconstruites à partir de (params,
        // seed) comme grid_/environments_, mais -- à la différence de
        // celles-ci -- leur générateur aléatoire interne AVANCE au fil de la
        // simulation (un nom d'espèce généré, une contrainte validée) :
        // reconstruire avec la bonne graine de départ ne suffit pas à
        // reprendre à mi-parcours, il faut restaurer où le flux en était
        // rendu. Trouvé en vérifiant empiriquement qu'une reprise restait
        // bit-identique à une simulation jamais interrompue -- elle ne
        // l'était toujours pas pour le NOM d'une espèce née par spéciation
        // après reprise, même une fois ecologicalPressure_ corrigé.
        j["taxonomyRngState"] = taxonomy_.getRngState();
        json taxSpecies = json::object();
        for (const auto &[name, info] : taxonomy_.getAllSpecies())
            taxSpecies[name] = taxonomicInfoToJson(info);
        j["taxonomySpecies"] = taxSpecies;
        json taxByType = json::object();
        for (const auto &[type, names] : taxonomy_.getTypeSpecies())
            taxByType[std::to_string(static_cast<int>(type))] = names;
        j["taxonomyTypeSpecies"] = taxByType;
        json genusCounters = json::object();
        for (const auto &[genus, count] : taxonomy_.getGenusCounters())
            genusCounters[genus] = count;
        j["taxonomyGenusCounters"] = genusCounters;
        json speciesCounters = json::object();
        for (const auto &[species, count] : taxonomy_.getSpeciesCounters())
            speciesCounters[species] = count;
        j["taxonomySpeciesCounters"] = speciesCounters;
        j["constraintsRngState"] = constraints_.getRngState();

        j["lifeEvents"] = {{"births", lifeEvents_.births},
                           {"starvationDeaths", lifeEvents_.starvationDeaths},
                           {"oldAgeDeaths", lifeEvents_.oldAgeDeaths},
                           {"predationTransfers", lifeEvents_.predationTransfers},
                           {"predationKills", lifeEvents_.predationKills},
                           {"youngDeaths", lifeEvents_.youngDeaths},
                           {"eligibleWithoutPartner", lifeEvents_.eligibleWithoutPartner}};

        std::ostringstream rngOss;
        rngOss << rng_;
        j["rngState"] = rngOss.str();

        // Compteurs globaux (partagés par tout le process) : sauvegardés
        // pour que la reprise sache jusqu'où les avancer sans reculer --
        // voir Organism::advanceNextIdTo()/InnovationCounter::advanceTo().
        j["nextOrganismId"] = Evolution::Organism::getNextId();
        j["nextInnovation"] = NEAT::InnovationCounter::getNext();

        return j;
    }

    inline std::unique_ptr<UnifiedWorldSimulator> UnifiedWorldSimulator::fromJson(const json &j)
    {
        WorldSimulationParameters params{};
        if (j.contains("params"))
        {
            const auto &pj = j.at("params");
            params.gridWidth = pj.value("gridWidth", params.gridWidth);
            params.gridHeight = pj.value("gridHeight", params.gridHeight);
            params.cellSize = pj.value("cellSize", params.cellSize);
            params.speciationDistanceThreshold = pj.value("speciationDistanceThreshold", params.speciationDistanceThreshold);
            params.speciationIsolationGenerations = pj.value("speciationIsolationGenerations", params.speciationIsolationGenerations);
            params.maxAttemptsPerConstraintRetry = pj.value("maxAttemptsPerConstraintRetry", params.maxAttemptsPerConstraintRetry);
            params.brainEvolutionInterval = pj.value("brainEvolutionInterval", params.brainEvolutionInterval);
            params.foragingRate = pj.value("foragingRate", params.foragingRate);
            params.convergenceCheckInterval = pj.value("convergenceCheckInterval", params.convergenceCheckInterval);
            params.carryingCapacityPerResource = pj.value("carryingCapacityPerResource", params.carryingCapacityPerResource);
            params.speciationDivergenceMargin = pj.value("speciationDivergenceMargin", params.speciationDivergenceMargin);
            params.movementScale = pj.value("movementScale", params.movementScale);
            params.movementNoise = pj.value("movementNoise", params.movementNoise);
            params.movementCost = pj.value("movementCost", params.movementCost);
            params.reflectAtBorders = pj.value("reflectAtBorders", params.reflectAtBorders);
            params.climateCostRate = pj.value("climateCostRate", params.climateCostRate);
            params.thermalCostRate = pj.value("thermalCostRate", params.thermalCostRate);
            params.plantHalfSaturation = pj.value("plantHalfSaturation", params.plantHalfSaturation);
            params.carrionHalfSaturation = pj.value("carrionHalfSaturation", params.carrionHalfSaturation);
            params.dietSpecialization = pj.value("dietSpecialization", params.dietSpecialization);
            params.litterScale = pj.value("litterScale", params.litterScale);
            params.yearTicks = pj.value("yearTicks", params.yearTicks);
            params.latitudeRange = pj.value("latitudeRange", params.latitudeRange);
            params.seasonAmplitude = pj.value("seasonAmplitude", params.seasonAmplitude);
            params.climateEpochAmplitude = pj.value("climateEpochAmplitude", params.climateEpochAmplitude);
            params.climateEpochTicks = pj.value("climateEpochTicks", params.climateEpochTicks);
            params.stormCount = pj.value("stormCount", params.stormCount);
            params.stormRadius = pj.value("stormRadius", params.stormRadius);
            params.lightningChance = pj.value("lightningChance", params.lightningChance);
            params.fireMoistureLimit = pj.value("fireMoistureLimit", params.fireMoistureLimit);
            params.fireDamage = pj.value("fireDamage", params.fireDamage);
            params.fireSpreadChance = pj.value("fireSpreadChance", params.fireSpreadChance);
            params.huntRate = pj.value("huntRate", params.huntRate);
            params.huntSatiety = pj.value("huntSatiety", params.huntSatiety);
            params.preyDietGap = pj.value("preyDietGap", params.preyDietGap);
            params.preyDietMax = pj.value("preyDietMax", params.preyDietMax);
            params.maturityShare = pj.value("maturityShare", params.maturityShare);
            params.newbornSize = pj.value("newbornSize", params.newbornSize);
            params.newbornForage = pj.value("newbornForage", params.newbornForage);
            params.assortativeMatingGap = pj.value("assortativeMatingGap", params.assortativeMatingGap);
            params.nicheSplitGap = pj.value("nicheSplitGap", params.nicheSplitGap);
            params.nicheSplitDuration = pj.value("nicheSplitDuration", params.nicheSplitDuration);
            params.plantCapacityPerResource = pj.value("plantCapacityPerResource", params.plantCapacityPerResource);
            params.plantGrowthRate = pj.value("plantGrowthRate", params.plantGrowthRate);
            params.carrionDecayRate = pj.value("carrionDecayRate", params.carrionDecayRate);
            params.sizeCostRate = pj.value("sizeCostRate", params.sizeCostRate);
            params.speciationMinCellPopulation = pj.value("speciationMinCellPopulation", params.speciationMinCellPopulation);
            params.speciationMinPopulation = pj.value("speciationMinPopulation", params.speciationMinPopulation);
            params.planetFrequency = pj.value("planetFrequency", params.planetFrequency);
        }

        uint32_t seed = j.at("seed").get<uint32_t>();
        // Reconstruit grid_/environments_/constraints_ à l'identique --
        // déterministes à partir de (params, seed), jamais sérialisés
        // eux-mêmes (voir l'en-tête de ce fichier). interactions_ et
        // taxonomy_ restent à leur état par défaut post-construction,
        // délibérément (voir l'en-tête de ce fichier).
        auto sim = std::make_unique<UnifiedWorldSimulator>(params, seed);

        sim->generation_ = j.at("generation").get<uint32_t>();

        sim->population_.clear();
        sim->population_.reserve(j.at("population").size());
        for (const auto &oj : j.at("population"))
            sim->population_.push_back(organismFromJson(oj));

        sim->biologicalTypeOf_.clear();
        for (const auto &[name, val] : j.at("biologicalTypeOf").items())
            sim->biologicalTypeOf_[name] = static_cast<Taxonomy::BiologicalType>(val.get<int>());

        sim->divergentStreak_.clear();
        for (const auto &[name, val] : j.at("divergentStreak").items())
            sim->divergentStreak_[name] = val.get<uint32_t>();

        sim->brains_.clear();
        for (const auto &[name, val] : j.at("brains").items())
            sim->brains_.emplace(name, lineageBrainFromJson(val));

        // Absents des sauvegardes plus anciennes.
        sim->extinctionEvents_.clear();
        // Copies nommées : items() sur un temporaire laisserait une référence pendante.
        const json savedExtinctions = j.value("extinctionEvents", json::array());
        const json savedCounts = j.value("lastCounts", json::object());
        const json savedHistory = j.value("history", json::array());
        for (const auto &e : savedExtinctions)
            sim->extinctionEvents_.push_back({e.at("species").get<std::string>(), e.at("generation").get<uint32_t>(), e.at("lastPopulation").get<uint32_t>()});
        sim->lastCounts_.clear();
        for (const auto &[name, count] : savedCounts.items())
            sim->lastCounts_[name] = count.get<uint32_t>();
        sim->history_.clear();
        for (const auto &h : savedHistory)
        {
            HistorySample sample;
            sample.generation = h.at("generation").get<uint32_t>();
            sample.population = h.at("population").get<uint32_t>();
            sample.speciesCount = h.at("speciesCount").get<uint32_t>();
            sample.totalEnergy = h.at("totalEnergy").get<double>();
            sample.meanDiversity = h.at("meanDiversity").get<double>();
            sample.bySpecies = h.at("bySpecies").get<std::map<std::string, uint32_t>>();
            sim->history_.push_back(std::move(sample));
        }
        sim->historyInterval_ = j.value("historyInterval", sim->historyInterval_);
        sim->plants_ = j.value("plants", std::vector<double>{});
        sim->carrion_ = j.value("carrion", std::vector<double>{});
        sim->rain_ = j.value("rain", std::vector<double>{});
        sim->moisture_ = j.value("moisture", std::vector<double>{});
        sim->fire_ = j.value("fire", std::vector<double>{});
        sim->scorch_ = j.value("scorch", std::vector<double>{});
        sim->ignitions_ = j.value("ignitions", uint64_t{0});
        sim->climateOffset_ = j.value("climateOffset", 0.0);
        sim->climateTarget_ = j.value("climateTarget", 0.0);
        const json savedStorms = j.value("storms", json::array());
        for (const auto &saved : savedStorms)
        {
            Storm storm;
            storm.x = saved.at("x").get<double>();
            storm.y = saved.at("y").get<double>();
            storm.vx = saved.at("vx").get<double>();
            storm.vy = saved.at("vy").get<double>();
            storm.life = saved.at("life").get<int>();
            sim->storms_.push_back(storm);
        }
        const json savedNicheStreak = j.value("nicheStreak", json::object());
        for (const auto &[name, streak] : savedNicheStreak.items())
            sim->nicheStreak_[name] = streak.get<uint32_t>();
        const json savedTallies = j.value("tallies", json::object());
        for (const auto &[name, t] : savedTallies.items())
        {
            if (!t.is_array() || t.size() < 5)
                continue;
            // Les sauvegardes d'avant les catastrophes n'ont que 5 compteurs.
            sim->tallies_[name] = {t[0].get<uint64_t>(), t[1].get<uint64_t>(), t[2].get<uint64_t>(), t[3].get<uint64_t>(), t[4].get<uint64_t>(), t.size() > 5 ? t[5].get<uint64_t>() : 0};
        }
        for (const auto &i : j.value("interventions", json::array()))
            sim->interventions_.push_back({i.value("generation", 0u), i.value("kind", std::string()), i.value("gridX", -1), i.value("gridY", -1), i.value("value", 0.0), i.value("outcome", std::string())});
        // Absents des sauvegardes d'avant les moments : le registre repart de la reprise.
        const json savedMoments = j.value("moments", json::array());
        for (const auto &m : savedMoments)
        {
            Moment moment;
            moment.generation = m.value("generation", 0u);
            moment.kind = m.value("kind", std::string());
            moment.species = m.value("species", std::string());
            moment.relatedSpecies = m.value("relatedSpecies", std::string());
            moment.biologicalType = m.value("biologicalType", -1);
            moment.gridX = m.value("gridX", -1);
            moment.gridY = m.value("gridY", -1);
            moment.individualId = m.value("individualId", uint64_t{0});
            moment.before = m.value("before", 0u);
            moment.after = m.value("after", 0u);
            moment.cause = m.value("cause", std::string());
            moment.importance = m.value("importance", 0.0);
            sim->moments_.push_back(std::move(moment));
        }
        const json savedPeaks = j.value("peaks", json::object());
        for (const auto &[name, p] : savedPeaks.items())
        {
            if (!p.is_array() || p.size() < 9)
                continue;
            sim->peaks_[name] = {p[0].get<uint32_t>(), p[1].get<uint32_t>(),
                                 {p[2].get<uint64_t>(), p[3].get<uint64_t>(), p[4].get<uint64_t>(), p[5].get<uint64_t>(), p[6].get<uint64_t>(), p[7].get<uint64_t>()},
                                 p[8].get<uint32_t>()};
        }

        sim->speciationEvents_.clear();
        for (const auto &ej : j.at("speciationEvents"))
            sim->speciationEvents_.push_back(speciationEventFromJson(ej));

        // "" / tableaux vides par défaut : rétrocompatibilité avec une
        // sauvegarde locale antérieure à ces trois champs.
        sim->ecologicalPressure_.clear();
        if (j.contains("ecologicalPressure"))
        {
            for (const auto &[name, val] : j.at("ecologicalPressure").items())
            {
                EcologicalPressureSummary summary;
                summary.isPreyOfSomeone = val.value("isPreyOfSomeone", false);
                summary.isInCompetition = val.value("isInCompetition", false);
                sim->ecologicalPressure_[name] = summary;
            }
        }

        sim->lastConvergenceSample_.clear();
        if (j.contains("lastConvergenceSample"))
        {
            for (const auto &[pairKey, val] : j.at("lastConvergenceSample").items())
            {
                Ecology::ConvergenceSample sample;
                sample.generation = val.at("generation").get<uint32_t>();
                sample.traitDistance = val.at("traitDistance").get<double>();
                sample.geneticDistance = val.at("geneticDistance").get<double>();
                sim->lastConvergenceSample_[pairKey] = sample;
            }
        }

        sim->convergenceSignals_.clear();
        if (j.contains("convergenceSignals"))
        {
            for (const auto &sj : j.at("convergenceSignals"))
                sim->convergenceSignals_.push_back(convergenceSignalFromJson(sj));
        }

        // "" par défaut : rétrocompatibilité avec une sauvegarde locale
        // antérieure à ces champs (taxonomy_/constraints_ gardent alors
        // l'état fraîchement construit, pas idéal mais ne plante pas).
        if (j.contains("taxonomyRngState") && !j.at("taxonomyRngState").get<std::string>().empty())
            sim->taxonomy_.setRngState(j.at("taxonomyRngState").get<std::string>());
        if (j.contains("taxonomySpecies"))
        {
            std::unordered_map<std::string, Taxonomy::TaxonomicInfo> species;
            for (const auto &[name, val] : j.at("taxonomySpecies").items())
                species[name] = taxonomicInfoFromJson(val);
            std::unordered_map<Taxonomy::BiologicalType, std::vector<std::string>> byType;
            if (j.contains("taxonomyTypeSpecies"))
                for (const auto &[typeStr, names] : j.at("taxonomyTypeSpecies").items())
                    byType[static_cast<Taxonomy::BiologicalType>(std::stoi(typeStr))] = names.get<std::vector<std::string>>();
            sim->taxonomy_.restoreRegistry(std::move(species), std::move(byType));
        }
        if (j.contains("taxonomyGenusCounters"))
        {
            std::unordered_map<std::string, uint32_t> counters;
            for (const auto &[genus, count] : j.at("taxonomyGenusCounters").items())
                counters[genus] = count.get<uint32_t>();
            sim->taxonomy_.setGenusCounters(std::move(counters));
        }
        if (j.contains("taxonomySpeciesCounters"))
        {
            std::unordered_map<std::string, uint32_t> counters;
            for (const auto &[species, count] : j.at("taxonomySpeciesCounters").items())
                counters[species] = count.get<uint32_t>();
            sim->taxonomy_.setSpeciesCounters(std::move(counters));
        }
        if (j.contains("constraintsRngState") && !j.at("constraintsRngState").get<std::string>().empty())
            sim->constraints_.setRngState(j.at("constraintsRngState").get<std::string>());

        // Rétrocompatibilité : une sauvegarde locale antérieure à ces
        // compteurs repart simplement de zéro.
        sim->lifeEvents_ = {};
        if (j.contains("lifeEvents"))
        {
            const auto &le = j.at("lifeEvents");
            sim->lifeEvents_.births = le.value("births", uint64_t{0});
            sim->lifeEvents_.starvationDeaths = le.value("starvationDeaths", uint64_t{0});
            sim->lifeEvents_.oldAgeDeaths = le.value("oldAgeDeaths", uint64_t{0});
            sim->lifeEvents_.predationTransfers = le.value("predationTransfers", uint64_t{0});
            sim->lifeEvents_.predationKills = le.value("predationKills", uint64_t{0});
            sim->lifeEvents_.youngDeaths = le.value("youngDeaths", uint64_t{0});
            sim->lifeEvents_.eligibleWithoutPartner = le.value("eligibleWithoutPartner", uint64_t{0});
        }

        std::istringstream rngIss(j.at("rngState").get<std::string>());
        rngIss >> sim->rng_;

        Evolution::Organism::advanceNextIdTo(j.value("nextOrganismId", Evolution::Organism::getNextId()));
        NEAT::InnovationCounter::advanceTo(j.value("nextInnovation", NEAT::InnovationCounter::getNext()));

        return sim;
    }
}
