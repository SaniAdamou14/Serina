/**
 * La grille géodésique de la planète, reconstruite comme le moteur la construit
 * (include/Serina/Planet.hpp, buildGrid) : mêmes faces et mêmes boucles, donc les mêmes numéros
 * de tuile et les mêmes centres au bit près. Le moteur n'a ainsi que quelques octets par tuile à
 * envoyer. geodesicGrid.test.ts compare à l'empreinte épinglée dans tests/test_planet.cpp.
 */
export interface GeodesicGrid {
  frequency: number
  /** 10·rang² + 2 */
  count: number
  /** x, y, z de chaque tuile, sur la sphère de rayon 1 */
  centers: Float64Array
  /** Trois tuiles par triangle */
  triangles: Int32Array
  /** Paquet spatial de chaque tuile (face de l'icosaèdre et position dans la face) */
  chunk: Uint16Array
  /** Clé entière exacte de chaque sommet vers sa tuile, pour relier deux rangs */
  index: Map<number, number>
}

const PHI = (1 + Math.sqrt(5)) / 2
const ICOSAHEDRON = [
  [-1, PHI, 0], [1, PHI, 0], [-1, -PHI, 0], [1, -PHI, 0],
  [0, -1, PHI], [0, 1, PHI], [0, -1, -PHI], [0, 1, -PHI],
  [PHI, 0, -1], [PHI, 0, 1], [-PHI, 0, -1], [-PHI, 0, 1]
]
const FACES = [
  [0, 11, 5], [0, 5, 1], [0, 1, 7], [0, 7, 10], [0, 10, 11],
  [1, 5, 9], [5, 11, 4], [11, 10, 2], [10, 7, 6], [7, 1, 8],
  [3, 9, 4], [3, 4, 2], [3, 2, 6], [3, 6, 8], [3, 8, 9],
  [4, 9, 5], [2, 4, 11], [6, 2, 10], [8, 6, 7], [9, 8, 1]
]
const CHUNK_SPLIT = 4
export const CHUNK_COUNT = 20 * CHUNK_SPLIT * CHUNK_SPLIT

export function buildGeodesicGrid(k: number): GeodesicGrid {
  const count = 10 * k * k + 2
  const centers = new Float64Array(3 * count)
  const triangles = new Int32Array(3 * 20 * k * k)
  const chunk = new Uint16Array(count)
  const index = new Map<number, number>()
  let tiles = 0

  // Mêmes poids entiers et même tri que le moteur : un sommet partagé a la même clé sur chaque face.
  const vertex = (a: number, b: number, c: number, wa: number, wb: number, wc: number, chunkId: number) => {
    let p0 = a, w0 = wa, p1 = b, w1 = wb, p2 = c, w2 = wc
    if (p0 > p1) { [p0, p1] = [p1, p0];[w0, w1] = [w1, w0] }
    if (p1 > p2) { [p1, p2] = [p2, p1];[w1, w2] = [w2, w1] }
    if (p0 > p1) { [p0, p1] = [p1, p0];[w0, w1] = [w1, w0] }
    let key = 0
    if (w0 > 0) key = key * 65536 + (p0 + 1) * 1024 + w0
    if (w1 > 0) key = key * 65536 + (p1 + 1) * 1024 + w1
    if (w2 > 0) key = key * 65536 + (p2 + 1) * 1024 + w2
    const known = index.get(key)
    if (known !== undefined) return known
    const va = ICOSAHEDRON[a], vb = ICOSAHEDRON[b], vc = ICOSAHEDRON[c]
    const x = va[0] * wa + vb[0] * wb + vc[0] * wc
    const y = va[1] * wa + vb[1] * wb + vc[1] * wc
    const z = va[2] * wa + vb[2] * wb + vc[2] * wc
    const length = Math.sqrt(x * x + y * y + z * z)
    centers[3 * tiles] = x / length
    centers[3 * tiles + 1] = y / length
    centers[3 * tiles + 2] = z / length
    chunk[tiles] = chunkId
    index.set(key, tiles)
    return tiles++
  }

  let t = 0
  const push = (a: number, b: number, c: number) => {
    triangles[t++] = a
    triangles[t++] = b
    triangles[t++] = c
  }
  const slice = (i: number) => Math.min(CHUNK_SPLIT - 1, Math.floor((i * CHUNK_SPLIT) / k))
  FACES.forEach(([a, b, c], face) => {
    const at = (i: number, j: number) =>
      vertex(a, b, c, k - i - j, i, j, face * CHUNK_SPLIT * CHUNK_SPLIT + slice(i) * CHUNK_SPLIT + slice(j))
    for (let i = 0; i < k; i++) {
      for (let j = 0; i + j < k; j++) {
        const p = at(i, j), q = at(i + 1, j), r = at(i, j + 1)
        push(p, q, r)
        if (i + j < k - 1) {
          const s = at(i + 1, j + 1)
          push(q, s, r)
        }
      }
    }
  })
  return { frequency: k, count, centers, triangles, chunk, index }
}

/** Pour chaque tuile de la grille grossière, la tuile de la grille fine au même endroit. */
export function samplesIn(fine: GeodesicGrid, coarse: GeodesicGrid): Uint32Array {
  const factor = fine.frequency / coarse.frequency
  const samples = new Uint32Array(coarse.count)
  coarse.index.forEach((tile, key) => {
    // Les mêmes sommets avec des poids multipliés donnent la clé de la grille fine.
    let rest = key, fineKey = 0, shift = 1
    while (rest > 0) {
      const part = rest % 65536
      rest = Math.floor(rest / 65536)
      const vertex = Math.floor(part / 1024)
      fineKey += (vertex * 1024 + (part % 1024) * factor) * shift
      shift *= 65536
    }
    samples[tile] = fine.index.get(fineKey)!
  })
  return samples
}

/** Six voisines par tuile, rangées par numéro comme dans le moteur ; -1 pour les pentagones. */
export function neighborsOf(grid: GeodesicGrid): Int32Array {
  const neighbors = new Int32Array(6 * grid.count).fill(-1)
  const add = (from: number, to: number) => {
    let slot = 6 * from
    for (; slot < 6 * from + 6 && neighbors[slot] >= 0; slot++) if (neighbors[slot] === to) return
    neighbors[slot] = to
  }
  const t = grid.triangles
  for (let i = 0; i < t.length; i += 3) {
    add(t[i], t[i + 1]); add(t[i + 1], t[i])
    add(t[i + 1], t[i + 2]); add(t[i + 2], t[i + 1])
    add(t[i + 2], t[i]); add(t[i], t[i + 2])
  }
  for (let tile = 0; tile < grid.count; tile++) {
    const list = neighbors.subarray(6 * tile, 6 * tile + 6)
    const degree = list[5] < 0 ? 5 : 6
    list.subarray(0, degree).sort()
  }
  return neighbors
}
