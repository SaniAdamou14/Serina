/**
 * Le terrain tel que le shader le dessine (shaders.ts, TERRAIN_FRAGMENT), recalculé ici pour poser
 * les créatures du bon côté du rivage.
 *
 * Le moteur place chaque créature dans sa case ; à l'écran, les bords des cases ondulent de
 * plusieurs unités. Sans correction, un poisson près du bord de sa case apparaît sur la rive.
 */

/** Couches de sol du terrain : voir BIOME_LAYERS dans WorldMap.tsx. */
export const WETLAND_LAYER = 3
export const WATER_LAYER_MIN = 7

/** Mares de marécage, les mêmes que dans le shader. */
export const POOL_FREQUENCY = 0.2
export const POOL_OFFSET = 61
export const POOL_LEVEL = 0.5

export interface ShoreWorld {
  gridWidth: number
  gridHeight: number
  cellSize: number
  layers: Uint8Array
}

export type Habitat = 'water' | 'land'

/**
 * Le milieu où dessiner une créature, comme include/Serina/Habitat.hpp : poissons et cnidaires dans
 * l'eau, les oiseaux partout (null), les autres sur la terre.
 */
export function habitatOf(biologicalType: number): Habitat | null {
  if (biologicalType === 1 || biologicalType === 4) return 'water'
  return biologicalType === 0 ? null : 'land'
}

export const NOISE_SIZE = 256

/** Les valeurs aléatoires du bruit : le shader les lit dans une texture, et nous ici. */
export const NOISE = Uint8Array.from({ length: NOISE_SIZE * NOISE_SIZE }, (_, i) => {
  let h = (Math.imul(i % NOISE_SIZE, 374761393) + Math.imul(Math.floor(i / NOISE_SIZE), 668265263)) | 0
  h = Math.imul(h ^ (h >>> 13), 1274126177)
  return (h ^ (h >>> 16)) >>> 24
})

/** Comme valueNoise dans le shader : la texture se répète et interpole entre ses valeurs. */
function valueNoise(x: number, y: number): number {
  const ix = Math.floor(x), iy = Math.floor(y)
  const fx = x - ix, fy = y - iy
  const ux = fx * fx * (3 - 2 * fx), uy = fy * fy * (3 - 2 * fy)
  const left = ix & (NOISE_SIZE - 1), right = (ix + 1) & (NOISE_SIZE - 1)
  const top = (iy & (NOISE_SIZE - 1)) * NOISE_SIZE, bottom = ((iy + 1) & (NOISE_SIZE - 1)) * NOISE_SIZE
  const a = NOISE[top + left], b = NOISE[top + right], c = NOISE[bottom + left], d = NOISE[bottom + right]
  return ((a + (b - a) * ux) * (1 - uy) + (c + (d - c) * ux) * uy) / 255
}

export function fbm(x: number, y: number): number {
  let sum = 0, amplitude = 0.5
  for (let i = 0; i < 4; i++) {
    sum += amplitude * valueNoise(x, y)
    x = x * 2.03 + 17
    y = y * 2.03 + 9
    amplitude *= 0.5
  }
  return sum
}

/** Déformation des bords de case au point dessiné (x, y), en unités du monde. */
function warpAt(x: number, y: number, cellSize: number): [number, number] {
  const wx = (fbm(x * 0.045, y * 0.045) - 0.47) * 1.5 + (fbm(x * 0.13 + 5, y * 0.13 + 5) - 0.47) + (fbm(x * 0.6 + 7, y * 0.6 + 7) - 0.47) * 0.25
  const wy = (fbm(x * 0.045 + 41, y * 0.045 + 41) - 0.47) * 1.5 + (fbm(x * 0.13 + 29, y * 0.13 + 29) - 0.47) + (fbm(x * 0.6 + 23, y * 0.6 + 23) - 0.47) * 0.25
  return [wx * cellSize * 0.8, wy * cellSize * 0.8]
}

const smooth = (t: number) => {
  const c = Math.max(0, Math.min(1, t))
  return c * c * (3 - 2 * c)
}

/** Parts d'eau libre et de marécage dessinées au point (x, y), de 0 à 1. */
export function terrainAt(world: ShoreWorld, x: number, y: number): { water: number; marsh: number } {
  const [dx, dy] = warpAt(x, y, world.cellSize)
  const gx = (x + dx) / world.cellSize - 0.5
  const gy = (y + dy) / world.cellSize - 0.5
  const bx = Math.floor(gx), by = Math.floor(gy)
  const wx = smooth(gx - bx + (fbm(x * 0.8 + 3, y * 0.8 + 3) - 0.47) * 0.16)
  const wy = smooth(gy - by + (fbm(x * 0.8 + 19, y * 0.8 + 19) - 0.47) * 0.16)
  let water = 0, marsh = 0
  for (let j = 0; j < 2; j++) {
    for (let i = 0; i < 2; i++) {
      // L'est rejoint l'ouest ; au nord et au sud, le bord se prolonge.
      const cx = (((bx + i) % world.gridWidth) + world.gridWidth) % world.gridWidth
      const cy = Math.max(0, Math.min(world.gridHeight - 1, by + j))
      const layer = world.layers[cy * world.gridWidth + cx]
      const weight = (i ? wx : 1 - wx) * (j ? wy : 1 - wy)
      if (layer >= WATER_LAYER_MIN) water += weight
      else if (layer === WETLAND_LAYER) marsh += weight
    }
  }
  return { water, marsh }
}

const poolDepth = (x: number, y: number) => fbm(x * POOL_FREQUENCY + POOL_OFFSET, y * POOL_FREQUENCY + POOL_OFFSET)

/** Ce point est-il dessiné en eau (lac, mer ou mare), comme par le shader ? */
export function isDrawnWater(world: ShoreWorld, x: number, y: number): boolean {
  const { water, marsh } = terrainAt(world, x, y)
  return water >= 0.5 || (marsh >= 0.6 && poolDepth(x, y) >= POOL_LEVEL + 0.018)
}

/** Une créature de ce milieu peut-elle être dessinée ici sans paraître dans l'autre ? */
function fits(world: ShoreWorld, x: number, y: number, habitat: Habitat): boolean {
  const { water, marsh } = terrainAt(world, x, y)
  if (habitat === 'land') return water <= 0.4
  return water >= 0.6 || (marsh >= 0.63 && poolDepth(x, y) >= POOL_LEVEL + 0.03)
}

/**
 * Pose les créatures sur le terrain dessiné. La position du moteur est gardée quand il y a
 * la place pour son corps ; sinon la créature est avancée jusqu'à la place la plus proche.
 * Une table par milieu, calculée une fois par carte, au pas d'une unité.
 */
export class Shore {
  private nearest = new Map<Habitat, Int32Array>()
  private readonly columns: number
  private readonly rows: number

  constructor(private readonly world: ShoreWorld) {
    this.columns = Math.ceil(world.gridWidth * world.cellSize)
    this.rows = Math.ceil(world.gridHeight * world.cellSize)
  }

  settle(x: number, y: number, habitat: Habitat): [number, number] {
    const ix = Math.min(this.columns - 1, Math.max(0, Math.floor(x)))
    const iy = Math.min(this.rows - 1, Math.max(0, Math.floor(y)))
    const here = iy * this.columns + ix
    const found = this.table(habitat)[here]
    if (found < 0 || found === here) return [x, y]
    const fx = found % this.columns, fy = Math.floor(found / this.columns)
    return [Math.min(fx + 0.9, Math.max(fx + 0.1, x)), Math.min(fy + 0.9, Math.max(fy + 0.1, y))]
  }

  /** Pour chaque carré d'une unité, le carré le plus proche où la créature a toute sa place. */
  private table(habitat: Habitat): Int32Array {
    const known = this.nearest.get(habitat)
    if (known) return known
    const { columns, rows } = this
    const open = Uint8Array.from({ length: columns * rows }, (_, i) =>
      fits(this.world, (i % columns) + 0.5, Math.floor(i / columns) + 0.5, habitat) ? 1 : 0)
    // La place : le carré et ses voisins conviennent tous, soit 3 × 3 unités.
    const roomy = (i: number) => {
      const x = i % columns, y = Math.floor(i / columns)
      for (let ny = Math.max(0, y - 1); ny <= Math.min(rows - 1, y + 1); ny++) {
        for (let nx = Math.max(0, x - 1); nx <= Math.min(columns - 1, x + 1); nx++) {
          if (!open[ny * columns + nx]) return false
        }
      }
      return true
    }
    const source = new Int32Array(columns * rows).fill(-1)
    const queue: number[] = []
    for (let i = 0; i < source.length; i++) {
      if (roomy(i)) {
        source[i] = i
        queue.push(i)
      }
    }
    const distance = (a: number, b: number) =>
      ((a % columns) - (b % columns)) ** 2 + (Math.floor(a / columns) - Math.floor(b / columns)) ** 2
    // Chaque place gagne ses voisins tant qu'elle en est la plus proche.
    for (let head = 0; head < queue.length; head++) {
      const from = source[queue[head]]
      const x = queue[head] % columns, y = Math.floor(queue[head] / columns)
      for (let ny = Math.max(0, y - 1); ny <= Math.min(rows - 1, y + 1); ny++) {
        for (let nx = Math.max(0, x - 1); nx <= Math.min(columns - 1, x + 1); nx++) {
          const j = ny * columns + nx
          if (source[j] < 0 || distance(j, from) < distance(j, source[j])) {
            source[j] = from
            queue.push(j)
          }
        }
      }
    }
    this.nearest.set(habitat, source)
    return source
  }
}
