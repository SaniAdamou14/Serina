/**
 * Les données de la planète envoyées par le moteur, et les maillages qu'on en tire. Fonctions
 * pures, exécutées dans un Web Worker (planetWorker.ts).
 *
 * Plusieurs niveaux de détail : le rang demandé, puis la moitié, le quart, etc. Les grilles de
 * rang k et k/2 sont emboîtées, chaque tuile grossière reprend donc la tuile fine située au même
 * endroit. Chaque niveau est découpé en paquets, pour ne dessiner que ceux qu'on voit.
 */
import { buildGeodesicGrid, CHUNK_COUNT, GeodesicGrid, neighborsOf, samplesIn } from './geodesicGrid'

/** La réponse de la commande `planet` du moteur (protocole 10). */
export interface PlanetPayload {
  frequency: number
  tileCount: number
  /** Tuile où se trouve la carte actuelle */
  home: number
  /** Tableaux petit-boutistes en base64 */
  biome: string
  elevation: string
  temperature: string
  rainfall: string
  river: string
  downstream: string
  plate: string
}

export interface PlanetTiles {
  frequency: number
  count: number
  home: number
  biome: Uint8Array
  /** mètres, négative sous la mer */
  elevation: Int16Array
  /** °C, moyenne annuelle */
  temperature: Int8Array
  /** mm par an */
  rainfall: Uint16Array
  /** 0 sans rivière, puis 1 à 255 selon le débit */
  river: Uint8Array
  /** Rang de la voisine où s'écoule l'eau, 255 sans */
  downstream: Uint8Array
  /** Plaque dans les 5 bits bas, frontière au-dessus : voir BOUNDARY_NAMES */
  plate: Uint8Array
}

/** Frontières de plaques, dans l'ordre du moteur (Planet::Boundary). */
export const BOUNDARY_NAMES = ['', 'convergente', 'divergente', 'coulissante']

export interface PlanetLevel {
  frequency: number
  tileCount: number
  /** Les centres des tuiles, puis les coins (centres des triangles) */
  positions: Float32Array
  /** Pour les centres : la tuile du rang le plus fin ; pour les coins : 0 */
  tileIds: Uint32Array
  /** Triangles (coin, coin suivant, centre), rangés par paquet ; le centre vient en dernier */
  indices: Uint32Array
  /** x, y, z et rayon angulaire de chaque paquet */
  chunkBounds: Float32Array
  /** Premier indice et nombre d'indices de chaque paquet */
  chunkRanges: Uint32Array
  /** Six voisines par tuile, -1 quand il n'y en a que cinq */
  neighbors: Int32Array
}

/** Octets d'attributs par tuile, en texture de cette largeur. */
export const TEXTURE_WIDTH = 2048
export const WATER_BIOMES = new Set([2, 3])

function fromBase64(text: string): DataView {
  const binary = atob(text)
  const bytes = new Uint8Array(binary.length)
  for (let i = 0; i < binary.length; i++) bytes[i] = binary.charCodeAt(i)
  return new DataView(bytes.buffer)
}

export function decodePlanet(payload: PlanetPayload): PlanetTiles {
  const count = payload.tileCount
  const biome = fromBase64(payload.biome)
  const elevation = fromBase64(payload.elevation)
  const temperature = fromBase64(payload.temperature)
  const rainfall = fromBase64(payload.rainfall)
  const river = fromBase64(payload.river)
  const downstream = fromBase64(payload.downstream)
  const plate = fromBase64(payload.plate)
  if ([biome, temperature, river, downstream, plate].some((a) => a.byteLength !== count) || elevation.byteLength !== 2 * count || rainfall.byteLength !== 2 * count)
    throw new Error('La planète reçue est incomplète.')
  const tiles: PlanetTiles = {
    frequency: payload.frequency,
    count,
    home: payload.home,
    biome: new Uint8Array(biome.buffer),
    elevation: new Int16Array(count),
    temperature: new Int8Array(temperature.buffer),
    rainfall: new Uint16Array(count),
    river: new Uint8Array(river.buffer),
    downstream: new Uint8Array(downstream.buffer),
    plate: new Uint8Array(plate.buffer)
  }
  for (let i = 0; i < count; i++) {
    tiles.elevation[i] = elevation.getInt16(2 * i, true)
    tiles.rainfall[i] = rainfall.getUint16(2 * i, true)
  }
  return tiles
}

/** Les rangs affichables : le rang demandé, puis ses moitiés tant qu'elles restent lisibles. */
export function levelFrequencies(frequency: number): number[] {
  const levels = [frequency]
  for (let f = frequency; f % 2 === 0 && f / 2 >= 16; f /= 2) levels.push(f / 2)
  return levels
}

export function buildLevel(fine: GeodesicGrid, frequency: number): PlanetLevel {
  const grid = frequency === fine.frequency ? fine : buildGeodesicGrid(frequency)
  const sample = grid === fine ? null : samplesIn(fine, grid)
  const { count, centers, triangles } = grid
  const triangleCount = triangles.length / 3

  const positions = new Float32Array(3 * (count + triangleCount))
  positions.set(centers)
  const corner = new Float64Array(3 * triangleCount)
  for (let t = 0; t < triangleCount; t++) {
    const a = 3 * triangles[3 * t], b = 3 * triangles[3 * t + 1], c = 3 * triangles[3 * t + 2]
    const x = centers[a] + centers[b] + centers[c]
    const y = centers[a + 1] + centers[b + 1] + centers[c + 1]
    const z = centers[a + 2] + centers[b + 2] + centers[c + 2]
    const length = Math.sqrt(x * x + y * y + z * z)
    corner[3 * t] = x / length
    corner[3 * t + 1] = y / length
    corner[3 * t + 2] = z / length
  }
  positions.set(corner, 3 * count)

  const tileIds = new Uint32Array(count + triangleCount)
  for (let i = 0; i < count; i++) tileIds[i] = sample ? sample[i] : i

  // Les triangles autour de chaque tuile, rangés dans le sens direct vu de l'extérieur.
  const around = new Int32Array(6 * count).fill(-1)
  const degree = new Uint8Array(count)
  for (let t = 0; t < triangleCount; t++)
    for (let k = 0; k < 3; k++) {
      const tile = triangles[3 * t + k]
      around[6 * tile + degree[tile]++] = t
    }

  const perChunk = new Uint32Array(CHUNK_COUNT)
  for (let i = 0; i < count; i++) perChunk[grid.chunk[i]] += 3 * degree[i]
  const chunkRanges = new Uint32Array(2 * CHUNK_COUNT)
  const cursor = new Uint32Array(CHUNK_COUNT)
  let first = 0
  for (let c = 0; c < CHUNK_COUNT; c++) {
    chunkRanges[2 * c] = first
    chunkRanges[2 * c + 1] = perChunk[c]
    cursor[c] = first
    first += perChunk[c]
  }

  const indices = new Uint32Array(first)
  const sums = new Float64Array(3 * CHUNK_COUNT)
  const angles = new Float64Array(6)
  const ring = new Int32Array(6)
  for (let tile = 0; tile < count; tile++) {
    const cx = centers[3 * tile], cy = centers[3 * tile + 1], cz = centers[3 * tile + 2]
    // Repère tangent (u, v), v = centre × u, pour ranger les coins par angle.
    let ux = 0, uy = 0, uz = 0
    if (Math.abs(cy) < 0.9) { ux = cz; uz = -cx } else { uy = -cz; uz = cy }
    const ul = Math.sqrt(ux * ux + uy * uy + uz * uz)
    ux /= ul; uy /= ul; uz /= ul
    const vx = cy * uz - cz * uy, vy = cz * ux - cx * uz, vz = cx * uy - cy * ux

    const n = degree[tile]
    for (let k = 0; k < n; k++) {
      const t = around[6 * tile + k]
      const px = corner[3 * t], py = corner[3 * t + 1], pz = corner[3 * t + 2]
      const angle = Math.atan2(px * vx + py * vy + pz * vz, px * ux + py * uy + pz * uz)
      let slot = k
      for (; slot > 0 && angles[slot - 1] > angle; slot--) {
        angles[slot] = angles[slot - 1]
        ring[slot] = ring[slot - 1]
      }
      angles[slot] = angle
      ring[slot] = t
    }

    const chunk = grid.chunk[tile]
    let at = cursor[chunk]
    for (let k = 0; k < n; k++) {
      indices[at++] = count + ring[k]
      indices[at++] = count + ring[(k + 1) % n]
      indices[at++] = tile
    }
    cursor[chunk] = at
    sums[3 * chunk] += cx
    sums[3 * chunk + 1] += cy
    sums[3 * chunk + 2] += cz
  }

  const chunkBounds = new Float32Array(4 * CHUNK_COUNT)
  const lowest = new Float64Array(CHUNK_COUNT).fill(1)
  for (let c = 0; c < CHUNK_COUNT; c++) {
    const x = sums[3 * c], y = sums[3 * c + 1], z = sums[3 * c + 2]
    const length = Math.sqrt(x * x + y * y + z * z) || 1
    chunkBounds.set([x / length, y / length, z / length], 4 * c)
  }
  for (let tile = 0; tile < count; tile++) {
    const c = grid.chunk[tile]
    for (let k = 0; k < degree[tile]; k++) {
      const t = around[6 * tile + k]
      const d = chunkBounds[4 * c] * corner[3 * t] + chunkBounds[4 * c + 1] * corner[3 * t + 1] + chunkBounds[4 * c + 2] * corner[3 * t + 2]
      if (d < lowest[c]) lowest[c] = d
    }
  }
  for (let c = 0; c < CHUNK_COUNT; c++) chunkBounds[4 * c + 3] = Math.acos(Math.max(-1, Math.min(1, lowest[c])))

  return { frequency, tileCount: count, positions, tileIds, indices, chunkBounds, chunkRanges, neighbors: neighborsOf(grid) }
}

/**
 * La tuile dont le centre est le plus proche du point p de la sphère : on avance de voisine en
 * voisine tant que l'on se rapproche. Quelques pas depuis une tuile proche, même sur des millions.
 */
export function nearestTile(level: PlanetLevel, p: ArrayLike<number>, start = 0): number {
  const { positions, neighbors } = level
  const closeness = (i: number) => positions[3 * i] * p[0] + positions[3 * i + 1] * p[1] + positions[3 * i + 2] * p[2]
  let best = start
  let score = closeness(best)
  for (let improved = true; improved;) {
    improved = false
    const from = best
    for (let k = 6 * from; k < 6 * from + 6; k++) {
      const next = neighbors[k]
      if (next < 0) continue
      const d = closeness(next)
      if (d > score) {
        score = d
        best = next
        improved = true
      }
    }
  }
  return best
}

/**
 * Attributs de chaque tuile du rang le plus fin, en RGBA8 : biome, hauteur (terre : 0 à 5 km,
 * eau : profondeur de 0 à 4 km), ombrage du relief, éclairé depuis le nord-ouest, et plaque.
 */
export function tileTexture(tiles: PlanetTiles, grid: GeodesicGrid, neighbors: Int32Array) {
  const height = Math.ceil(tiles.count / TEXTURE_WIDTH)
  const pixels = new Uint8Array(4 * TEXTURE_WIDTH * height)
  const c = grid.centers
  // La mer est plate ; un lac a sa propre altitude.
  const land = (i: number) => (tiles.biome[i] === 3 ? 0 : Math.max(0, tiles.elevation[i]))
  for (let i = 0; i < tiles.count; i++) {
    const water = WATER_BIOMES.has(tiles.biome[i])
    const level = water ? -tiles.elevation[i] / 4000 : tiles.elevation[i] / 5000
    let shade = 0.5
    if (!water) {
      const px = c[3 * i], py = c[3 * i + 1], pz = c[3 * i + 2]
      let ex = pz, ez = -px
      const el = Math.sqrt(ex * ex + ez * ez)
      if (el > 1e-9) { ex /= el; ez /= el } else { ex = 1; ez = 0 }
      const nx = py * ez, ny = pz * ex - px * ez, nz = -py * ex // nord = p × est
      // Vers la lumière : nord-ouest.
      const lx = (nx - ex) / Math.SQRT2, ly = ny / Math.SQRT2, lz = (nz - ez) / Math.SQRT2
      let slope = 0
      for (let k = 0; k < 6; k++) {
        const n = neighbors[6 * i + k]
        if (n < 0) continue
        const dx = c[3 * n] - px, dy = c[3 * n + 1] - py, dz = c[3 * n + 2] - pz
        const dl = Math.sqrt(dx * dx + dy * dy + dz * dz)
        slope += ((land(n) - land(i)) / 1000) * ((dx * lx + dy * ly + dz * lz) / dl)
      }
      // Une pente qui monte vers la lumière s'en détourne. Les écarts rétrécissent avec la grille.
      shade = 0.5 - slope * 0.12 * (grid.frequency / 16)
    }
    const at = 4 * i
    pixels[at] = tiles.biome[i]
    pixels[at + 1] = Math.round(255 * Math.max(0, Math.min(1, level)))
    pixels[at + 2] = Math.round(255 * Math.max(0, Math.min(1, shade)))
    pixels[at + 3] = tiles.plate[i] & 31
  }
  return { pixels, width: TEXTURE_WIDTH, height }
}

/** Flottants par ruban : départ, arrivée, largeur (0 à 1) et couleur (0 rivière, puis la frontière). */
export const SEGMENT_FLOATS = 8

/**
 * Chaque rivière va du centre de sa tuile à celui de la tuile qui la reçoit. Quand c'est de l'eau,
 * elle s'arrête au rivage, à mi-chemin ; d'un lac, elle sort par la rive.
 */
export function riverSegments(tiles: PlanetTiles, grid: GeodesicGrid, neighbors: Int32Array): Float32Array {
  const c = grid.centers
  const water = (i: number) => WATER_BIOMES.has(tiles.biome[i])
  const centre = (i: number) => [c[3 * i], c[3 * i + 1], c[3 * i + 2]]
  const shore = (a: number, b: number) => {
    const middle = centre(a).map((x, axis) => x + c[3 * b + axis])
    const length = Math.hypot(...middle)
    return middle.map((x) => x / length)
  }
  const segments: number[] = []
  for (let i = 0; i < tiles.count; i++) {
    if (tiles.downstream[i] === 255) continue
    const to = neighbors[6 * i + tiles.downstream[i]]
    if (!water(i) && tiles.river[i] > 0)
      segments.push(...centre(i), ...(water(to) ? shore(i, to) : centre(to)), tiles.river[i] / 255, 0)
    else if (water(i) && !water(to) && tiles.river[to] > 0)
      segments.push(...shore(i, to), ...centre(to), tiles.river[to] / 255, 0)
  }
  return new Float32Array(segments)
}

/** Les bords communs à deux plaques : le côté d'hexagone entre deux tuiles de plaques différentes. */
export function boundarySegments(tiles: PlanetTiles, grid: GeodesicGrid): Float32Array {
  const { triangles, centers } = grid
  const corner = (t: number) => {
    const a = 3 * triangles[3 * t], b = 3 * triangles[3 * t + 1], d = 3 * triangles[3 * t + 2]
    const x = centers[a] + centers[b] + centers[d]
    const y = centers[a + 1] + centers[b + 1] + centers[d + 1]
    const z = centers[a + 2] + centers[b + 2] + centers[d + 2]
    const length = Math.hypot(x, y, z)
    return [x / length, y / length, z / length]
  }
  const segments: number[] = []
  const first = new Map<number, number>()
  for (let t = 0; t < triangles.length / 3; t++) {
    for (let k = 0; k < 3; k++) {
      const a = triangles[3 * t + k], b = triangles[3 * t + ((k + 1) % 3)]
      if ((tiles.plate[a] & 31) === (tiles.plate[b] & 31)) continue
      const key = Math.min(a, b) * tiles.count + Math.max(a, b)
      const other = first.get(key)
      if (other === undefined) {
        first.set(key, t)
        continue
      }
      // La plus marquée des deux tuiles : convergente avant divergente avant coulissante.
      const kind = Math.min(tiles.plate[a] >> 5 || 3, tiles.plate[b] >> 5 || 3)
      segments.push(...corner(other), ...corner(t), 1, kind)
    }
  }
  return new Float32Array(segments)
}

export interface PreparedPlanet {
  tiles: PlanetTiles
  rivers: Float32Array
  boundaries: Float32Array
  /** Du plus fin au plus grossier */
  levels: PlanetLevel[]
  texture: { pixels: Uint8Array; width: number; height: number }
}

/** Tout ce qu'il faut pour afficher la planète reçue du moteur. */
export function preparePlanet(payload: PlanetPayload): PreparedPlanet {
  const tiles = decodePlanet(payload)
  const fine = buildGeodesicGrid(tiles.frequency)
  if (fine.count !== tiles.count) throw new Error(`Planète incohérente : ${tiles.count} tuiles au rang ${tiles.frequency}`)
  const levels = levelFrequencies(tiles.frequency).map((frequency) => buildLevel(fine, frequency))
  const neighbors = levels[0].neighbors
  return {
    tiles,
    levels,
    texture: tileTexture(tiles, fine, neighbors),
    rivers: riverSegments(tiles, fine, neighbors),
    boundaries: boundarySegments(tiles, fine)
  }
}
