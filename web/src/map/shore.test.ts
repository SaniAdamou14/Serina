import { describe, expect, it } from 'vitest'
import { fbm, habitatOf, isDrawnWater, Shore, ShoreWorld, terrainAt, WETLAND_LAYER } from './shore'

const GRASS = 0
const LAKE = 7

/** Une carte comme celle du jeu : un bras d'eau sinueux, une case d'eau isolée, un marécage. */
const rows = [
  'GGGGGGGGGGGG',
  'GWWGGGGGGMMG',
  'GWWWGGGGGMMG',
  'GGWWGGGGGMMG',
  'GGGWGGGGGGGG',
  'GGGWWGGGGGGG',
  'GGGGWGGGWGGG',
  'GGGGWWGGGGGG',
  'GGGGGGGGGGGG'
]
const world: ShoreWorld = {
  gridWidth: 12,
  gridHeight: 9,
  cellSize: 10,
  layers: Uint8Array.from(rows.join(''), (c) => (c === 'W' ? LAKE : c === 'M' ? WETLAND_LAYER : GRASS))
}

/** Des positions de moteur au hasard dans les cases d'une couche. */
function positions(layer: number, count: number): [number, number][] {
  const cells = [...world.layers.keys()].filter((i) => world.layers[i] === layer)
  let seed = 7
  const random = () => (seed = (seed * 48271) % 2147483647) / 2147483647
  return Array.from({ length: count }, () => {
    const cell = cells[Math.floor(random() * cells.length)]
    return [(cell % 12 + random()) * 10, (Math.floor(cell / 12) + random()) * 10]
  })
}

/** Le corps d'une créature : son centre et ce qui l'entoure à une unité près. */
const body = ([x, y]: [number, number]): [number, number][] => [[x, y], [x - 0.9, y], [x + 0.9, y], [x, y - 0.7], [x, y + 0.7]]

describe('shore', () => {
  it('draws the whole body of every fish in open water or in a marsh pool', () => {
    const shore = new Shore(world)
    const engine = [...positions(LAKE, 600), ...positions(WETLAND_LAYER, 200)]
    const outOfWater = (p: [number, number]) => body(p).some(([x, y]) => !isDrawnWater(world, x, y))
    // Sans correction, une part des poissons paraîtrait sur la terre.
    expect(engine.filter(outOfWater).length).toBeGreaterThan(100)
    const settled = engine.map(([x, y]) => shore.settle(x, y, 'water'))
    expect(settled.filter(outOfWater).length).toBeLessThan(engine.length / 100)
    const moves = settled.map(([x, y], i) => Math.hypot(x - engine[i][0], y - engine[i][1]))
    expect(Math.max(...moves)).toBeLessThan(2 * world.cellSize)
  })

  it('keeps land animals out of the drawn lakes', () => {
    const shore = new Shore(world)
    for (const [x, y] of positions(GRASS, 600)) {
      const [dx, dy] = shore.settle(x, y, 'land')
      expect(terrainAt(world, dx, dy).water).toBeLessThan(0.5)
      expect(Math.hypot(dx - x, dy - y)).toBeLessThan(2 * world.cellSize)
    }
  })

  it('leaves a creature that is already well placed where the engine put it', () => {
    const shore = new Shore(world)
    expect(shore.settle(105, 5, 'land')).toEqual([105, 5])
  })

  it('matches the habitats of the engine', () => {
    expect([0, 1, 2, 3, 4, 7].map(habitatOf)).toEqual([null, 'water', 'land', 'land', 'water', 'land'])
  })

  it('keeps its noise identical to the shader', () => {
    // Accord vérifié avec la carte graphique sur 43 200 points : ces valeurs changent avec le bruit.
    expect(fbm(0.5, 0.5)).toBeCloseTo(0.5793950029568237, 12)
    expect(fbm(3.25, 7.75)).toBeCloseTo(0.35911990485249007, 12)
    expect(fbm(41.1, 12.9)).toBeCloseTo(0.43940551541605494, 12)
  })
})
