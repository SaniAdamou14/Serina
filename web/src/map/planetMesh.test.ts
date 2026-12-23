import { describe, expect, it } from 'vitest'
import { CHUNK_COUNT } from './geodesicGrid'
import { decodePlanet, levelFrequencies, nearestTile, PlanetPayload, preparePlanet, SEGMENT_FLOATS, WATER_BIOMES } from './planetMesh'

const base64 = (bytes: Uint8Array) => btoa(String.fromCharCode(...bytes))

/** Une planète comme le moteur l'envoie : biome et altitude tirés du numéro de tuile. */
function payload(frequency: number): PlanetPayload {
  const count = 10 * frequency * frequency + 2
  const biome = new Uint8Array(count).map((_, i) => i % 10)
  const elevation = new DataView(new ArrayBuffer(2 * count))
  const rainfall = new DataView(new ArrayBuffer(2 * count))
  const temperature = new Int8Array(count).map((_, i) => (i % 60) - 30)
  for (let i = 0; i < count; i++) {
    elevation.setInt16(2 * i, (i % 7000) - 4000, true)
    rainfall.setUint16(2 * i, i % 3000, true)
  }
  // Deux plaques, de part et d'autre de l'équateur des numéros ; une rivière toutes les 7 tuiles.
  const plate = new Uint8Array(count).map((_, i) => (i < count / 2 ? 0 : 1) | (1 << 5))
  const river = new Uint8Array(count).map((_, i) => (i % 7 === 0 ? 200 : 0))
  const downstream = new Uint8Array(count).map((_, i) => (i % 7 === 0 ? 2 : 255))
  return {
    frequency,
    tileCount: count,
    home: 5,
    biome: base64(biome),
    elevation: base64(new Uint8Array(elevation.buffer)),
    temperature: base64(new Uint8Array(temperature.buffer)),
    rainfall: base64(new Uint8Array(rainfall.buffer)),
    river: base64(river),
    downstream: base64(downstream),
    plate: base64(plate)
  }
}

describe('the planet sent by the engine', () => {
  it('is decoded field by field', () => {
    const tiles = decodePlanet(payload(4))
    expect(tiles.count).toBe(162)
    expect(tiles.biome[13]).toBe(3)
    expect(tiles.elevation[1]).toBe(-3999)
    expect(tiles.temperature[1]).toBe(-29)
    expect(tiles.rainfall[100]).toBe(100)
  })

  it('refuses a truncated planet', () => {
    expect(() => decodePlanet({ ...payload(4), tileCount: 200 })).toThrow()
  })

  it('halves the grid for each level of detail, down to a readable one', () => {
    expect(levelFrequencies(128)).toEqual([128, 64, 32, 16])
    expect(levelFrequencies(100)).toEqual([100, 50, 25])
    expect(levelFrequencies(16)).toEqual([16])
  })

  it('draws every tile exactly once per level, in chunks that contain it', () => {
    const planet = preparePlanet(payload(32))
    expect(planet.levels.map((l) => l.frequency)).toEqual([32, 16])
    for (const level of planet.levels) {
      const n = level.tileCount
      const drawn = new Uint8Array(n)
      let covered = 0
      for (let c = 0; c < CHUNK_COUNT; c++) {
        const first = level.chunkRanges[2 * c], count = level.chunkRanges[2 * c + 1]
        expect(first).toBe(covered)
        covered += count
        const [x, y, z, radius] = level.chunkBounds.subarray(4 * c, 4 * c + 4)
        for (let i = first; i < first + count; i += 3) {
          const tile = level.indices[i + 2]
          expect(tile).toBeLessThan(n)
          drawn[tile]++
          for (const corner of [level.indices[i], level.indices[i + 1]]) {
            const p = level.positions.subarray(3 * corner, 3 * corner + 3)
            const angle = Math.acos(Math.min(1, x * p[0] + y * p[1] + z * p[2]))
            expect(angle).toBeLessThanOrEqual(radius + 1e-3)
          }
        }
      }
      expect(covered).toBe(level.indices.length)
      // Un hexagone dessine six triangles, un pentagone cinq.
      let pentagons = 0
      for (let tile = 0; tile < n; tile++) {
        expect([5, 6]).toContain(drawn[tile])
        if (drawn[tile] === 5) pentagons++
      }
      expect(pentagons).toBe(12)
    }
  })

  it('walks to the tile nearest a point, from anywhere', () => {
    const [level] = preparePlanet(payload(24)).levels
    const dot = (i: number, p: number[]) => level.positions[3 * i] * p[0] + level.positions[3 * i + 1] * p[1] + level.positions[3 * i + 2] * p[2]
    let seed = 1
    const random = () => (seed = (seed * 48271) % 2147483647) / 2147483647
    for (let n = 0; n < 300; n++) {
      const v = [random() - 0.5, random() - 0.5, random() - 0.5]
      const length = Math.hypot(...v)
      const p = v.map((x) => x / length)
      let best = 0
      for (let i = 1; i < level.tileCount; i++) if (dot(i, p) > dot(best, p)) best = i
      expect(nearestTile(level, p, Math.floor(random() * level.tileCount))).toBe(best)
    }
  })

  it('draws each river from tile to tile, stopping at shores and leaving lakes by them', () => {
    const count = 2562
    const planet = preparePlanet({
      ...payload(16),
      river: base64(new Uint8Array(count).fill(200)),
      downstream: base64(new Uint8Array(count).fill(2))
    })
    const [level] = planet.levels
    const centre = (i: number) => Array.from(level.positions.subarray(3 * i, 3 * i + 3))
    const shore = (a: number, b: number) => {
      const middle = centre(a).map((x, axis) => x + centre(b)[axis])
      return middle.map((x) => x / Math.hypot(...middle))
    }
    const water = (i: number) => WATER_BIOMES.has(planet.tiles.biome[i])
    const expected: number[][] = []
    const cases = new Set<string>()
    for (let i = 0; i < count; i++) {
      const to = level.neighbors[6 * i + 2]
      if (!water(i)) {
        expected.push([...centre(i), ...(water(to) ? shore(i, to) : centre(to))])
        cases.add(water(to) ? 'mouth' : 'land')
      } else if (!water(to)) {
        expected.push([...shore(i, to), ...centre(to)])
        cases.add('outflow')
      }
    }
    expect(cases.size).toBe(3)
    expect(planet.rivers.length / SEGMENT_FLOATS).toBe(expected.length)
    for (let s = 0; s < expected.length; s += 11)
      expected[s].forEach((value, k) => expect(planet.rivers[SEGMENT_FLOATS * s + k]).toBeCloseTo(value, 6))
  })

  it('draws the borders between plates', () => {
    const planet = preparePlanet(payload(16))
    const [level] = planet.levels
    // Un bord par paire de voisines de plaques différentes, au milieu des deux tuiles.
    let pairs = 0
    for (let i = 0; i < level.tileCount; i++)
      for (let k = 0; k < 6; k++) {
        const n = level.neighbors[6 * i + k]
        if (n > i && (planet.tiles.plate[i] & 31) !== (planet.tiles.plate[n] & 31)) pairs++
      }
    expect(planet.boundaries.length / SEGMENT_FLOATS).toBe(pairs)
    expect(planet.boundaries[7]).toBe(1)
  })

  it('keeps in the coarse level the colour of the fine tile at the same place', () => {
    const planet = preparePlanet(payload(32))
    const [fine, coarse] = planet.levels
    for (let tile = 0; tile < coarse.tileCount; tile += 37) {
      const sample = coarse.tileIds[tile]
      for (let axis = 0; axis < 3; axis++)
        expect(fine.positions[3 * sample + axis]).toBeCloseTo(coarse.positions[3 * tile + axis], 6)
      expect(planet.texture.pixels[4 * sample]).toBe(planet.tiles.biome[sample])
    }
  })
})
