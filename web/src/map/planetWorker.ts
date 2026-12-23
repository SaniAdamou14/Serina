/** Prépare la planète hors du fil principal : une grosse planète ne fige pas l'interface. */
import { PlanetPayload, PreparedPlanet, preparePlanet } from './planetMesh'

export type PlanetWorkerReply = { planet: PreparedPlanet } | { error: string }

const worker = self as unknown as Worker

worker.onmessage = (event: MessageEvent<PlanetPayload>) => {
  try {
    const planet = preparePlanet(event.data)
    // Les tableaux changent de propriétaire au lieu d'être recopiés.
    const buffers = new Set<ArrayBufferLike>([planet.texture.pixels.buffer, planet.rivers.buffer, planet.boundaries.buffer])
    for (const array of Object.values(planet.tiles)) if (ArrayBuffer.isView(array)) buffers.add(array.buffer)
    for (const level of planet.levels)
      for (const array of Object.values(level)) if (ArrayBuffer.isView(array)) buffers.add(array.buffer)
    worker.postMessage({ planet } satisfies PlanetWorkerReply, [...buffers] as Transferable[])
  } catch (error) {
    worker.postMessage({ error: (error as Error).message } satisfies PlanetWorkerReply)
  }
}
