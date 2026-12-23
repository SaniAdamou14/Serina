import { describe, expect, it } from 'vitest'
import { buildGeodesicGrid, neighborsOf, samplesIn } from './geodesicGrid'

/** FNV-1a sur les octets, comme dans tests/test_planet.cpp. */
function fnv1a(hash: number, view: ArrayBufferView): number {
  const bytes = new Uint8Array(view.buffer, view.byteOffset, view.byteLength)
  for (let i = 0; i < bytes.length; i++) hash = Math.imul(hash ^ bytes[i], 16777619) >>> 0
  return hash
}

describe('the geodesic grid rebuilt in the browser', () => {
  it('numbers and places its tiles exactly as the engine does', () => {
    const grid = buildGeodesicGrid(4)
    let hash = 2166136261
    for (let tile = 0; tile < grid.count; tile++) hash = fnv1a(hash, grid.centers.subarray(3 * tile, 3 * tile + 3))
    for (let i = 0; i < grid.triangles.length; i += 3) hash = fnv1a(hash, grid.triangles.subarray(i, i + 3))
    // L'empreinte épinglée dans tests/test_planet.cpp pour le rang 4.
    expect(hash).toBe(0x23f36730)
  })

  it('has twelve pentagons and hexagons everywhere else', () => {
    const grid = buildGeodesicGrid(8)
    expect(grid.count).toBe(642)
    const neighbors = neighborsOf(grid)
    let pentagons = 0
    for (let tile = 0; tile < grid.count; tile++) if (neighbors[6 * tile + 5] < 0) pentagons++
    expect(pentagons).toBe(12)
  })

  it('finds each coarse tile again in a finer grid', () => {
    const fine = buildGeodesicGrid(32)
    const coarse = buildGeodesicGrid(8)
    const samples = samplesIn(fine, coarse)
    expect(new Set(samples).size).toBe(coarse.count)
    for (let tile = 0; tile < coarse.count; tile++)
      for (let axis = 0; axis < 3; axis++)
        expect(fine.centers[3 * samples[tile] + axis]).toBeCloseTo(coarse.centers[3 * tile + axis], 12)
  })
})
