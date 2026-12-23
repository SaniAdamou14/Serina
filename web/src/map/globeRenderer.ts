import { CHUNK_COUNT } from './geodesicGrid'
import { nearestTile, PlanetLevel, PreparedPlanet, SEGMENT_FLOATS, TEXTURE_WIDTH } from './planetMesh'

/** Couches de sol, dans le même ordre que la carte. */
const GROUND_TEXTURES = ['grass', 'forest', 'tropical', 'wetland', 'rock', 'sand', 'snow'];
const TEXTURE_SIZE = 512;
const MIN_DISTANCE = 1.12;
const MAX_DISTANCE = 5.0;
const MAX_PITCH = 1.35;
const FOV = 0.62;
/** Inclinaison de l'axe : le soleil passe au-dessus de cette latitude au cœur de l'été. */
const AXIAL_TILT = 0.41;
/** Tour du soleil autour de la planète, en radians par seconde. */
const SUN_SPEED = 0.02;
/** Angle entre deux sommets voisins de l'icosaèdre : l'écart entre tuiles vaut cet angle / rang. */
const ICOSAHEDRON_EDGE = 1.107;
/** Une tuile plus petite que cela à l'écran ne se distingue plus : on passe à une grille plus large. */
const MIN_TILE_PIXELS = 2.5;

/** Biome du moteur (EnvironmentType) vers couche de sol ; -1 pour l'océan, -2 pour les lacs. */
const BIOME_LAYER = [0, 1, -2, -1, 3, 4, 5, 6, 2, 4];
export const BIOME_NAMES: Record<number, string> = {
  0: 'Prairie', 1: 'Forêt', 2: 'Lac', 3: 'Océan', 4: 'Marécage', 5: 'Montagne', 6: 'Désert', 7: 'Arctique', 8: 'Forêt tropicale', 9: 'Ruines'
};

const BACKGROUND_VERTEX = `#version 300 es
in vec2 aCorner;
void main() { gl_Position = vec4(aCorner, 0.999, 1.0); }
`;

// Espace et halo de l'atmosphère, derrière la planète.
const BACKGROUND_FRAGMENT = `#version 300 es
precision highp float;
out vec4 outColor;
uniform vec2 uResolution;
uniform float uDistance;
float hash3(vec3 p) {
  p = fract(p * 0.3183099 + 0.1);
  p *= 17.0;
  return fract(p.x * p.y * p.z * (p.x + p.y + p.z));
}
void main() {
  vec2 ndc = (gl_FragCoord.xy / uResolution) * 2.0 - 1.0;
  ndc.x *= uResolution.x / uResolution.y;
  vec3 rd = normalize(vec3(ndc * ${FOV}, -1.0));
  vec3 ro = vec3(0.0, 0.0, uDistance);
  float closest = length(ro - rd * dot(ro, rd));
  float halo = exp(-max(closest - 1.0, 0.0) * 9.0) * step(1.0, closest);
  vec3 q = rd * 160.0;
  vec3 cell = floor(q);
  vec3 star = cell + 0.5 + (vec3(hash3(cell + 1.0), hash3(cell + 2.0), hash3(cell + 4.0)) - 0.5) * 0.6;
  float stars = step(0.985, hash3(cell)) * smoothstep(0.12, 0.0, length(q - star)) * (0.4 + 0.6 * hash3(cell + 3.0));
  outColor = vec4(vec3(0.012, 0.014, 0.022) + vec3(0.85, 0.9, 1.0) * stars + vec3(0.25, 0.5, 0.95) * halo * 0.55, 1.0);
}
`;

const TILE_VERTEX = `#version 300 es
in vec3 aPosition;  // repère de la planète, rayon 1
in uint aTile;      // tuile du rang le plus fin (pour les centres)
uniform mat3 uRotation;   // de la vue vers la planète
uniform float uDistance;
uniform float uAspect;
uniform int uCenters;     // les centres viennent en premier
out vec3 vPlanet;
out float vEdge;
flat out uint vTile;      // celle du sommet qui décide : toujours le centre
void main() {
  vec3 view = transpose(uRotation) * aPosition;
  float depth = uDistance - view.z;
  vec2 ndc = view.xy / (depth * ${FOV});
  ndc.x /= uAspect;
  gl_Position = vec4(ndc, (depth - 0.02) / 10.0 * 2.0 - 1.0, 1.0);
  vPlanet = aPosition;
  vEdge = gl_VertexID < uCenters ? 0.0 : 1.0;
  vTile = aTile;
}
`;

const TILE_FRAGMENT = `#version 300 es
precision highp float;
precision highp int;
precision mediump sampler2DArray;
in vec3 vPlanet;
in float vEdge;
flat in uint vTile;
out vec4 outColor;
uniform sampler2DArray uColors;
uniform sampler2D uTiles;      // biome, hauteur, ombrage, plaque
uniform int uLayers[10];
uniform int uPlates;           // 1 : chaque plaque teintée
uniform vec3 uSun;
uniform float uBorders;
uniform int uHover;
uniform int uSelected;
uniform int uHome;
uniform vec3 uSelectedCenter;
uniform vec3 uHomeCenter;
uniform vec2 uRing;            // cosinus des rayons extérieur et intérieur des anneaux de repère

vec3 ground(int layer, vec3 p) {
  vec3 w = pow(abs(p), vec3(4.0));
  w /= (w.x + w.y + w.z);
  vec3 q = p * 9.0;
  return texture(uColors, vec3(q.yz, float(layer))).rgb * w.x
       + texture(uColors, vec3(q.xz, float(layer))).rgb * w.y
       + texture(uColors, vec3(q.xy, float(layer))).rgb * w.z;
}

void main() {
  vec3 p = normalize(vPlanet);
  int tile = int(vTile);
  vec4 data = texelFetch(uTiles, ivec2(tile % ${TEXTURE_WIDTH}, tile / ${TEXTURE_WIDTH}), 0);
  int layer = uLayers[int(data.r * 255.0 + 0.5)];
  float height = data.g;
  vec3 color;
  if (layer < 0) {
    // Plus c'est profond, plus c'est sombre ; les lacs sont plus clairs.
    color = layer == -2 ? vec3(0.12, 0.36, 0.44) : mix(vec3(0.08, 0.32, 0.42), vec3(0.02, 0.09, 0.22), height);
  } else {
    // Le relief se lit à la teinte et à l'ombrage des pentes.
    color = ground(layer, p) * (1.0 - 0.18 * height) * (0.55 + 0.9 * data.b);
  }
  if (uPlates == 1) {
    float hue = fract(floor(data.a * 255.0 + 0.5) * 0.618034);
    color = mix(color, 0.5 + 0.45 * cos(6.2832 * (hue + vec3(0.0, 0.33, 0.67))), 0.4);
  }
  float sunlight = dot(p, uSun);
  float day = smoothstep(-0.35, 0.3, sunlight);
  color *= (0.45 + 0.55 * day * (0.45 + 0.7 * max(sunlight, 0.0))) * mix(vec3(0.7, 0.78, 1.0), vec3(1.0), day);

  // Contour des tuiles, discret ; plus marqué pour la tuile survolée, choisie, ou celle de la carte.
  float border = smoothstep(0.86, 0.97, vEdge);
  color = mix(color, color * 0.55, border * 0.6 * uBorders);
  if (tile == uHover) color = mix(color, vec3(1.0), 0.18 + 0.5 * border);
  if (tile == uSelected) color = mix(color, vec3(0.9, 0.82, 0.57), 0.15 + 0.85 * border);
  if (tile == uHome) color = mix(color, vec3(1.0, 0.75, 0.25), 0.25 + 0.75 * border);
  // Les anneaux restent visibles quand les tuiles sont minuscules, à tous les niveaux de détail.
  float selected = dot(p, uSelectedCenter);
  if (selected > uRing.x && selected < uRing.y) color = vec3(0.95, 0.92, 0.8);
  float home = dot(p, uHomeCenter);
  if (home > uRing.x && home < uRing.y) color = vec3(1.0, 0.75, 0.25);
  outColor = vec4(color, 1.0);
}
`;

// Rubans posés sur la planète : rivières et frontières de plaques.
const LINE_VERTEX = `#version 300 es
in vec2 aCorner;    // x : -1 au départ, 1 à l'arrivée ; y : côté
in vec3 aFrom;
in vec3 aTo;
in vec2 aStyle;     // largeur (0 à 1), couleur
uniform mat3 uRotation;
uniform float uDistance;
uniform float uAspect;
uniform float uSpacing;  // écart entre deux tuiles
uniform float uPixel;    // taille d'un pixel à la surface
out vec3 vPlanet;
out float vSide;
flat out int vKind;
void main() {
  vec3 along = normalize(aTo - aFrom);
  float width = max(uSpacing * (0.06 + 0.14 * aStyle.x), uPixel * (0.6 + 0.8 * aStyle.x)); // demi-largeur
  vec3 point = aCorner.x < 0.0 ? aFrom : aTo;
  // Chaque segment dépasse d'une demi-largeur : pas de trou dans les coudes.
  point += along * width * aCorner.x + normalize(cross(point, along)) * width * aCorner.y;
  // Juste au-dessus des tuiles, assez pour que le milieu d'un segment ne passe pas sous la sphère.
  vPlanet = normalize(point) * (1.00005 + uSpacing * uSpacing / 8.0);
  vec3 view = transpose(uRotation) * vPlanet;
  float depth = uDistance - view.z;
  vec2 ndc = view.xy / (depth * ${FOV});
  ndc.x /= uAspect;
  gl_Position = vec4(ndc, (depth - 0.02) / 10.0 * 2.0 - 1.0, 1.0);
  vSide = aCorner.y;
  vKind = int(aStyle.y + 0.5);
}
`;

const LINE_FRAGMENT = `#version 300 es
precision highp float;
precision highp int;
in vec3 vPlanet;
in float vSide;
flat in int vKind;
uniform vec3 uSun;
out vec4 outColor;
const vec3 COLORS[4] = vec3[4](vec3(0.16, 0.45, 0.68), vec3(0.93, 0.24, 0.16), vec3(0.20, 0.85, 0.85), vec3(0.95, 0.83, 0.22));
void main() {
  float sunlight = dot(normalize(vPlanet), uSun);
  float day = smoothstep(-0.35, 0.3, sunlight);
  vec3 color = COLORS[vKind];
  // Les rivières suivent le jour et la nuit ; les frontières, des repères, restent lisibles.
  if (vKind == 0) color *= (0.45 + 0.55 * day * (0.45 + 0.7 * max(sunlight, 0.0))) * mix(vec3(0.7, 0.78, 1.0), vec3(1.0), day);
  float alpha = 1.0 - smoothstep(0.6, 1.0, abs(vSide));
  outColor = vec4(color * alpha, alpha);
}
`;

function compile(gl: WebGL2RenderingContext, vertex: string, fragment: string, attributes: string[]): WebGLProgram {
  const shader = (type: number, source: string) => {
    const s = gl.createShader(type)!;
    gl.shaderSource(s, source);
    gl.compileShader(s);
    if (!gl.getShaderParameter(s, gl.COMPILE_STATUS)) throw new Error(`Shader de la planète invalide : ${gl.getShaderInfoLog(s)}`);
    return s;
  };
  const program = gl.createProgram()!;
  gl.attachShader(program, shader(gl.VERTEX_SHADER, vertex));
  gl.attachShader(program, shader(gl.FRAGMENT_SHADER, fragment));
  attributes.forEach((name, i) => gl.bindAttribLocation(program, i, name));
  gl.linkProgram(program);
  if (!gl.getProgramParameter(program, gl.LINK_STATUS)) throw new Error(`Programme de la planète invalide : ${gl.getProgramInfoLog(program)}`);
  return program;
}

/** Rotation de la vue vers la planète : lacet autour de l'axe des pôles, puis tangage. */
function rotation(yaw: number, pitch: number): number[] {
  const cy = Math.cos(yaw), sy = Math.sin(yaw), cp = Math.cos(pitch), sp = Math.sin(pitch);
  return [cy, 0, -sy, sy * sp, cp, cy * sp, sy * cp, -sp, cy * cp];
}

function apply(m: number[], v: number[]): number[] {
  return [m[0] * v[0] + m[3] * v[1] + m[6] * v[2], m[1] * v[0] + m[4] * v[1] + m[7] * v[2], m[2] * v[0] + m[5] * v[1] + m[8] * v[2]];
}

function applyTransposed(m: number[], v: number[]): number[] {
  return [m[0] * v[0] + m[1] * v[1] + m[2] * v[2], m[3] * v[0] + m[4] * v[1] + m[5] * v[2], m[6] * v[0] + m[7] * v[1] + m[8] * v[2]];
}

function normalize(v: number[]): number[] {
  const len = Math.hypot(v[0], v[1], v[2]);
  return [v[0] / len, v[1] / len, v[2] / len];
}

interface Lines {
  vao: WebGLVertexArrayObject
  buffer: WebGLBuffer
  count: number
}

interface LevelMesh {
  vao: WebGLVertexArrayObject
  buffers: WebGLBuffer[]
  level: PlanetLevel
}

/** Ce qui a été dessiné à la dernière image, pour les mesures. */
export interface GlobeStats {
  frequency: number
  chunks: number
  triangles: number
  frameMs: number
}

/**
 * La planète entière, façon RimWorld : chaque tuile du moteur est un hexagone (ou l'un des
 * douze pentagones), avec son biome, son relief et son climat. Glisser pour tourner,
 * molette pour zoomer.
 *
 * Une grosse planète reste fluide : seuls les paquets visibles sont dessinés, à une grille
 * d'autant plus large que les tuiles sont petites à l'écran, et plus large encore si la machine
 * peine.
 */
export class GlobeRenderer {
  private gl: WebGL2RenderingContext;
  private provokingFirst = false;
  private background!: WebGLProgram;
  private tileProgram!: WebGLProgram;
  private uniforms: Record<string, WebGLUniformLocation | null> = {};
  private quad!: WebGLVertexArrayObject;
  private corners!: WebGLBuffer;
  private meshes: LevelMesh[] = [];
  private lineProgram!: WebGLProgram;
  private rivers: Lines | null = null;
  private boundaries: Lines | null = null;
  private showPlates = false;
  private tileData: WebGLTexture | null = null;
  private colors!: WebGLTexture;
  private planet: PreparedPlanet | null = null;
  private hover = -1;
  private selected = -1;
  private yaw = 0;
  private pitch = 0.3;
  private distance = 2.6;
  private targetYaw: number | null = null;
  private targetPitch: number | null = null;
  private sunLatitude = 0;
  private targetSunLatitude = 0;
  private frameHandle = 0;
  private startMs = performance.now();
  private lastFrameMs = 0;
  private lastInteractionMs = 0;
  private current = 0;
  private lastPick: number[] = [];
  private intervals: number[] = [];
  private detailBias = 1;
  private ready = false;
  private lost = false;
  private destroyed = false;
  private stats: GlobeStats = { frequency: 0, chunks: 0, triangles: 0, frameMs: 0 };

  private onContextLost = (e: Event) => {
    e.preventDefault();
    this.lost = true;
    this.ready = false;
    cancelAnimationFrame(this.frameHandle);
  };

  private onContextRestored = () => {
    this.lost = false;
    this.start().catch((e) => this.onError?.(e));
  };

  constructor(private canvas: HTMLCanvasElement, private onError?: (error: Error) => void) {
    const gl = canvas.getContext('webgl2', { antialias: true, alpha: false, powerPreference: 'high-performance' });
    if (!gl) throw new Error('WebGL2 indisponible sur ce navigateur');
    this.gl = gl;
    canvas.addEventListener('webglcontextlost', this.onContextLost);
    canvas.addEventListener('webglcontextrestored', this.onContextRestored);
  }

  async start() {
    await this.init();
    // Fermé pendant le chargement : ne pas lancer une boucle que plus personne n'arrêterait.
    if (!this.destroyed) this.frameHandle = requestAnimationFrame(this.frame);
  }

  destroy() {
    this.destroyed = true;
    cancelAnimationFrame(this.frameHandle);
    this.canvas.removeEventListener('webglcontextlost', this.onContextLost);
    this.canvas.removeEventListener('webglcontextrestored', this.onContextRestored);
    // Une grosse planète pèse plus de 100 Mo sur la carte graphique : on les rend tout de suite.
    const gl = this.gl;
    this.releasePlanet();
    gl.deleteTexture(this.colors ?? null);
    gl.deleteProgram(this.background ?? null);
    gl.deleteProgram(this.tileProgram ?? null);
    gl.deleteProgram(this.lineProgram ?? null);
    gl.deleteBuffer(this.corners ?? null);
    gl.deleteVertexArray(this.quad ?? null);
  }

  private releasePlanet() {
    const gl = this.gl;
    for (const mesh of this.meshes) {
      gl.deleteVertexArray(mesh.vao);
      mesh.buffers.forEach((b) => gl.deleteBuffer(b));
    }
    this.meshes = [];
    for (const lines of [this.rivers, this.boundaries]) {
      if (!lines) continue;
      gl.deleteVertexArray(lines.vao);
      gl.deleteBuffer(lines.buffer);
    }
    this.rivers = this.boundaries = null;
    gl.deleteTexture(this.tileData);
    this.tileData = null;
  }

  private async init() {
    const gl = this.gl;
    // La couleur d'une tuile vient du sommet « décideur » de chaque triangle : son centre.
    const provoking = gl.getExtension('WEBGL_provoking_vertex') as
      { FIRST_VERTEX_CONVENTION_WEBGL: number; provokingVertexWEBGL: (mode: number) => void } | null;
    provoking?.provokingVertexWEBGL(provoking.FIRST_VERTEX_CONVENTION_WEBGL);
    this.provokingFirst = provoking !== null;

    this.background = compile(gl, BACKGROUND_VERTEX, BACKGROUND_FRAGMENT, ['aCorner']);
    this.tileProgram = compile(gl, TILE_VERTEX, TILE_FRAGMENT, ['aPosition', 'aTile']);
    for (const name of ['uRotation', 'uDistance', 'uAspect', 'uCenters', 'uColors', 'uTiles', 'uLayers', 'uSun', 'uBorders',
      'uHover', 'uSelected', 'uHome', 'uSelectedCenter', 'uHomeCenter', 'uRing', 'uPlates'])
      this.uniforms[name] = gl.getUniformLocation(this.tileProgram, name);
    this.lineProgram = compile(gl, LINE_VERTEX, LINE_FRAGMENT, ['aCorner', 'aFrom', 'aTo', 'aStyle']);
    this.corners = gl.createBuffer()!;
    gl.bindBuffer(gl.ARRAY_BUFFER, this.corners);
    gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([-1, -1, 1, -1, -1, 1, 1, 1]), gl.STATIC_DRAW);
    this.quad = gl.createVertexArray()!;
    gl.bindVertexArray(this.quad);
    gl.enableVertexAttribArray(0);
    gl.vertexAttribPointer(0, 2, gl.FLOAT, false, 0, 0);
    gl.bindVertexArray(null);
    this.meshes = [];
    this.tileData = null;
    const colors = await this.loadColors();
    if (this.destroyed) {
      gl.deleteTexture(colors);
      return;
    }
    this.colors = colors;
    if (this.planet) this.upload(this.planet);
    this.ready = true;
  }

  private async loadColors(): Promise<WebGLTexture> {
    const gl = this.gl;
    const texture = gl.createTexture()!;
    gl.bindTexture(gl.TEXTURE_2D_ARRAY, texture);
    gl.texStorage3D(gl.TEXTURE_2D_ARRAY, 10, gl.RGBA8, TEXTURE_SIZE, TEXTURE_SIZE, GROUND_TEXTURES.length);
    const canvas = document.createElement('canvas');
    canvas.width = canvas.height = TEXTURE_SIZE;
    const ctx = canvas.getContext('2d')!;
    const base = import.meta.env.BASE_URL;
    await Promise.all(
      GROUND_TEXTURES.map(
        (name, layer) =>
          new Promise<void>((resolve) => {
            const image = new Image();
            const put = (source: TexImageSource) => {
              gl.bindTexture(gl.TEXTURE_2D_ARRAY, texture);
              gl.texSubImage3D(gl.TEXTURE_2D_ARRAY, 0, 0, 0, layer, TEXTURE_SIZE, TEXTURE_SIZE, 1, gl.RGBA, gl.UNSIGNED_BYTE, source);
              resolve();
            };
            image.onload = () => put(image);
            // Une image manquante ne doit jamais empêcher d'afficher la planète.
            image.onerror = () => {
              ctx.fillStyle = 'rgb(120,120,100)';
              ctx.fillRect(0, 0, TEXTURE_SIZE, TEXTURE_SIZE);
              put(canvas);
            };
            image.src = `${base}textures/${name}_color.jpg`;
          })
      )
    );
    gl.bindTexture(gl.TEXTURE_2D_ARRAY, texture);
    gl.generateMipmap(gl.TEXTURE_2D_ARRAY);
    gl.texParameteri(gl.TEXTURE_2D_ARRAY, gl.TEXTURE_MIN_FILTER, gl.LINEAR_MIPMAP_LINEAR);
    gl.texParameteri(gl.TEXTURE_2D_ARRAY, gl.TEXTURE_WRAP_S, gl.REPEAT);
    gl.texParameteri(gl.TEXTURE_2D_ARRAY, gl.TEXTURE_WRAP_T, gl.REPEAT);
    return texture;
  }

  setPlanet(planet: PreparedPlanet) {
    this.planet = planet;
    this.lastPick = [];
    this.selected = this.hover = -1;
    // Le soleil commence près de la carte, qui s'ouvre ainsi de jour, l'aube d'un côté.
    const home = planet.tiles.home;
    if (home >= 0) {
      const [x, , z] = this.center(planet.levels[0], home);
      this.startMs = performance.now() - ((Math.atan2(x, z) + 0.5) / SUN_SPEED) * 1000;
    }
    if (this.ready) this.upload(planet);
  }

  private upload(planet: PreparedPlanet) {
    const gl = this.gl;
    this.releasePlanet();

    this.meshes = planet.levels.map((level) => {
      const vao = gl.createVertexArray()!;
      gl.bindVertexArray(vao);
      const positions = gl.createBuffer()!;
      gl.bindBuffer(gl.ARRAY_BUFFER, positions);
      gl.bufferData(gl.ARRAY_BUFFER, level.positions, gl.STATIC_DRAW);
      gl.enableVertexAttribArray(0);
      gl.vertexAttribPointer(0, 3, gl.FLOAT, false, 0, 0);
      const ids = gl.createBuffer()!;
      gl.bindBuffer(gl.ARRAY_BUFFER, ids);
      gl.bufferData(gl.ARRAY_BUFFER, level.tileIds, gl.STATIC_DRAW);
      gl.enableVertexAttribArray(1);
      gl.vertexAttribIPointer(1, 1, gl.UNSIGNED_INT, 0, 0);
      // Les paquets rangent le centre en dernier, la convention de WebGL. En convention « premier
      // sommet », que certains pilotes traitent bien plus vite, on le remet en tête.
      let indices = level.indices;
      if (this.provokingFirst) {
        indices = new Uint32Array(level.indices.length);
        for (let i = 0; i < indices.length; i += 3) {
          indices[i] = level.indices[i + 2];
          indices[i + 1] = level.indices[i];
          indices[i + 2] = level.indices[i + 1];
        }
      }
      const elements = gl.createBuffer()!;
      gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, elements);
      gl.bufferData(gl.ELEMENT_ARRAY_BUFFER, indices, gl.STATIC_DRAW);
      gl.bindVertexArray(null);
      return { vao, buffers: [positions, ids, elements], level };
    });

    this.rivers = this.lines(planet.rivers);
    this.boundaries = this.lines(planet.boundaries);

    const { pixels, width, height } = planet.texture;
    this.tileData = gl.createTexture()!;
    gl.bindTexture(gl.TEXTURE_2D, this.tileData);
    gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA8, width, height, 0, gl.RGBA, gl.UNSIGNED_BYTE, pixels);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.NEAREST);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.NEAREST);
  }

  private lines(segments: Float32Array): Lines {
    const gl = this.gl;
    const vao = gl.createVertexArray()!;
    gl.bindVertexArray(vao);
    // Les quatre coins du rectangle unité, partagés avec le fond, donnent les bouts et les côtés.
    gl.bindBuffer(gl.ARRAY_BUFFER, this.corners);
    gl.enableVertexAttribArray(0);
    gl.vertexAttribPointer(0, 2, gl.FLOAT, false, 0, 0);
    const buffer = gl.createBuffer()!;
    gl.bindBuffer(gl.ARRAY_BUFFER, buffer);
    gl.bufferData(gl.ARRAY_BUFFER, segments, gl.STATIC_DRAW);
    const stride = SEGMENT_FLOATS * 4;
    [[1, 3, 0], [2, 3, 12], [3, 2, 24]].forEach(([location, size, offset]) => {
      gl.enableVertexAttribArray(location);
      gl.vertexAttribPointer(location, size, gl.FLOAT, false, stride, offset);
      gl.vertexAttribDivisor(location, 1);
    });
    gl.bindVertexArray(null);
    return { vao, buffer, count: segments.length / SEGMENT_FLOATS };
  }

  /** Vue des plaques tectoniques : chaque plaque teintée et ses frontières tracées. */
  setPlates(shown: boolean) {
    this.showPlates = shown;
  }

  setSelection(tile: number | null) {
    this.selected = tile ?? -1;
  }

  setHover(tile: number | null) {
    this.hover = tile ?? -1;
  }

  /** Saison de l'hémisphère nord, 0 printemps à 3 hiver : le soleil monte et descend. */
  setSeason(season: number) {
    this.targetSunLatitude = [0, AXIAL_TILT, 0, -AXIAL_TILT][((season % 4) + 4) % 4];
  }

  rotateBy(dxPixels: number, dyPixels: number) {
    const scale = (2.2 / Math.max(this.canvas.clientHeight, 1)) * (this.distance - 1);
    this.yaw -= dxPixels * scale;
    this.pitch = Math.max(-MAX_PITCH, Math.min(MAX_PITCH, this.pitch + dyPixels * scale));
    this.targetYaw = this.targetPitch = null;
    this.lastInteractionMs = performance.now();
  }

  zoomBy(factor: number) {
    this.distance = Math.max(MIN_DISTANCE, Math.min(MAX_DISTANCE, 1 + (this.distance - 1) * factor));
    this.lastInteractionMs = performance.now();
  }

  private center(level: PlanetLevel, tile: number): number[] {
    return [level.positions[3 * tile], level.positions[3 * tile + 1], level.positions[3 * tile + 2]];
  }

  /** Tourne la planète pour mettre une tuile face à la caméra. */
  focusTile(tile: number) {
    if (!this.planet || tile < 0) return;
    const t = this.center(this.planet.levels[0], tile);
    this.targetYaw = Math.atan2(t[0], t[2]);
    this.targetPitch = Math.max(-MAX_PITCH, Math.min(MAX_PITCH, -Math.asin(Math.max(-1, Math.min(1, t[1])))));
    this.lastInteractionMs = performance.now();
  }

  /**
   * Tuile sous un point de l'écran, au niveau de détail affiché, ou null si on vise l'espace. On
   * part de la dernière tuile trouvée et on avance de voisine en voisine : quelques pas, même sur
   * des millions de tuiles.
   */
  pickTile(clientX: number, clientY: number): number | null {
    const mesh = this.meshes[this.current];
    if (!mesh) return null;
    const rect = this.canvas.getBoundingClientRect();
    const aspect = rect.width / Math.max(rect.height, 1);
    const x = (((clientX - rect.left) / rect.width) * 2 - 1) * aspect * FOV;
    const y = (1 - ((clientY - rect.top) / rect.height) * 2) * FOV;
    const rd = normalize([x, y, -1]);
    const b = this.distance * rd[2];
    const disc = b * b - (this.distance * this.distance - 1);
    if (disc < 0) return null;
    const t = -b - Math.sqrt(disc);
    const p = apply(rotation(this.yaw, this.pitch), [rd[0] * t, rd[1] * t, this.distance + rd[2] * t]);
    const best = nearestTile(mesh.level, p, this.lastPick[this.current] ?? 0);
    this.lastPick[this.current] = best;
    return mesh.level.tileIds[best];
  }

  /** Position à l'écran du centre d'une tuile, ou null si elle est de l'autre côté. */
  project(tile: number): { x: number; y: number } | null {
    if (!this.planet || tile < 0) return null;
    const view = applyTransposed(rotation(this.yaw, this.pitch), this.center(this.planet.levels[0], tile));
    // Un point de la sphère n'est visible que s'il fait face à la caméra : z > 1 / distance.
    if (view[2] <= 1 / this.distance) return null;
    const depth = this.distance - view[2];
    const rect = this.canvas.getBoundingClientRect();
    const aspect = rect.width / Math.max(rect.height, 1);
    return {
      x: ((view[0] / (depth * FOV) / aspect + 1) / 2) * rect.width,
      y: ((1 - view[1] / (depth * FOV)) / 2) * rect.height
    };
  }

  drawStats(): GlobeStats {
    return this.stats;
  }

  /** Largeur à l'écran, en pixels, d'une tuile au centre du globe. */
  private tilePixels(frequency: number): number {
    return (ICOSAHEDRON_EDGE / frequency) / ((this.distance - 1) * FOV) * (this.canvas.height / 2);
  }

  private chooseLevel(): number {
    const wanted = MIN_TILE_PIXELS * this.detailBias;
    const found = this.meshes.findIndex((m) => this.tilePixels(m.level.frequency) >= wanted);
    return found < 0 ? this.meshes.length - 1 : found;
  }

  /** Paquets visibles, fusionnés quand ils se suivent dans le tampon. */
  private visibleRanges(level: PlanetLevel, turn: number[], aspect: number): [number, number][] {
    const ranges: [number, number][] = [];
    const horizon = Math.acos(1 / this.distance);
    const { chunkBounds, chunkRanges } = level;
    let chunks = 0;
    for (let c = 0; c < CHUNK_COUNT; c++) {
      const first = chunkRanges[2 * c], count = chunkRanges[2 * c + 1];
      if (count === 0) continue;
      const view = applyTransposed(turn, [chunkBounds[4 * c], chunkBounds[4 * c + 1], chunkBounds[4 * c + 2]]);
      const radius = chunkBounds[4 * c + 3];
      // Sur l'autre face de la planète.
      if (Math.acos(Math.max(-1, Math.min(1, view[2]))) > horizon + radius) continue;
      // Hors du champ, avec une marge pour la taille du paquet.
      const depth = this.distance - view[2];
      const margin = (radius * (1 + Math.hypot(view[0], view[1]) / depth)) / Math.max(depth - radius, 0.02) / FOV;
      if (Math.abs(view[1]) / (depth * FOV) > 1 + margin) continue;
      if (Math.abs(view[0]) / (depth * FOV * aspect) > 1 + margin / aspect) continue;
      chunks++;
      const last = ranges[ranges.length - 1];
      if (last && last[0] + last[1] === first) last[1] += count;
      else ranges.push([first, count]);
    }
    this.stats.chunks = chunks;
    return ranges;
  }

  /** Les images trop lentes élargissent la grille ; les rapides la resserrent. */
  private adaptDetail(interval: number) {
    // Au-delà, l'onglet est ralenti par le navigateur : cela ne dit rien de la machine.
    if (interval <= 0 || interval > 250) return;
    this.intervals.push(interval);
    if (this.intervals.length < 30) return;
    const mean = this.intervals.reduce((a, b) => a + b, 0) / this.intervals.length;
    this.intervals = [];
    this.stats.frameMs = mean;
    if (mean > 30) this.detailBias = Math.min(8, this.detailBias * 1.5);
    else if (mean < 18) this.detailBias = Math.max(1, this.detailBias / 1.2);
  }

  private frame = (now: number) => {
    if (this.lost) return;
    this.frameHandle = requestAnimationFrame(this.frame);
    const interval = this.lastFrameMs > 0 ? now - this.lastFrameMs : 0;
    const dt = Math.min(0.1, interval / 1000);
    this.lastFrameMs = now;
    if (!this.ready) return;

    if (this.targetYaw !== null && this.targetPitch !== null) {
      let delta = this.targetYaw - this.yaw;
      delta = Math.atan2(Math.sin(delta), Math.cos(delta));
      this.yaw += delta * Math.min(1, dt * 4);
      this.pitch += (this.targetPitch - this.pitch) * Math.min(1, dt * 4);
      if (Math.abs(delta) < 1e-3 && Math.abs(this.targetPitch - this.pitch) < 1e-3) this.targetYaw = this.targetPitch = null;
    } else if (now - this.lastInteractionMs > 6000 && this.distance > 1.6) {
      this.yaw += dt * 0.04;
    }
    this.sunLatitude += (this.targetSunLatitude - this.sunLatitude) * Math.min(1, dt * 0.5);

    const gl = this.gl;
    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    const width = Math.round(this.canvas.clientWidth * dpr);
    const height = Math.round(this.canvas.clientHeight * dpr);
    if (this.canvas.width !== width || this.canvas.height !== height) {
      this.canvas.width = width;
      this.canvas.height = height;
    }
    gl.viewport(0, 0, width, height);
    gl.clearColor(0, 0, 0, 1);
    gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);

    gl.disable(gl.DEPTH_TEST);
    gl.disable(gl.CULL_FACE);
    gl.useProgram(this.background);
    gl.bindVertexArray(this.quad);
    gl.uniform2f(gl.getUniformLocation(this.background, 'uResolution'), width, height);
    gl.uniform1f(gl.getUniformLocation(this.background, 'uDistance'), this.distance);
    gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4);

    if (!this.meshes.length || !this.planet) return;
    this.adaptDetail(interval);
    this.current = this.chooseLevel();
    const mesh = this.meshes[this.current];
    const level = mesh.level;
    const u = this.uniforms;
    gl.enable(gl.DEPTH_TEST);
    gl.depthFunc(gl.LESS);
    gl.enable(gl.CULL_FACE);
    gl.useProgram(this.tileProgram);
    gl.bindVertexArray(mesh.vao);
    const turn = rotation(this.yaw, this.pitch);
    const sunLon = ((now - this.startMs) / 1000) * SUN_SPEED;
    gl.uniformMatrix3fv(u.uRotation, false, turn);
    gl.uniform1f(u.uDistance, this.distance);
    gl.uniform1f(u.uAspect, width / Math.max(height, 1));
    gl.uniform1i(u.uCenters, level.tileCount);
    gl.uniform1iv(u.uLayers, BIOME_LAYER);
    gl.uniform3f(u.uSun, Math.cos(this.sunLatitude) * Math.sin(sunLon), Math.sin(this.sunLatitude), Math.cos(this.sunLatitude) * Math.cos(sunLon));
    const pixels = this.tilePixels(level.frequency);
    gl.uniform1f(u.uBorders, Math.max(0, Math.min(1, (pixels - 4) / 6)));
    gl.uniform1i(u.uHover, this.hover);
    gl.uniform1i(u.uSelected, this.selected);
    gl.uniform1i(u.uHome, this.planet.tiles.home);
    gl.uniform1i(u.uPlates, this.showPlates ? 1 : 0);
    const finest = this.planet.levels[0];
    const [sx, sy, sz] = this.selected >= 0 ? this.center(finest, this.selected) : [0, 0, 0];
    const [hx, hy, hz] = this.planet.tiles.home >= 0 ? this.center(finest, this.planet.tiles.home) : [0, 0, 0];
    gl.uniform3f(u.uSelectedCenter, sx, sy, sz);
    gl.uniform3f(u.uHomeCenter, hx, hy, hz);
    // Anneau autour de la tuile affichée, d'au moins 9 pixels de rayon.
    const angle = (cssPixels: number) => (cssPixels * dpr * (this.distance - 1) * FOV) / (height / 2);
    const outer = Math.max((0.75 * ICOSAHEDRON_EDGE) / level.frequency, angle(9));
    gl.uniform2f(u.uRing, Math.cos(outer), Math.cos(outer - angle(2)));
    gl.activeTexture(gl.TEXTURE0);
    gl.bindTexture(gl.TEXTURE_2D_ARRAY, this.colors);
    gl.uniform1i(u.uColors, 0);
    gl.activeTexture(gl.TEXTURE1);
    gl.bindTexture(gl.TEXTURE_2D, this.tileData);
    gl.uniform1i(u.uTiles, 1);
    let drawn = 0;
    for (const [first, count] of this.visibleRanges(level, turn, width / Math.max(height, 1))) {
      gl.drawElements(gl.TRIANGLES, count, gl.UNSIGNED_INT, first * 4);
      drawn += count / 3;
    }
    this.stats.frequency = level.frequency;
    this.stats.triangles = drawn;

    const lines = [this.rivers, this.showPlates ? this.boundaries : null].filter((l): l is Lines => !!l && l.count > 0);
    if (lines.length) {
      const p = this.lineProgram;
      const uniform = (name: string) => gl.getUniformLocation(p, name);
      gl.useProgram(p);
      gl.uniformMatrix3fv(uniform('uRotation'), false, turn);
      gl.uniform1f(uniform('uDistance'), this.distance);
      gl.uniform1f(uniform('uAspect'), width / Math.max(height, 1));
      gl.uniform1f(uniform('uSpacing'), ICOSAHEDRON_EDGE / finest.frequency);
      gl.uniform1f(uniform('uPixel'), ((this.distance - 1) * FOV) / (height / 2));
      gl.uniform3f(uniform('uSun'), Math.cos(this.sunLatitude) * Math.sin(sunLon), Math.sin(this.sunLatitude), Math.cos(this.sunLatitude) * Math.cos(sunLon));
      gl.disable(gl.CULL_FACE);
      gl.enable(gl.BLEND);
      gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
      gl.depthMask(false);
      for (const l of lines) {
        gl.bindVertexArray(l.vao);
        gl.drawArraysInstanced(gl.TRIANGLE_STRIP, 0, 4, l.count);
      }
      gl.depthMask(true);
      gl.disable(gl.BLEND);
    }
    gl.bindVertexArray(null);
  };
}
