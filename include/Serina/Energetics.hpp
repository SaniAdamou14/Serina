#pragma once

// Les règles d'énergie, de chasse et de reproduction, partagées par le moteur individuel
// (WorldSimulation.hpp) et par la métapopulation de la planète (Metapopulation.hpp). Les deux
// échelles doivent raconter la même histoire : une règle écrite deux fois finirait par diverger.
//
// Fonctions pures. L'ordre des opérations fait partie du résultat au bit près : ne pas réarranger
// sans vérifier test_determinism.

#include "DeterministicRandom.hpp"

#include <algorithm>

namespace Serina::Energetics
{
    /// Énergie que contient un corps par unité de taille.
    inline constexpr double BODY_ENERGY_PER_SIZE = 30.0;
    /// Un adulte se reproduit au-dessus de ce seuil d'énergie et de cet âge.
    inline constexpr double BREEDING_ENERGY = 50.0;
    inline constexpr double BREEDING_AGE = 10.0;
    /// Longévité 1.0 : ce nombre de ticks.
    inline constexpr double TICKS_PER_LONGEVITY = 1000.0;
    /// Chacun vit un peu plus ou un peu moins que ce que dit sa longévité. Sans cet écart, une
    /// génération entière meurt au même moment : après un surpâturage, l'espèce disparaît d'un coup.
    inline constexpr double LIFESPAN_SPREAD = 0.3;

    /// Pour compter les morts : on est jeune avant cet âge, quels que soient les réglages.
    inline constexpr double YOUNG_AGE = 100.0;

    /// @brief Âge adulte : une part de la vie prévue par la longévité, au moins BREEDING_AGE.
    inline double maturityAge(double share, double longevity)
    {
        return std::max(BREEDING_AGE, share * longevity * TICKS_PER_LONGEVITY);
    }

    /// @brief Part de la taille adulte atteinte à cet âge : `newborn` à la naissance, 1 à maturité.
    /// Un petit attaque moins fort, fuit moins vite, coûte moins cher et fait un moindre repas.
    inline double growth(double newborn, double age, double maturity)
    {
        return newborn + (1.0 - newborn) * std::min(1.0, age / maturity);
    }

    /// @brief Métabolisme de base par tick (efficacité réelle).
    inline double metabolism(double efficiency) { return (1.0 - efficiency) * 0.1; }

    /// @brief Coût d'un corps mal adapté au climat : résistance normalisée contre stress de la case.
    inline double climateCost(double rate, double resistance, double stress)
    {
        const double mismatch = resistance - stress;
        return rate * mismatch * mismatch;
    }

    /// @brief Coût d'une isolation trop forte ou trop faible.
    inline double thermalCost(double rate, double insulation, double ideal)
    {
        const double gap = insulation - ideal;
        return rate * gap * gap;
    }

    /// @brief Rendement d'un régime pour la part donnée : le généraliste paie son manque de spécialisation.
    inline double dietEfficiency(double specialization, double share)
    {
        return (1.0 - specialization) * share + specialization * share * share;
    }

    /// @brief Attaque d'un prédateur, à partir de traits normalisés.
    inline double attack(double aggression, double size, double vision)
    {
        return 0.45 * aggression + 0.30 * size + 0.25 * vision;
    }

    /// @brief Fuir ou être blindé sont deux stratégies : la meilleure compte.
    inline double defense(double speed, double resistance) { return std::max(speed, resistance); }

    /// @brief Chances de tuer la proie une fois rencontrée.
    inline double huntSuccess(double attackScore, double defenseScore, double evasion)
    {
        return std::clamp(0.5 + attackScore - defenseScore, 0.05, 0.95) * (1.0 - evasion);
    }

    /// @brief Ce que le prédateur tire d'une proie : ses réserves et sa chair, à moitié.
    inline double huntGain(double preyEnergy, double preySize)
    {
        const double body = BODY_ENERGY_PER_SIZE * preySize;
        return (preyEnergy + body) * 0.5;
    }

    /// @brief Énergie de départ d'un petit : une portée partage un peu plus qu'un seul petit.
    /// Les portées moyennes de la métapopulation ne sont pas entières.
    inline double childEnergy(double litter) { return 40.0 * 1.5 / (litter + 0.5); }

    /// @brief Énergie dépensée par chaque parent pour une portée.
    inline double parentCost(double born) { return 30.0 + 6.0 * (born - 1.0); }

    /// @brief Pousse des plantes selon le modèle de Miami (Lieth, 1975) : la production est
    /// limitée par le plus rare de la chaleur et de la pluie. Vaut 1 à 20 °C sous 1000 mm/an.
    /// `wetness` : humidité du sol, 0,5 en année normale ; `water` : la pluie ne limite pas.
    inline double plantGrowth(double temperature, double precipitation, double wetness, bool water)
    {
        const double fromHeat = 1.0 / (1.0 + Det::exp(1.315 - 0.119 * temperature));
        double fromRain = 1.0;
        if (!water)
            fromRain = 1.0 - Det::exp(-0.000664 * precipitation * (0.5 + wetness));
        constexpr double REFERENCE = 0.485; // 1 - exp(-0.664) : la pluie limite à 20 °C sous 1000 mm
        // Il ne pousse plus rien dans une terre gelée.
        const double thaw = std::clamp((temperature + 5.0) / 10.0, 0.0, 1.0);
        return std::min(fromHeat, fromRain) / REFERENCE * thaw;
    }

} // namespace Serina::Energetics
