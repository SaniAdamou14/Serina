#pragma once

#include "DeterministicRandom.hpp"
#include "SerinaEcosystem.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <queue>
#include <random>
#include <unordered_map>
#include <utility>
#include <vector>

/// @file Planet.hpp
/// La planète entière, découpée en tuiles comme dans RimWorld : des hexagones et douze
/// pentagones qui pavent la sphère. Voir docs/PLANET_DESIGN.md et docs/DEEP_TIME.md.
///
/// Le relief naît de plaques qui tournent : montagnes, fosses et arcs d'îles là où elles se
/// rencontrent, rifts et dorsales là où elles s'écartent. Les vents portent l'humidité de la mer
/// vers les terres, les montagnes l'arrêtent, et l'eau redescend en rivières et en lacs.
///
/// Tout est entier ou IEEE (sqrt, Det::exp) : pas de trigonométrie ni de pow, dont le résultat
/// change d'un compilateur à l'autre. La latitude est portée par la coordonnée verticale (son
/// sinus), pas par un angle.

namespace Serina::Planet
{
    using Vec3 = std::array<double, 3>;

    /// Rang de grille le plus fin accepté : 2 621 442 tuiles.
    inline constexpr int MAX_FREQUENCY = 512;
    /// Au-delà, le climat est calculé à ce rang puis interpolé : le même pour toutes les tailles.
    inline constexpr int CLIMATE_FREQUENCY = 64;
    /// Angle entre deux sommets voisins de l'icosaèdre : l'écart entre tuiles vaut cet angle / rang.
    inline constexpr double ICOSAHEDRON_EDGE = 1.107;
    /// Débit à partir duquel un cours d'eau est une rivière (voir Tile::flow).
    inline constexpr double RIVER_FLOW = 2000.0;
    /// Profondeur à partir de laquelle un creux rempli devient un lac, en km.
    inline constexpr double LAKE_DEPTH_KM = 0.08;

    struct Settings
    {
        /// Rang de la grille géodésique : 10 × rang² + 2 tuiles (2562 au rang 16).
        int frequency = 16;
        /// Part des tuiles émergées.
        double landFraction = 0.35;
        /// Température moyenne au niveau de la mer à l'équateur et aux pôles, en °C.
        double equatorTemperature = 27.0;
        double poleTemperature = -12.0;
        /// Refroidissement avec l'altitude, en °C par kilomètre.
        double lapseRate = 6.5;
        /// Altitude des plus hauts sommets, en kilomètres.
        double maxElevationKm = 5.0;
        /// Nombre de plaques tectoniques.
        int plates = 12;
    };

    /// @brief Une plaque tectonique : son point de départ, et sa rotation en radians par million
    /// d'années autour de l'axe `spin`. La croûte est définie dans le repère de sa plaque : le temps
    /// profond relira les mêmes fonctions à des points tournés en arrière.
    struct Plate
    {
        Vec3 center{};
        Vec3 spin{};
    };

    /// @brief Rencontre de deux plaques sur une tuile : elles se rapprochent, s'écartent ou coulissent.
    enum class Boundary : uint8_t { NONE = 0, CONVERGENT = 1, DIVERGENT = 2, TRANSFORM = 3 };

    struct Tile
    {
        Vec3 center{};            ///< point sur la sphère de rayon 1
        std::vector<int> neighbors;
        int plate = 0;
        Boundary boundary = Boundary::NONE;
        double elevationKm = 0.0; ///< négative sous la mer ; pour un lac, l'altitude de sa surface
        bool water = false;
        double temperature = 0.0; ///< moyenne annuelle, °C
        double rainfall = 0.0;    ///< mm par an
        int waterDistance = 0;    ///< tuiles jusqu'à l'eau la plus proche, 0 dans l'eau
        int downstream = -1;      ///< voisine où s'écoule l'eau, -1 en mer et au fond d'une cuvette sèche
        double flow = 0.0;        ///< pluie rassemblée en amont, en mm × tuiles de rang 16
        Ecosystem::EnvironmentType biome = Ecosystem::EnvironmentType::GRASSLAND;
    };

    /// @brief La planète générée depuis une graine : grille, plaques, relief, climat, eaux et biomes.
    class Planet
    {
    public:
        Planet(uint32_t seed, const Settings &settings = {}) : settings_(settings), seed_(seed)
        {
            settings_.frequency = std::clamp(settings_.frequency, 1, MAX_FREQUENCY);
            settings_.plates = std::clamp(settings_.plates, 1, 32);
            buildGrid(settings_.frequency, tiles_, &triangles_);
            generatePlates();
            generateRelief();
            const std::vector<double> precipitation = generateClimate();
            routeWater(precipitation);
            assignBiomes();
        }

        const std::vector<Tile> &tiles() const { return tiles_; }
        /// Triangles de la grille, en indices de tuiles : chacun a pour centre un sommet d'hexagone.
        const std::vector<std::array<int, 3>> &triangles() const { return triangles_; }
        const std::vector<Plate> &plates() const { return plates_; }
        const Settings &settings() const { return settings_; }

        /// @brief Tuile la plus proche d'un point de la sphère.
        int nearestTile(const Vec3 &p) const
        {
            int best = 0;
            double bestDot = -2.0;
            for (size_t i = 0; i < tiles_.size(); ++i)
            {
                const double d = dot(tiles_[i].center, p);
                if (d > bestDot)
                {
                    bestDot = d;
                    best = static_cast<int>(i);
                }
            }
            return best;
        }

        /// @brief Tuile de la carte actuelle : une terre près de l'équateur, une prairie de préférence.
        /// -1 sur un monde sans terre.
        int homeTile() const
        {
            int home = -1;
            double best = 2.0;
            for (size_t i = 0; i < tiles_.size(); ++i)
            {
                const Tile &t = tiles_[i];
                if (t.water)
                    continue;
                // Une planète peut n'avoir aucune prairie : toute terre sert alors de repli.
                const double score = std::abs(t.center[1]) + (t.biome == Ecosystem::EnvironmentType::GRASSLAND ? 0.0 : 0.5);
                if (score < best)
                {
                    best = score;
                    home = static_cast<int>(i);
                }
            }
            return home;
        }

        double landShare() const
        {
            size_t land = 0;
            for (const auto &t : tiles_)
                land += t.water ? 0 : 1;
            return tiles_.empty() ? 0.0 : static_cast<double>(land) / tiles_.size();
        }

    private:
        Settings settings_;
        uint32_t seed_;
        std::vector<Tile> tiles_;
        std::vector<std::array<int, 3>> triangles_;
        std::vector<Plate> plates_;

        static double dot(const Vec3 &a, const Vec3 &b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
        static Vec3 minus(const Vec3 &a, const Vec3 &b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
        static Vec3 cross(const Vec3 &a, const Vec3 &b)
        {
            return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
        }
        static Vec3 normalize(const Vec3 &v)
        {
            const double len = std::sqrt(dot(v, v));
            return {v[0] / len, v[1] / len, v[2] / len};
        }
        static double distance(const Vec3 &a, const Vec3 &b)
        {
            const Vec3 d = minus(a, b);
            return std::sqrt(dot(d, d));
        }
        /// 1 à la frontière, 0 à partir de la largeur donnée.
        static double falloff(double r, double width) { return std::max(0.0, 1.0 - r / width); }
        static double smooth01(double t)
        {
            const double c = std::clamp(t, 0.0, 1.0);
            return c * c * (3.0 - 2.0 * c);
        }
        /// Valeur sous laquelle se trouve la part donnée des valeurs.
        static double percentile(std::vector<double> values, double share)
        {
            const size_t at = std::min(values.size() - 1, static_cast<size_t>(share * values.size()));
            std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(at), values.end());
            return values[at];
        }

        /// @brief Icosaèdre subdivisé : chaque sommet de la subdivision est le centre d'une tuile.
        static void buildGrid(int k, std::vector<Tile> &tiles, std::vector<std::array<int, 3>> *triangles)
        {
            const double phi = (1.0 + std::sqrt(5.0)) / 2.0;
            const Vec3 ico[12] = {{-1, phi, 0}, {1, phi, 0}, {-1, -phi, 0}, {1, -phi, 0},
                                  {0, -1, phi}, {0, 1, phi}, {0, -1, -phi}, {0, 1, -phi},
                                  {phi, 0, -1}, {phi, 0, 1}, {-phi, 0, -1}, {-phi, 0, 1}};
            static const int faces[20][3] = {{0, 11, 5}, {0, 5, 1}, {0, 1, 7}, {0, 7, 10}, {0, 10, 11},
                                             {1, 5, 9}, {5, 11, 4}, {11, 10, 2}, {10, 7, 6}, {7, 1, 8},
                                             {3, 9, 4}, {3, 4, 2}, {3, 2, 6}, {3, 6, 8}, {3, 8, 9},
                                             {4, 9, 5}, {2, 4, 11}, {6, 2, 10}, {8, 6, 7}, {9, 8, 1}};

            // Un sommet partagé par plusieurs faces a la même clé entière exacte : poids par sommet
            // d'origine, triés. Aucune comparaison de flottants pour savoir si deux points se confondent.
            // La table n'est jamais parcourue : la numérotation ne dépend que de l'ordre des boucles,
            // que le client web reproduit (web/src/map/geodesicGrid.ts).
            const size_t count = static_cast<size_t>(10) * k * k + 2;
            std::unordered_map<uint64_t, int> index;
            index.reserve(count);
            tiles.reserve(count);
            if (triangles)
                triangles->reserve(2 * count);
            std::vector<std::array<int, 6>> adjacency;
            std::vector<uint8_t> degree;
            adjacency.reserve(count);
            degree.reserve(count);

            auto vertex = [&](int a, int b, int c, int wa, int wb, int wc) {
                // Seuls les sommets de poids non nul comptent : sur une arête, le troisième sommet
                // change d'une face à l'autre alors que le point est le même.
                std::array<std::pair<int, int>, 3> parts{{{a, wa}, {b, wb}, {c, wc}}};
                std::sort(parts.begin(), parts.end());
                uint64_t key = 0;
                for (const auto &[v, w] : parts)
                    if (w > 0)
                        key = (key << 16) | (static_cast<uint64_t>(v + 1) << 10 | static_cast<uint64_t>(w));
                auto it = index.find(key);
                if (it != index.end())
                    return it->second;
                Vec3 p{};
                for (int d = 0; d < 3; ++d)
                    p[d] = ico[a][d] * wa + ico[b][d] * wb + ico[c][d] * wc;
                Tile tile;
                tile.center = normalize(p);
                tiles.push_back(tile);
                adjacency.push_back({});
                degree.push_back(0);
                const int id = static_cast<int>(tiles.size()) - 1;
                index.emplace(key, id);
                return id;
            };

            auto add = [&](int from, int to) {
                for (int d = 0; d < degree[from]; ++d)
                    if (adjacency[from][d] == to)
                        return;
                adjacency[from][degree[from]++] = to;
            };
            auto link = [&](int u, int v) {
                add(u, v);
                add(v, u);
            };
            auto triangle = [&](int u, int v, int w) {
                if (triangles)
                    triangles->push_back({u, v, w});
                link(u, v);
                link(v, w);
                link(w, u);
            };

            for (const auto &f : faces)
            {
                auto at = [&](int i, int j) { return vertex(f[0], f[1], f[2], k - i - j, i, j); };
                for (int i = 0; i < k; ++i)
                {
                    for (int j = 0; i + j < k; ++j)
                    {
                        const int p = at(i, j), q = at(i + 1, j), r = at(i, j + 1);
                        triangle(p, q, r);
                        if (i + j < k - 1)
                            triangle(q, at(i + 1, j + 1), r);
                    }
                }
            }
            for (size_t t = 0; t < tiles.size(); ++t)
            {
                std::sort(adjacency[t].begin(), adjacency[t].begin() + degree[t]);
                tiles[t].neighbors.assign(adjacency[t].begin(), adjacency[t].begin() + degree[t]);
            }
        }

        /// @brief Depuis une tuile de départ, de voisine en voisine jusqu'à la plus proche du point.
        static int walk(const std::vector<Tile> &tiles, const Vec3 &p, int from)
        {
            int best = from;
            double score = dot(tiles[best].center, p);
            for (;;)
            {
                int next = best;
                for (int n : tiles[best].neighbors)
                {
                    const double d = dot(tiles[n].center, p);
                    if (d > score)
                    {
                        score = d;
                        next = n;
                    }
                }
                if (next == best)
                    return best;
                best = next;
            }
        }

        /// @brief Bruit de valeur 3D, haché en entiers : identique sur toutes les machines.
        double hashLattice(int64_t x, int64_t y, int64_t z) const
        {
            uint64_t h = static_cast<uint64_t>(x) * 0x9E3779B97F4A7C15ULL ^ static_cast<uint64_t>(y) * 0xC2B2AE3D27D4EB4FULL ^
                         static_cast<uint64_t>(z) * 0x165667B19E3779F9ULL ^ (static_cast<uint64_t>(seed_) << 32);
            h ^= h >> 31;
            h *= 0xBF58476D1CE4E5B9ULL;
            h ^= h >> 29;
            return static_cast<double>(h >> 11) / 9007199254740992.0;
        }
        double valueNoise(const Vec3 &p) const
        {
            const double fx = std::floor(p[0]), fy = std::floor(p[1]), fz = std::floor(p[2]);
            const int64_t x = static_cast<int64_t>(fx), y = static_cast<int64_t>(fy), z = static_cast<int64_t>(fz);
            auto smooth = [](double t) { return t * t * (3.0 - 2.0 * t); };
            const double u = smooth(p[0] - fx), v = smooth(p[1] - fy), w = smooth(p[2] - fz);
            auto lerp = [](double a, double b, double t) { return a + (b - a) * t; };
            const double c00 = lerp(hashLattice(x, y, z), hashLattice(x + 1, y, z), u);
            const double c10 = lerp(hashLattice(x, y + 1, z), hashLattice(x + 1, y + 1, z), u);
            const double c01 = lerp(hashLattice(x, y, z + 1), hashLattice(x + 1, y, z + 1), u);
            const double c11 = lerp(hashLattice(x, y + 1, z + 1), hashLattice(x + 1, y + 1, z + 1), u);
            return lerp(lerp(c00, c10, v), lerp(c01, c11, v), w);
        }
        double fbm(Vec3 p, int octaves) const
        {
            double sum = 0.0, amplitude = 0.5, norm = 0.0;
            for (int octave = 0; octave < octaves; ++octave)
            {
                sum += amplitude * valueNoise(p);
                norm += amplitude;
                p = {p[0] * 2.03 + 17.0, p[1] * 2.03 + 5.0, p[2] * 2.03 + 11.0};
                amplitude *= 0.5;
            }
            return sum / norm;
        }
        /// Bruit à une échelle et un décalage donnés.
        double noiseAt(const Vec3 &p, double scale, double offset, int octaves) const
        {
            return fbm({p[0] * scale + offset, p[1] * scale + offset, p[2] * scale + offset}, octaves);
        }

        Vec3 randomUnit(Det::UniformReal &unit, std::mt19937 &rng) const
        {
            // Rejet dans le cube : une direction uniforme sans trigonométrie.
            for (;;)
            {
                const Vec3 v{unit(rng) * 2.0 - 1.0, unit(rng) * 2.0 - 1.0, unit(rng) * 2.0 - 1.0};
                const double len2 = dot(v, v);
                if (len2 > 0.01 && len2 <= 1.0)
                    return normalize(v);
            }
        }

        /// @brief Des plaques réparties sur la sphère, chacune avec sa rotation.
        void generatePlates()
        {
            std::mt19937 rng(seed_ ^ 0x9E3779B9u);
            Det::UniformReal unit(0.0, 1.0);
            for (int i = 0; i < settings_.plates; ++i)
            {
                // Le plus éloigné des plaques déjà posées parmi plusieurs tirages : elles se répartissent.
                Vec3 center{};
                double closest = 2.0;
                for (int attempt = 0; attempt < 8; ++attempt)
                {
                    const Vec3 candidate = randomUnit(unit, rng);
                    double nearness = -1.0;
                    for (const Plate &other : plates_)
                        nearness = std::max(nearness, dot(candidate, other.center));
                    if (nearness < closest)
                    {
                        closest = nearness;
                        center = candidate;
                    }
                }
                const Vec3 axis = randomUnit(unit, rng);
                const double speed = 0.003 + 0.009 * unit(rng); // quelques cm par an
                plates_.push_back({center, {axis[0] * speed, axis[1] * speed, axis[2] * speed}});
            }
        }

        /// @brief La plaque d'un point : la plus proche, avec des bords tordus par le bruit.
        int plateAt(const Vec3 &p) const
        {
            Vec3 q = p;
            for (int axis = 0; axis < 3; ++axis)
                q[axis] += 0.7 * (noiseAt(p, 1.7, 31.0 + 13.0 * axis, 4) - 0.5) + 0.25 * (noiseAt(p, 4.5, 71.0 + 17.0 * axis, 4) - 0.5);
            int best = 0;
            double bestDot = -2.0;
            q = normalize(q);
            for (size_t i = 0; i < plates_.size(); ++i)
            {
                const double d = dot(q, plates_[i].center);
                if (d > bestDot)
                {
                    bestDot = d;
                    best = static_cast<int>(i);
                }
            }
            return best;
        }

        /// @brief Pour chaque tuile, la tuile la plus proche touchée par une frontière de ce type.
        std::vector<int> nearestBoundary(Boundary kind) const
        {
            std::vector<int> source(tiles_.size(), -1);
            std::queue<int> frontier;
            for (size_t i = 0; i < tiles_.size(); ++i)
                if (tiles_[i].boundary == kind)
                {
                    source[i] = static_cast<int>(i);
                    frontier.push(static_cast<int>(i));
                }
            auto gap = [&](int tile, int from) {
                const Vec3 d = minus(tiles_[tile].center, tiles_[from].center);
                return dot(d, d);
            };
            while (!frontier.empty())
            {
                const int t = frontier.front();
                frontier.pop();
                for (int n : tiles_[t].neighbors)
                    if (source[n] < 0)
                    {
                        source[n] = source[t];
                        frontier.push(n);
                    }
                    else if (gap(n, source[t]) < gap(n, source[n]))
                        source[n] = source[t];
            }
            return source;
        }

        /// @brief Un supercontinent en arc découpé par le bruit, puis le relief des plaques.
        void generateRelief()
        {
            std::mt19937 rng(seed_);
            Det::UniformReal unit(0.0, 1.0);
            const Vec3 arcPole = randomUnit(unit, rng); // le continent suit le grand cercle de ce pôle
            const Vec3 arcMiddle = randomUnit(unit, rng);
            // Une grille plus fine montre des côtes plus découpées : une octave de plus par doublement.
            int octaves = 5;
            for (int frequency = 32; frequency <= settings_.frequency; frequency *= 2)
                ++octaves;

            const size_t count = tiles_.size();
            std::vector<double> score(count), detail(count);
            for (size_t i = 0; i < count; ++i)
            {
                const Vec3 &p = tiles_[i].center;
                const double band = 1.0 - std::min(1.0, std::abs(dot(p, arcPole)) / 0.32);
                // Un arc et non un anneau : il s'efface du côté opposé.
                const double arc = band * std::clamp(0.65 + dot(p, arcMiddle), 0.0, 1.0);
                const double noise = fbm({p[0] * 2.2 + 3.0, p[1] * 2.2 + 7.0, p[2] * 2.2 + 1.0}, octaves);
                detail[i] = fbm({p[0] * 6.0, p[1] * 6.0, p[2] * 6.0}, octaves);
                score[i] = 0.75 * arc + 0.9 * noise + 0.25 * detail[i];
                tiles_[i].plate = plateAt(p);
            }
            // Croûte continentale : un peu plus que les terres voulues, le reste forme les plateaux noyés.
            const double crust = percentile(score, 1.0 - std::min(0.95, settings_.landFraction + 0.08));
            std::vector<uint8_t> continental(count);
            for (size_t i = 0; i < count; ++i)
                continental[i] = score[i] >= crust ? 1 : 0;

            // Frontières : la vitesse d'une plaque par rapport à l'autre, vers l'autre ou à l'opposé, et la
            // part de croûte continentale de chaque côté.
            std::vector<double> approach(count, 0.0), own(count, 0.0), across(count, 0.0), strength(count, 0.0);
            std::vector<int> facing(count, -1), edges; // plaque d'en face, et tuiles de frontière
            for (size_t i = 0; i < count; ++i)
            {
                const Tile &t = tiles_[i];
                int sides = 0;
                for (int n : t.neighbors)
                {
                    const Tile &other = tiles_[n];
                    if (other.plate == t.plate)
                        continue;
                    const Vec3 relative = minus(cross(plates_[t.plate].spin, t.center), cross(plates_[other.plate].spin, t.center));
                    approach[i] += dot(relative, normalize(minus(other.center, t.center)));
                    across[i] += continental[n];
                    ++sides;
                    facing[i] = other.plate;
                }
                if (sides == 0)
                    continue;
                approach[i] /= sides;
                across[i] /= sides;
                own[i] = continental[i];
                edges.push_back(static_cast<int>(i));
            }
            smoothAlong(edges, approach, own, across);
            for (int i : edges)
            {
                const double a = approach[i];
                tiles_[i].boundary = a > 0.002 ? Boundary::CONVERGENT : a < -0.002 ? Boundary::DIVERGENT : Boundary::TRANSFORM;
                strength[i] = std::clamp(std::abs(a) / 0.01, 0.35, 1.3);
            }

            const std::vector<int> convergent = nearestBoundary(Boundary::CONVERGENT);
            const std::vector<int> divergent = nearestBoundary(Boundary::DIVERGENT);
            std::vector<double> height(count);
            for (size_t i = 0; i < count; ++i)
            {
                const Tile &t = tiles_[i];
                const Vec3 &p = t.center;
                const double land = smooth01((score[i] - crust + 0.06) / 0.12);
                const double inland = std::clamp((score[i] - crust) / 0.45, 0.0, 1.0);
                const double shelf = 0.1 + 0.6 * inland + 0.8 * (detail[i] - 0.5);
                const double abyss = -3.8 + 1.4 * (detail[i] - 0.5);
                double h = abyss + (shelf - abyss) * land;

                if (const int s = convergent[i]; s >= 0)
                {
                    const Tile &edge = tiles_[s];
                    const bool sameSide = t.plate == edge.plate;
                    const double mine = sameSide ? own[s] : across[s], theirs = sameSide ? across[s] : own[s];
                    const double r = distance(p, edge.center);
                    // Croûte continentale : collision, la plus haute, ou chaîne côtière au-dessus d'une
                    // subduction.
                    if (const double f = falloff(r, 0.11); f > 0.0 && mine > 0.0)
                    {
                        const double crest = 1.0 - std::abs(2.0 * noiseAt(p, 14.0, 5.0, 4) - 1.0);
                        h += mine * (3.2 + 1.3 * theirs) * strength[s] * f * f * (0.5 + 0.8 * crest * crest);
                    }
                    // Océan face à un continent : la fosse au pied de la subduction.
                    const double trench = falloff(r, 0.05);
                    h -= (1.0 - mine) * theirs * 2.2 * strength[s] * trench * trench;
                    // Deux océans : un arc d'îles volcaniques sur la plaque du dessus.
                    const double arcs = (1.0 - mine) * (1.0 - theirs);
                    if (const double f = falloff(r, 0.08); f > 0.0 && arcs > 0.0 && t.plate > (sameSide ? facing[s] : edge.plate))
                        h += arcs * 5.0 * strength[s] * f * std::clamp((noiseAt(p, 22.0, 9.0, 4) - 0.52) * 5.0, 0.0, 1.0);
                }
                if (const int s = divergent[i]; s >= 0)
                {
                    const double r = distance(p, tiles_[s].center);
                    if (continental[i])
                    {
                        const double f = falloff(r, 0.045); // rift : une vallée qui peut se remplir
                        h -= 1.6 * strength[s] * f * f;
                    }
                    else
                    {
                        const double f = falloff(r, 0.08); // dorsale sous la mer
                        h += 1.5 * strength[s] * f * f;
                    }
                }
                height[i] = h;
            }

            // Niveau de la mer choisi pour obtenir la part de terres voulue.
            const double sea = percentile(height, 1.0 - settings_.landFraction);
            const double soft = 0.7 * settings_.maxElevationKm, room = settings_.maxElevationKm - soft;
            for (size_t i = 0; i < count; ++i)
            {
                Tile &t = tiles_[i];
                t.water = height[i] < sea;
                double elevation = height[i] - sea;
                if (elevation > soft)
                    elevation = soft + room * (1.0 - Det::exp(-(elevation - soft) / room));
                t.elevationKm = std::max(-8.0, elevation);
            }
        }

        /// @brief Moyenne les valeurs d'une frontière avec celles de ses voisines du même côté. La grille
        /// dessine la frontière en zigzag : sans lissage, la force varierait d'une tuile à l'autre et le
        /// relief partirait en rayons. La portée reste d'environ 0.05 radian quelle que soit la grille.
        void smoothAlong(const std::vector<int> &edges, std::vector<double> &a, std::vector<double> &b, std::vector<double> &c) const
        {
            std::vector<int> row(tiles_.size(), -1);
            for (size_t e = 0; e < edges.size(); ++e)
                row[edges[e]] = static_cast<int>(e);
            using Values = std::array<double, 3>;
            std::vector<Values> values, next(edges.size());
            values.reserve(edges.size());
            for (int t : edges)
                values.push_back({a[t], b[t], c[t]});
            const int passes = std::max(2, settings_.frequency * settings_.frequency / 512);
            for (int pass = 0; pass < passes; ++pass)
            {
                for (size_t e = 0; e < edges.size(); ++e)
                {
                    const Tile &t = tiles_[edges[e]];
                    Values sum = values[e];
                    int counted = 1;
                    for (int n : t.neighbors)
                        if (const int r = row[n]; r >= 0 && tiles_[n].plate == t.plate)
                        {
                            for (int v = 0; v < 3; ++v)
                                sum[v] += values[r][v];
                            ++counted;
                        }
                    for (int v = 0; v < 3; ++v)
                        next[e][v] = sum[v] / counted;
                }
                values.swap(next);
            }
            for (size_t e = 0; e < edges.size(); ++e)
            {
                a[edges[e]] = values[e][0];
                b[edges[e]] = values[e][1];
                c[edges[e]] = values[e][2];
            }
        }

        /// @brief Vents dominants : alizés, vents d'ouest, vents polaires d'est ; tangent à la sphère.
        static Vec3 windAt(const Vec3 &p)
        {
            const Vec3 east{p[2], 0.0, -p[0]};
            const double len = std::sqrt(east[0] * east[0] + east[2] * east[2]);
            if (len < 1e-9)
                return {0.0, 0.0, 0.0};
            const Vec3 e{east[0] / len, 0.0, east[2] / len};
            const Vec3 north = cross(p, e);
            const double lat = std::abs(p[1]); // sinus de la latitude : 0.5 à 30°, 0.87 à 60°
            const double hemisphere = p[1] >= 0.0 ? 1.0 : -1.0;
            const double westerly = smooth01((lat - 0.45) / 0.1) - smooth01((lat - 0.82) / 0.1);
            const double polar = smooth01((lat - 0.82) / 0.1);
            const double trade = 1.0 - smooth01((lat - 0.45) / 0.1);
            const double zonal = -trade + westerly - 0.7 * polar;
            // Nulle à l'équateur, où les alizés des deux hémisphères se rejoignent.
            const double meridional = hemisphere * smooth01(lat / 0.15) * (-0.5 * trade + 0.4 * westerly - 0.3 * polar);
            const Vec3 wind{zonal * e[0] + meridional * north[0], zonal * e[1] + meridional * north[1], zonal * e[2] + meridional * north[2]};
            return dot(wind, wind) < 1e-12 ? wind : normalize(wind);
        }

        /// @brief Pluie annuelle en mm : l'humidité de la mer suit le vent et tombe en route, davantage
        /// quand l'air monte une pente, puis selon la latitude (ascendance ou descente de l'air).
        static std::vector<double> rainOn(const std::vector<Tile> &grid, int frequency)
        {
            const size_t count = grid.size();
            // Voisines d'où vient le vent, pondérées par leur alignement avec lui ; un quart de l'air
            // se mêle de tous côtés (tourbillons, vents qui changent avec les saisons).
            std::vector<std::array<double, 6>> upwind(count);
            for (size_t i = 0; i < count; ++i)
            {
                const Tile &t = grid[i];
                const Vec3 wind = windAt(t.center);
                double total = 0.0;
                for (size_t j = 0; j < t.neighbors.size(); ++j)
                {
                    upwind[i][j] = std::max(0.0, -dot(wind, normalize(minus(grid[t.neighbors[j]].center, t.center))));
                    total += upwind[i][j];
                }
                const double even = 1.0 / t.neighbors.size();
                for (size_t j = 0; j < t.neighbors.size(); ++j)
                    upwind[i][j] = total > 1e-9 ? 0.75 * upwind[i][j] / total + 0.25 * even : even;
            }

            const double spacing = ICOSAHEDRON_EDGE / frequency;
            const double base = 1.0 - Det::exp(-spacing / 0.35); // part qui pleut à chaque tuile traversée
            std::vector<double> moisture(count, 0.0), next(count, 0.0), fallen(count, 0.0);
            std::vector<double> saturation(count);
            for (size_t i = 0; i < count; ++i)
            {
                saturation[i] = Det::exp(0.06 * grid[i].temperature); // l'air chaud porte plus d'eau
                if (grid[i].water)
                    moisture[i] = saturation[i];
            }
            // Autant de pas que de tuiles sur un sixième du tour : l'air a le temps d'arriver.
            for (int step = 0; step < frequency; ++step)
            {
                for (size_t i = 0; i < count; ++i)
                {
                    const Tile &t = grid[i];
                    double incoming = 0.0, below = 0.0;
                    for (size_t j = 0; j < t.neighbors.size(); ++j)
                    {
                        const int n = t.neighbors[j];
                        incoming += upwind[i][j] * moisture[n];
                        below += upwind[i][j] * std::max(0.0, grid[n].elevationKm);
                    }
                    const double rise = std::max(0.0, std::max(0.0, t.elevationKm) - below);
                    fallen[i] = incoming * std::min(0.9, base + std::min(0.5, 0.12 * rise));
                    // La mer resature l'air ; sur terre, la végétation en rend les deux tiers.
                    next[i] = t.water ? saturation[i] : incoming - fallen[i] + 0.65 * base * incoming;
                }
                moisture.swap(next);
            }

            std::vector<double> rain(count);
            for (size_t i = 0; i < count; ++i)
            {
                // Bandes de la circulation atmosphérique : humide à l'équateur, sec vers 30°, de nouveau
                // humide aux latitudes moyennes, sec aux pôles. Repères en sinus de latitude.
                const double lat = std::abs(grid[i].center[1]);
                const double band = lat < 0.25 ? 1.25 - lat : lat < 0.55 ? 1.0 - 1.6 * (lat - 0.25) : lat < 0.85 ? 0.52 + 1.2 * (lat - 0.55) : 0.88 - 2.5 * (lat - 0.85);
                rain[i] = 170.0 * fallen[i] / spacing * std::max(0.15, band);
            }
            return rain;
        }

        /// @brief Température par latitude et altitude, puis pluie portée par les vents. Renvoie la
        /// pluie de chaque tuile, mer comprise.
        std::vector<double> generateClimate()
        {
            for (Tile &t : tiles_)
            {
                const double lat = std::abs(t.center[1]);
                const double cooling = 0.45 * lat + 0.55 * lat * lat;
                t.temperature = settings_.equatorTemperature - (settings_.equatorTemperature - settings_.poleTemperature) * cooling -
                                settings_.lapseRate * std::max(0.0, t.elevationKm) + 7.0 * (noiseAt(t.center, 8.0, 53.0, 4) - 0.5);
            }
            if (settings_.frequency <= CLIMATE_FREQUENCY)
                return varied(rainOn(tiles_, settings_.frequency));

            // Un grand monde : le climat se calcule sur une grille plus large, puis s'interpole.
            std::vector<Tile> coarse;
            buildGrid(CLIMATE_FREQUENCY, coarse, nullptr);
            int at = 0;
            for (Tile &c : coarse)
            {
                at = walk(tiles_, c.center, at);
                c.water = tiles_[at].water;
                c.elevationKm = tiles_[at].elevationKm;
                c.temperature = tiles_[at].temperature;
            }
            const std::vector<double> rain = rainOn(coarse, CLIMATE_FREQUENCY);
            const double reach = 1.6 * ICOSAHEDRON_EDGE / CLIMATE_FREQUENCY;
            std::vector<double> fine(tiles_.size());
            int closest = 0;
            for (size_t i = 0; i < tiles_.size(); ++i)
            {
                const Vec3 &p = tiles_[i].center;
                closest = walk(coarse, p, closest);
                double sum = 0.0, weights = 0.0;
                auto take = [&](int j) {
                    const Vec3 d = minus(p, coarse[j].center);
                    const double w = std::max(0.0, reach * reach - dot(d, d));
                    sum += w * w * rain[j];
                    weights += w * w;
                };
                take(closest);
                for (int n : coarse[closest].neighbors)
                    take(n);
                fine[i] = weights > 0.0 ? sum / weights : rain[closest];
            }
            return varied(std::move(fine));
        }

        /// @brief Le relief local et le hasard font varier la pluie d'une tuile à l'autre : les biomes
        /// ne se découpent pas en lignes droites.
        std::vector<double> varied(std::vector<double> rain) const
        {
            for (size_t i = 0; i < tiles_.size(); ++i)
                rain[i] *= std::clamp(1.0 + 2.2 * (noiseAt(tiles_[i].center, 11.0, 61.0, 4) - 0.5), 0.5, 1.5);
            return rain;
        }

        /// @brief Vrai pour les tuiles de la mer : une étendue d'eau plus grande qu'un lac, qui fait 15
        /// tuiles au plus au rang 16 (règle de RimWorld), la même surface aux autres rangs.
        std::vector<uint8_t> seaTiles() const
        {
            const size_t k = static_cast<size_t>(settings_.frequency);
            const size_t lakeLimit = std::max<size_t>(1, 15 * k * k / 256);
            std::vector<uint8_t> sea(tiles_.size(), 0), seen(tiles_.size(), 0);
            std::vector<int> body;
            for (size_t i = 0; i < tiles_.size(); ++i)
            {
                if (!tiles_[i].water || seen[i])
                    continue;
                body.assign(1, static_cast<int>(i));
                seen[i] = 1;
                for (size_t head = 0; head < body.size(); ++head)
                    for (int n : tiles_[body[head]].neighbors)
                        if (tiles_[n].water && !seen[n])
                        {
                            seen[n] = 1;
                            body.push_back(n);
                        }
                if (body.size() > lakeLimit)
                    for (int t : body)
                        sea[t] = 1;
            }
            return sea;
        }

        /// @brief Chaque terre envoie son eau à une voisine, jusqu'à la mer, en remplissant les creux
        /// du plus bas au plus haut (« priority flood » de Barnes). Un creux profond ou une eau
        /// enclavée devient un lac si l'eau qui y arrive dépasse ce qui s'en évapore ; sinon c'est une
        /// cuvette sèche, où les rivières finissent. Le débit s'accumule vers l'aval.
        void routeWater(const std::vector<double> &precipitation)
        {
            const std::vector<uint8_t> sea = seaTiles();
            std::vector<double> level(tiles_.size(), 0.0);
            std::vector<uint8_t> seen(sea);
            std::vector<int> order;
            order.reserve(tiles_.size());
            using Entry = std::pair<double, int>; // (niveau, tuile) : un ordre total, donc déterministe
            std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> queue;
            for (size_t i = 0; i < tiles_.size(); ++i)
                if (sea[i])
                {
                    level[i] = tiles_[i].elevationKm;
                    queue.push({level[i], static_cast<int>(i)});
                }
            if (queue.empty())
            {
                // Un monde sans mer : tout s'écoule vers son point le plus bas.
                int lowest = 0;
                for (size_t i = 1; i < tiles_.size(); ++i)
                    if (tiles_[i].elevationKm < tiles_[lowest].elevationKm)
                        lowest = static_cast<int>(i);
                seen[lowest] = 1;
                level[lowest] = tiles_[lowest].elevationKm;
                queue.push({level[lowest], lowest});
            }
            while (!queue.empty())
            {
                const auto [height, t] = queue.top();
                queue.pop();
                order.push_back(t);
                for (int n : tiles_[t].neighbors)
                    if (!seen[n])
                    {
                        seen[n] = 1;
                        // Strictement au-dessus de l'aval : l'eau ne tourne jamais en rond.
                        level[n] = std::max(tiles_[n].elevationKm, height + 1e-6);
                        tiles_[n].downstream = t;
                        queue.push({level[n], n});
                    }
            }
            const double area = 2562.0 / tiles_.size(); // aire d'une tuile, en tuiles de rang 16
            // Premier passage : le débit si tous les creux débordaient.
            for (auto it = order.rbegin(); it != order.rend(); ++it)
            {
                Tile &t = tiles_[*it];
                if (t.downstream < 0)
                    continue;
                t.flow += precipitation[*it] * area;
                tiles_[t.downstream].flow += t.flow;
            }
            settleDepressions(sea, level, area);
            accumulateFlow(sea, precipitation, area);
            for (size_t i = 0; i < tiles_.size(); ++i)
                tiles_[i].rainfall = tiles_[i].water ? 0.0 : std::max(40.0, precipitation[i]);
        }

        /// @brief Chaque creux rempli par l'eau (et les eaux enclavées) devient un lac, ou s'assèche.
        void settleDepressions(const std::vector<uint8_t> &sea, const std::vector<double> &level, double area)
        {
            auto filled = [&](int t) { return !sea[t] && (tiles_[t].water || level[t] - tiles_[t].elevationKm > LAKE_DEPTH_KM); };
            std::vector<int> basin(tiles_.size(), -1), members;
            std::vector<uint8_t> drained(tiles_.size(), 0);
            int basins = 0;
            for (int first = 0; first < static_cast<int>(tiles_.size()); ++first)
            {
                if (basin[first] >= 0 || !filled(first))
                    continue;
                const int id = basins++;
                members.assign(1, first);
                basin[first] = id;
                for (size_t head = 0; head < members.size(); ++head)
                    for (int n : tiles_[members[head]].neighbors)
                        if (basin[n] < 0 && filled(n))
                        {
                            basin[n] = id;
                            members.push_back(n);
                        }
                // Ce qui arrive sort par le bord (pluie sur le creux comprise) ; ce qui s'évapore
                // dépend de la surface et de la température (mm par an).
                double inflow = 0.0, evaporation = 0.0;
                int bottom = first;
                for (int t : members)
                {
                    const int down = tiles_[t].downstream;
                    if (down < 0 || basin[down] != id)
                        inflow += tiles_[t].flow;
                    evaporation += std::clamp(300.0 + 45.0 * tiles_[t].temperature, 150.0, 1800.0) * area;
                    if (tiles_[t].elevationKm < tiles_[bottom].elevationKm)
                        bottom = t;
                }
                if (inflow >= evaporation)
                {
                    for (int t : members)
                    {
                        tiles_[t].water = true;
                        tiles_[t].elevationKm = level[t];
                    }
                    continue;
                }
                // Cuvette sèche : l'eau descend jusqu'au point le plus bas et s'y évapore.
                for (int t : members)
                    tiles_[t].water = false;
                tiles_[bottom].downstream = -1;
                drained[bottom] = 1;
                members.assign(1, bottom);
                for (size_t head = 0; head < members.size(); ++head)
                    for (int n : tiles_[members[head]].neighbors)
                        if (basin[n] == id && !drained[n])
                        {
                            drained[n] = 1;
                            tiles_[n].downstream = members[head];
                            members.push_back(n);
                        }
            }
        }

        /// @brief Débit de chaque tuile : sa pluie et tout ce qui lui arrive de l'amont.
        void accumulateFlow(const std::vector<uint8_t> &sea, const std::vector<double> &precipitation, double area)
        {
            std::vector<int> pending(tiles_.size(), 0), ready;
            ready.reserve(tiles_.size());
            for (size_t i = 0; i < tiles_.size(); ++i)
            {
                tiles_[i].flow = sea[i] ? 0.0 : precipitation[i] * area;
                if (tiles_[i].downstream >= 0)
                    ++pending[tiles_[i].downstream];
            }
            for (size_t i = 0; i < tiles_.size(); ++i)
                if (pending[i] == 0)
                    ready.push_back(static_cast<int>(i));
            for (size_t head = 0; head < ready.size(); ++head)
            {
                const Tile &t = tiles_[ready[head]];
                if (t.downstream < 0)
                    continue;
                tiles_[t.downstream].flow += t.flow;
                if (--pending[t.downstream] == 0)
                    ready.push_back(t.downstream);
            }
        }

        /// @brief Biome tiré du climat et de l'eau.
        void assignBiomes()
        {
            // Distance à l'eau, en tuiles, par parcours en largeur : ordre déterministe.
            std::vector<int> distanceToWater(tiles_.size(), -1);
            std::queue<int> frontier;
            for (size_t i = 0; i < tiles_.size(); ++i)
                if (tiles_[i].water)
                {
                    distanceToWater[i] = 0;
                    frontier.push(static_cast<int>(i));
                }
            while (!frontier.empty())
            {
                const int t = frontier.front();
                frontier.pop();
                for (int n : tiles_[t].neighbors)
                    if (distanceToWater[n] < 0)
                    {
                        distanceToWater[n] = distanceToWater[t] + 1;
                        frontier.push(n);
                    }
            }

            using Biome = Ecosystem::EnvironmentType;
            const std::vector<uint8_t> sea = seaTiles();
            const int coastWidth = std::max(1, settings_.frequency / 16);
            for (size_t i = 0; i < tiles_.size(); ++i)
            {
                Tile &t = tiles_[i];
                t.waterDistance = std::max(0, distanceToWater[i]);
                if (t.water)
                {
                    // Un lac d'altitude reste un lac, quelle que soit sa taille.
                    t.biome = sea[i] && t.elevationKm <= 0.0 ? Biome::OCEAN : Biome::FRESHWATER;
                    continue;
                }
                const bool coastal = t.waterDistance >= 1 && t.waterDistance <= coastWidth;
                const bool floodplain = t.flow >= 4.0 * RIVER_FLOW && t.elevationKm < 0.3 && t.rainfall > 600.0;
                if (t.temperature < -5.0)
                    t.biome = Biome::ARCTIC;
                else if (t.elevationKm > 2.6)
                    t.biome = Biome::MOUNTAIN;
                else if (t.rainfall < 320.0 && !floodplain)
                    t.biome = Biome::DESERT;
                else if (t.temperature > 20.0 && t.rainfall > 1500.0)
                    t.biome = Biome::TROPICAL;
                else if (floodplain || (coastal && t.elevationKm < 0.35 && t.rainfall > 1100.0))
                    t.biome = Biome::WETLAND;
                else if (t.rainfall > 850.0)
                    t.biome = Biome::FOREST;
                else
                    t.biome = Biome::GRASSLAND;
            }
        }
    };

} // namespace Serina::Planet
