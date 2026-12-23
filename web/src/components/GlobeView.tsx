import { useEffect, useRef, useState } from 'react'
import { apiService } from '@services/ApiService'
import { BIOME_NAMES, GlobeRenderer } from '../map/globeRenderer'
import { BOUNDARY_NAMES, PlanetPayload, PreparedPlanet, WATER_BIOMES } from '../map/planetMesh'
import type { PlanetWorkerReply } from '../map/planetWorker'

interface GlobeViewProps {
  simulationId: string | number | null
  season: number | undefined
  /** Descendre sur la carte actuelle, celle de la tuile marquée. */
  onOpenHome: () => void
}

/** La planète d'une partie ne change pas : on la garde pour rouvrir le globe sans l'attendre. */
let cached: { id: string; planet: Promise<PreparedPlanet> } | null = null

function prepare(payload: PlanetPayload): Promise<PreparedPlanet> {
  return new Promise((resolve, reject) => {
    const worker = new Worker(new URL('../map/planetWorker.ts', import.meta.url), { type: 'module' })
    worker.onmessage = (event: MessageEvent<PlanetWorkerReply>) => {
      worker.terminate()
      if ('planet' in event.data) resolve(event.data.planet)
      else reject(new Error(event.data.error))
    }
    worker.onerror = (event) => {
      worker.terminate()
      reject(new Error(event.message || 'La préparation de la planète a échoué'))
    }
    worker.postMessage(payload)
  })
}

function loadPlanet(simulationId: string | number): Promise<PreparedPlanet> {
  const id = String(simulationId)
  if (cached?.id === id) return cached.planet
  const planet = apiService.getPlanet(simulationId).then(prepare)
  cached = { id, planet }
  // Un échec ne doit pas rester en cache.
  planet.catch(() => { if (cached?.id === id) cached = null })
  return planet
}

/**
 * La planète façon RimWorld : des milliers à des millions de tuiles générées par le moteur. Seule
 * la tuile marquée a déjà sa carte : chaque tuile aura la sienne plus tard.
 */
export function GlobeView({ simulationId, season, onOpenHome }: GlobeViewProps) {
  const [canvas, setCanvas] = useState<HTMLCanvasElement | null>(null)
  const renderer = useRef<GlobeRenderer | null>(null)
  const [planet, setPlanet] = useState<PreparedPlanet | null>(null)
  const [error, setError] = useState<string | null>(null)
  const [selected, setSelected] = useState<number | null>(null)
  const [notice, setNotice] = useState<string | null>(null)
  const [plates, setPlates] = useState(false)
  const drag = useRef<{ x: number; y: number; moved: boolean } | null>(null)
  const readout = useRef<HTMLDivElement>(null)
  const marker = useRef<HTMLDivElement>(null)

  useEffect(() => {
    if (!canvas) return
    let created: GlobeRenderer | null = null
    try {
      created = new GlobeRenderer(canvas, (e) => setError(e.message))
      renderer.current = created
      created.start().catch((e: Error) => setError(e.message))
      if (import.meta.env.DEV) (window as unknown as { __serinaGlobe?: GlobeRenderer }).__serinaGlobe = created
    } catch (e) {
      setError((e as Error).message)
    }
    return () => {
      created?.destroy()
      renderer.current = null
    }
  }, [canvas])

  useEffect(() => {
    if (!simulationId) return
    let cancelled = false
    setSelected(null) // le numéro d'une tuile n'a de sens que sur sa planète
    loadPlanet(simulationId)
      .then((data) => !cancelled && setPlanet(data))
      .catch((e: Error) => !cancelled && setError(e.message))
    return () => {
      cancelled = true
    }
  }, [simulationId])

  useEffect(() => {
    if (!planet) return
    renderer.current?.setPlanet(planet)
    renderer.current?.focusTile(planet.tiles.home)
  }, [planet, canvas])
  useEffect(() => {
    renderer.current?.setSelection(selected)
  }, [selected, canvas])
  useEffect(() => {
    renderer.current?.setPlates(plates)
  }, [plates, canvas])
  useEffect(() => {
    if (season !== undefined) renderer.current?.setSeason(season)
  }, [season, canvas])

  // Le repère de la carte suit la tuile marquée, et disparaît quand elle passe de l'autre côté.
  useEffect(() => {
    let handle = 0
    const follow = () => {
      handle = requestAnimationFrame(follow)
      const el = marker.current
      if (!el || !planet) return
      const at = renderer.current?.project(planet.tiles.home)
      el.style.display = at ? 'block' : 'none'
      if (at) el.style.transform = `translate(${at.x}px, ${at.y}px) translate(-50%, -140%)`
    }
    handle = requestAnimationFrame(follow)
    return () => cancelAnimationFrame(handle)
  }, [planet])

  useEffect(() => {
    if (!canvas) return
    const onWheel = (e: WheelEvent) => {
      e.preventDefault()
      renderer.current?.zoomBy(e.deltaY > 0 ? 1.12 : 1 / 1.12)
    }
    canvas.addEventListener('wheel', onWheel, { passive: false })
    return () => canvas.removeEventListener('wheel', onWheel)
  }, [canvas])

  const describe = (tile: number) => {
    const t = planet?.tiles
    if (!t || tile < 0 || tile >= t.count) return ''
    const water = WATER_BIOMES.has(t.biome[tile])
    const parts = [BIOME_NAMES[t.biome[tile]] ?? 'Inconnu', `${t.temperature[tile]} °C en moyenne`]
    if (!water) parts.push(`${t.rainfall[tile]} mm de pluie par an`, `${t.elevation[tile]} m d'altitude`)
    // Un lac a son altitude de surface ; la mer, sa profondeur.
    else parts.push(t.elevation[tile] > 0 ? `à ${t.elevation[tile]} m d'altitude` : `${-t.elevation[tile]} m de fond`)
    const river = t.river[tile]
    if (river > 0) parts.push(river > 170 ? 'un grand fleuve' : river > 85 ? 'une rivière' : 'un ruisseau')
    if (plates) {
      const boundary = BOUNDARY_NAMES[t.plate[tile] >> 5]
      parts.push(`plaque ${(t.plate[tile] & 31) + 1}${boundary ? `, frontière ${boundary}` : ''}`)
    }
    return parts.join(', ')
  }

  return (
    <div className="absolute inset-0 z-[4] bg-black">
      <canvas
        ref={setCanvas}
        data-globe
        className="absolute inset-0 w-full h-full block cursor-grab"
        onMouseDown={(e) => { drag.current = { x: e.clientX, y: e.clientY, moved: false } }}
        onMouseMove={(e) => {
          const d = drag.current
          if (d) {
            if (Math.abs(e.clientX - d.x) + Math.abs(e.clientY - d.y) > 2) d.moved = true
            renderer.current?.rotateBy(e.clientX - d.x, e.clientY - d.y)
            d.x = e.clientX
            d.y = e.clientY
          }
          const tile = renderer.current?.pickTile(e.clientX, e.clientY) ?? null
          renderer.current?.setHover(tile)
          if (readout.current) {
            readout.current.style.display = tile !== null ? 'block' : 'none'
            if (tile !== null) readout.current.textContent = describe(tile)
          }
        }}
        onMouseUp={(e) => {
          const d = drag.current
          drag.current = null
          if (d && !d.moved) {
            const tile = renderer.current?.pickTile(e.clientX, e.clientY) ?? null
            setSelected(tile)
            setNotice(null)
          }
        }}
        onMouseLeave={() => {
          drag.current = null
          renderer.current?.setHover(null)
          if (readout.current) readout.current.style.display = 'none'
        }}
        onDoubleClick={(e) => {
          const tile = renderer.current?.pickTile(e.clientX, e.clientY)
          if (tile === undefined || tile === null || !planet) return
          if (tile === planet.tiles.home) onOpenHome()
          else setNotice("Cette tuile n'a pas encore sa propre carte. Chaque tuile aura la sienne plus tard.")
        }}
      />
      <div
        ref={marker}
        className="absolute left-0 top-0 pointer-events-none game-panel px-1.5 py-0.5 text-[11px] text-amber-200 whitespace-nowrap"
        style={{ display: 'none' }}
      >
        Votre carte
      </div>
      <div
        ref={readout}
        className="absolute bottom-11 left-1/2 -translate-x-1/2 game-panel text-slate-300 px-2 py-0.5 text-[11px] pointer-events-none"
        style={{ display: 'none' }}
      />
      <div className="absolute top-14 left-1/2 -translate-x-1/2 game-panel px-3 py-1 text-xs text-slate-300 pointer-events-none text-center">
        {planet ? `Planète : ${planet.tiles.count.toLocaleString('fr-FR')} tuiles. ` : 'Construction de la planète... '}
        Glisser pour tourner, molette pour zoomer, double-clic sur la tuile marquée pour descendre sur votre carte (P pour revenir)
      </div>
      {planet && (
        <div className="absolute top-24 right-2 flex flex-col items-end gap-1">
          <button className="game-button px-3 py-1 text-xs" aria-pressed={plates} onClick={() => setPlates((shown) => !shown)}>
            {plates ? 'Masquer les plaques' : 'Voir les plaques'}
          </button>
          {plates && (
            <div className="game-panel px-2 py-1 text-[11px] text-slate-300 text-right">
              <div><span className="text-red-400">■</span> convergentes : montagnes, fosses, îles</div>
              <div><span className="text-cyan-300">■</span> divergentes : rifts, dorsales</div>
              <div><span className="text-yellow-300">■</span> coulissantes</div>
            </div>
          )}
        </div>
      )}
      {selected !== null && planet && (
        <div className="absolute left-2 bottom-11 game-panel w-72 p-2 text-xs space-y-1">
          <div className="font-semibold text-sm">{BIOME_NAMES[planet.tiles.biome[selected]] ?? 'Tuile'}</div>
          <div className="text-slate-300">{describe(selected)}</div>
          {selected === planet.tiles.home ? (
            <button className="game-button w-full py-1" onClick={onOpenHome}>Descendre sur votre carte</button>
          ) : (
            <div className="text-slate-400">Pas encore de carte pour cette tuile.</div>
          )}
        </div>
      )}
      {notice && (
        <div className="absolute top-24 left-1/2 -translate-x-1/2 game-panel px-3 py-1 text-xs text-amber-200">{notice}</div>
      )}
      {error && (
        <div className="absolute inset-0 flex items-center justify-center">
          <div className="game-panel p-4 text-sm max-w-md">
            <p className="font-semibold text-red-300">Impossible d'afficher la planète</p>
            <p className="text-xs text-slate-400 mt-1">{error}</p>
          </div>
        </div>
      )}
    </div>
  )
}
