/* Real-geometry 3D view of the StamP4X Hub.
 *
 * Enclosure: STAMP-P4X-HUB-20260730.stp converted to public/board/hub.bin.
 * Artwork:   the production sticker (CDR) rendered to sticker.webp / label.webp.
 * Grove sockets, RJ45, DC, USB are modelled here from measurements of the
 * enclosure openings, because the STEP only contains the plastic parts.
 *
 * Coordinates follow the CAD: millimetres, origin at the board centre,
 * +Z out of the top face, +Y towards the RJ45 / DC end (PORT.0 / PORT.8 row).
 */
import * as THREE from "three";
import { RoundedBoxGeometry } from "three/examples/jsm/geometries/RoundedBoxGeometry.js";
import { tr } from "./i18n";

export type PortVisualState = "idle" | "online" | "error";

export interface PortVisual {
  id: number;
  state: PortVisualState;
  color?: string;
}

export interface BoardSceneOptions {
  onSelect: (id: number) => void;
  onSelectLed?: () => void;
  onSelectUsb?: () => void;
  onHover: (id: number | null) => void;
  onReady: () => void;
  onError: (message: string) => void;
}

/* Socket layout measured on the lid: windows at |x| 14..24.9, y -20.1..20.2.
   Each window holds 2 columns x 4 rows of Grove sockets. */
const ROW_Y = [15.16, 5.09, -4.99, -15.06];
const COL_X = [-22.18, -16.73, 16.73, 22.18];
const SOCKET = { w: 5.3, h: 9.85, d: 9, top: 22.6 };
const PIN_PITCH = 2;
/* Wall openings (CAD mm). +Y wall: RJ45, DC. -Y wall: USB-C, USB-A, button. */
const RJ45 = { x: 5.75, z: 17, w: 15.6, h: 10.6 };
const DC = { x: -9, z: 19.6, w: 9.4, h: 6.2 };
const USBC = { x: 0.25, z: 18.25, w: 8.6, h: 3.2 };
const USBA = { x: -0.25, z: 10.5, w: 13.2, h: 5.6 };
const BUTTON = { x: -16.75, z: 13.75, w: 5, h: 9 };
/* Front RGB LED hole on -Y wall (measured from lid CAD arch: x 16.77..17.81, z 15.6..17.6). */
const LED_HOLE = { x: 17.29, y: -26.55, z: 16.6 };
/* Side label recess: x = +-26.8, y -21..21, z 3.5..14.6. */
const LABEL = { x: 26.82, w: 41.8, h: 10.9, z: 9.05 };
/* Part order in hub.bin follows the STEP file. */
const PART_ROLE = ["clip", "latch", "base", "ear", "ear", "pipe", "lid"] as const;
/* Sticker: 27.8 x 43.3 mm, recess at z 23.6 spanning y -20.1..23.4. */
const STICKER = { w: 27.8, h: 43.3, cx: 0, cy: 1.65, z: 23.62 };
/* Tag rectangles on the sticker, as fractions of its width/height, so a click
   on the printed PORT.n block selects the port. Columns are sticker x ranges. */
const TAG_COLS: [number, number][] = [[0, 0.181], [0.183, 0.364], [0.639, 0.818], [0.82, 1]];
const TAG_ROWS: [number, number][] = [[0.074, 0.305], [0.305, 0.536], [0.536, 0.767], [0.767, 0.998]];

/* Housing colours from the photos: PORT.10/11/15 white, PORT.12 blue, 13 red, 14 green. */
const HOUSING: Record<number, number> = { 10: 0xe6e8e6, 11: 0xe6e8e6, 12: 0x3d5f86, 13: 0x8a3442, 14: 0x2f8a5a, 15: 0xe6e8e6 };
const CASE_COLOR = 0xa9b1b6;
const LID_COLOR = 0xb3babe;
const SELECT_COLOR = new THREE.Color(0x0a8de0);

/** Port group 0..3 = PORT.0-3, 4-7, 8-11, 12-15. Group 0/1 are the left window. */
export function socketPosition(id: number): { x: number; y: number } {
  const group = Math.floor(id / 4);
  return { x: COL_X[group], y: ROW_Y[id % 4] };
}

async function loadMesh(url: string): Promise<THREE.BufferGeometry[]> {
  const response = await fetch(url);
  if (!response.ok) throw new Error(tr(`模型加载失败 (${response.status})`, `Model download failed (${response.status})`));
  const buffer = await response.arrayBuffer();
  const head = new Uint32Array(buffer, 0, 2);
  if (head[0] !== 0x31425548) throw new Error(tr("模型文件格式错误", "Invalid model file"));
  const counts = new Uint32Array(buffer, 8, head[1] * 2);
  let offset = 8 + head[1] * 8;
  const parts: THREE.BufferGeometry[] = [];
  for (let i = 0; i < head[1]; i++) {
    const vertexCount = counts[i * 2];
    const indexCount = counts[i * 2 + 1];
    const packed = new Int16Array(buffer, offset, vertexCount * 3);
    offset += vertexCount * 6;
    const index = new Uint16Array(buffer.slice(offset, offset + indexCount * 2));
    offset += indexCount * 2;
    const position = new Float32Array(packed.length);
    for (let k = 0; k < packed.length; k++) position[k] = packed[k] / 100;
    const geometry = new THREE.BufferGeometry();
    geometry.setAttribute("position", new THREE.BufferAttribute(position, 3));
    geometry.setIndex(new THREE.BufferAttribute(index, 1));
    geometry.computeVertexNormals();
    parts.push(geometry);
  }
  return parts;
}

function loadTexture(url: string, renderer: THREE.WebGLRenderer): Promise<THREE.Texture> {
  return new Promise((resolve, reject) => {
    new THREE.TextureLoader().load(url, (texture) => {
      texture.colorSpace = THREE.SRGBColorSpace;
      texture.anisotropy = renderer.capabilities.getMaxAnisotropy();
      resolve(texture);
    }, undefined, () => reject(new Error(tr(`贴图加载失败: ${url}`, `Texture failed to load: ${url}`))));
  });
}

/** Rounded-rectangle outline (frame) lying in the XY plane. */
function frameGeometry(w: number, h: number, thickness: number, radius: number): THREE.ShapeGeometry {
  const rect = (rw: number, rh: number, r: number) => {
    const s = new THREE.Shape();
    const x = -rw / 2, y = -rh / 2;
    s.moveTo(x + r, y);
    s.lineTo(x + rw - r, y); s.quadraticCurveTo(x + rw, y, x + rw, y + r);
    s.lineTo(x + rw, y + rh - r); s.quadraticCurveTo(x + rw, y + rh, x + rw - r, y + rh);
    s.lineTo(x + r, y + rh); s.quadraticCurveTo(x, y + rh, x, y + rh - r);
    s.lineTo(x, y + r); s.quadraticCurveTo(x, y, x + r, y);
    return s;
  };
  const outer = rect(w, h, radius);
  outer.holes.push(rect(w - thickness * 2, h - thickness * 2, Math.max(0.05, radius - thickness)));
  return new THREE.ShapeGeometry(outer, 6);
}

/** Filled rounded rectangle; UVs are in mm so a repeating texture keeps a fixed pitch. */
function plateGeometry(w: number, h: number, radius: number): THREE.ShapeGeometry {
  const s = new THREE.Shape();
  const x = -w / 2, y = -h / 2, r = radius;
  s.moveTo(x + r, y);
  s.lineTo(x + w - r, y); s.quadraticCurveTo(x + w, y, x + w, y + r);
  s.lineTo(x + w, y + h - r); s.quadraticCurveTo(x + w, y + h, x + w - r, y + h);
  s.lineTo(x + r, y + h); s.quadraticCurveTo(x, y + h, x, y + h - r);
  s.lineTo(x, y + r); s.quadraticCurveTo(x, y, x + r, y);
  return new THREE.ShapeGeometry(s, 6);
}

/** Tileable 45° hatch: subtle slate stripes marking inactive/disabled sockets. */
function hatchTexture(): THREE.CanvasTexture {
  const size = 64;
  const canvas = document.createElement("canvas");
  canvas.width = canvas.height = size;
  const ctx = canvas.getContext("2d")!;
  ctx.fillStyle = "rgba(100, 116, 139, 0.14)";
  ctx.fillRect(0, 0, size, size);
  ctx.strokeStyle = "rgba(71, 85, 105, 0.55)";
  ctx.lineWidth = size * 0.16;
  ctx.beginPath();
  // Three segments so the stripe wraps cleanly across tile edges.
  for (const o of [-size, 0, size]) { ctx.moveTo(o, size); ctx.lineTo(o + size, 0); }
  ctx.stroke();
  const texture = new THREE.CanvasTexture(canvas);
  texture.wrapS = texture.wrapT = THREE.RepeatWrapping;
  texture.repeat.set(1 / 1.5, 1 / 1.5);  // one stripe every 1.5 mm
  texture.colorSpace = THREE.SRGBColorSpace;
  return texture;
}

/** Place a plane so it faces `normal` with its local +X along `right`. */
function orient(mesh: THREE.Object3D, right: THREE.Vector3, normal: THREE.Vector3, at: THREE.Vector3) {
  const up = new THREE.Vector3().crossVectors(normal, right);
  mesh.matrix.makeBasis(right, up, normal).setPosition(at);
  mesh.matrixAutoUpdate = false;
}

interface PortMarks {
  ring: THREE.Mesh<THREE.ShapeGeometry, THREE.MeshBasicMaterial>;
  hatch: THREE.Mesh<THREE.ShapeGeometry, THREE.MeshBasicMaterial>;
  tag: THREE.Mesh<THREE.ShapeGeometry, THREE.MeshBasicMaterial>;
  housing: THREE.Object3D;
}

const REST = { azimuth: 0, polar: 0.62, distance: 1 };

export class BoardScene {
  private renderer: THREE.WebGLRenderer;
  private scene = new THREE.Scene();
  private camera = new THREE.PerspectiveCamera(28, 1, 5, 2000);
  private root = new THREE.Group();
  private pickables: THREE.Object3D[] = [];
  private marks: PortMarks[] = [];
  private sticker?: THREE.Mesh;
  private ethLed?: THREE.MeshBasicMaterial;
  private ledCoreMat?: THREE.MeshBasicMaterial;
  private ledLight?: THREE.PointLight;
  private ledGlow?: THREE.Sprite;
  private usbRingMat?: THREE.MeshBasicMaterial;
  private ledColor = "#00ff00";
  private ports: PortVisual[] = [];
  private selected = -1;
  private hovered: number | null = null;
  private view = { ...REST };
  private target = { ...REST };
  private fitDistance = 160;
  private frame = 0;
  private dirty = true;
  private disposed = false;
  private resizeObserver: ResizeObserver;
  private pointer?: { x: number; y: number; az: number; polar: number; moved: boolean; id: number };
  private raycaster = new THREE.Raycaster();
  private reduceMotion = window.matchMedia?.("(prefers-reduced-motion: reduce)").matches ?? false;
  onFrame?: () => void;

  constructor(private canvas: HTMLCanvasElement, private options: BoardSceneOptions) {
    this.renderer = new THREE.WebGLRenderer({ canvas, antialias: true, alpha: true, powerPreference: "low-power" });
    this.renderer.setPixelRatio(Math.min(window.devicePixelRatio || 1, 2));
    this.renderer.toneMapping = THREE.ACESFilmicToneMapping;
    this.renderer.toneMappingExposure = 1.05;
    this.camera.up.set(0, 0, 1);
    this.root.position.z = -11; // centre the 25.8 mm tall body on the orbit target
    this.scene.add(this.root);
    this.addLights();
    this.addShadow();
    this.resizeObserver = new ResizeObserver(() => this.resize());
    this.resizeObserver.observe(canvas);
    this.bindPointer();
    if (!this.reduceMotion) this.view = { azimuth: -0.75, polar: 1.05, distance: 1.25 };
    this.resize();
    this.load().catch((error: Error) => options.onError(error.message));
    this.loop();
  }

  private addLights() {
    this.scene.add(new THREE.HemisphereLight(0xffffff, 0x8a96a0, 1.6));
    const key = new THREE.DirectionalLight(0xffffff, 2.2);
    key.position.set(-40, -70, 120);
    this.scene.add(key);
    const rim = new THREE.DirectionalLight(0xdbe8ff, 0.9);
    rim.position.set(80, 90, 40);
    this.scene.add(rim);
  }

  private addShadow() {
    const size = 128;
    const canvas = document.createElement("canvas");
    canvas.width = canvas.height = size;
    const ctx = canvas.getContext("2d")!;
    const gradient = ctx.createRadialGradient(size / 2, size / 2, 0, size / 2, size / 2, size / 2);
    gradient.addColorStop(0, "rgba(20,30,40,0.42)");
    gradient.addColorStop(0.55, "rgba(20,30,40,0.18)");
    gradient.addColorStop(1, "rgba(20,30,40,0)");
    ctx.fillStyle = gradient;
    ctx.fillRect(0, 0, size, size);
    const material = new THREE.MeshBasicMaterial({ map: new THREE.CanvasTexture(canvas), transparent: true, depthWrite: false });
    const plane = new THREE.Mesh(new THREE.PlaneGeometry(92, 92), material);
    plane.position.z = -2.3;
    this.root.add(plane);
  }

  private async load() {
    const base = import.meta.env.BASE_URL;
    const [parts, stickerMap, labelMap] = await Promise.all([
      loadMesh(`${base}board/hub.bin`),
      loadTexture(`${base}board/sticker.webp`, this.renderer),
      loadTexture(`${base}board/label.webp`, this.renderer),
    ]);
    if (this.disposed) return;
    this.buildEnclosure(parts);
    this.buildStickers(stickerMap, labelMap);
    this.buildSockets();
    this.buildWallConnectors();
    this.applyPorts();
    this.dirty = true;
    this.options.onReady();
  }

  private buildEnclosure(parts: THREE.BufferGeometry[]) {
    const plastic = (color: number, roughness = 0.62) => new THREE.MeshStandardMaterial({ color, roughness, metalness: 0.02 });
    const materials: Record<string, THREE.Material> = {
      lid: plastic(LID_COLOR, 0.55),
      base: plastic(CASE_COLOR),
      clip: plastic(0x8e979d),
      latch: plastic(0x8e979d),
      ear: plastic(0x6f777d),
      pipe: new THREE.MeshStandardMaterial({ color: 0xf2f4f5, roughness: 0.3, transparent: true, opacity: 0.85 }),
    };
    // The STEP has the latch rod pulled out to y = 36 mm; on the product it sits
    // flush with the RJ45 wall, so cut it at the wall.
    this.renderer.localClippingEnabled = true;
    (materials.latch as THREE.MeshStandardMaterial).clippingPlanes = [new THREE.Plane(new THREE.Vector3(0, -1, 0), 26.6)];
    parts.forEach((geometry, i) => {
      const role = PART_ROLE[i] ?? "base";
      const mesh = new THREE.Mesh(geometry, materials[role]);
      mesh.name = role;
      this.root.add(mesh);
    });

    // Pure RGB light source recessed inside the front-wall LED aperture (right of USB-C).
    const coreMat = new THREE.MeshBasicMaterial({ color: new THREE.Color(this.ledColor) });
    this.ledCoreMat = coreMat;
    const core = new THREE.Mesh(new THREE.SphereGeometry(0.62, 16, 16), coreMat);
    core.position.set(LED_HOLE.x, LED_HOLE.y + 0.1, LED_HOLE.z);
    core.userData.led = true;
    this.root.add(core);

    const light = new THREE.PointLight(new THREE.Color(this.ledColor), 9, 14, 2);
    light.position.set(LED_HOLE.x, LED_HOLE.y - 0.8, LED_HOLE.z);
    this.root.add(light);
    this.ledLight = light;

    const gCanvas = document.createElement("canvas");
    gCanvas.width = gCanvas.height = 64;
    const gCtx = gCanvas.getContext("2d")!;
    const grad = gCtx.createRadialGradient(32, 32, 1, 32, 32, 30);
    grad.addColorStop(0, "rgba(255,255,255,1)");
    grad.addColorStop(0.28, "rgba(255,255,255,0.85)");
    grad.addColorStop(0.65, "rgba(255,255,255,0.28)");
    grad.addColorStop(1, "rgba(255,255,255,0)");
    gCtx.fillStyle = grad;
    gCtx.fillRect(0, 0, 64, 64);
    const glowMat = new THREE.SpriteMaterial({
      map: new THREE.CanvasTexture(gCanvas),
      color: new THREE.Color(this.ledColor),
      transparent: true,
      blending: THREE.AdditiveBlending,
      depthWrite: false,
    });
    const glow = new THREE.Sprite(glowMat);
    glow.position.set(LED_HOLE.x, LED_HOLE.y - 0.65, LED_HOLE.z);
    glow.scale.set(5.2, 5.2, 1);
    glow.renderOrder = 4;
    this.root.add(glow);
    this.ledGlow = glow;

    // Invisible hit sphere around the aperture so clicking the tiny hole is effortless.
    const hit = new THREE.Mesh(
      new THREE.SphereGeometry(3.2, 12, 12),
      new THREE.MeshBasicMaterial({ transparent: true, opacity: 0, depthWrite: false }),
    );
    hit.position.set(LED_HOLE.x, LED_HOLE.y - 0.3, LED_HOLE.z);
    hit.userData.led = true;
    this.root.add(hit);
    this.pickables.push(hit, core);
    // Screws in the four lid counterbores.
    const screwHead = new THREE.CylinderGeometry(1.85, 1.95, 1.2, 28).rotateX(Math.PI / 2);
    const screwMat = new THREE.MeshStandardMaterial({ color: 0xc9ced2, metalness: 0.85, roughness: 0.32 });
    const hexMat = new THREE.MeshBasicMaterial({ color: 0x2a2f33 });
    const hex = new THREE.CircleGeometry(0.8, 6);
    for (const sx of [-1, 1]) for (const sy of [-1, 1]) {
      const head = new THREE.Mesh(screwHead, screwMat);
      head.position.set(sx * 22.3, sy * 21.8, 22.7);
      const socket = new THREE.Mesh(hex, hexMat);
      socket.position.set(sx * 22.3, sy * 21.8, 23.31);
      this.root.add(head, socket);
    }
  }

  private buildStickers(stickerMap: THREE.Texture, labelMap: THREE.Texture) {
    const decal = (map: THREE.Texture) => new THREE.MeshStandardMaterial({
      map, transparent: true, alphaTest: 0.5, roughness: 0.48, metalness: 0,
      polygonOffset: true, polygonOffsetFactor: -2, polygonOffsetUnits: -2,
    });
    const sticker = new THREE.Mesh(new THREE.PlaneGeometry(STICKER.w, STICKER.h), decal(stickerMap));
    sticker.position.set(STICKER.cx, STICKER.cy, STICKER.z);
    sticker.name = "sticker";
    this.sticker = sticker;
    this.root.add(sticker);
    this.pickables.push(sticker);
    const labelGeometry = new THREE.PlaneGeometry(LABEL.w, LABEL.h);
    const labelMaterial = decal(labelMap);
    for (const side of [1, -1]) {
      const label = new THREE.Mesh(labelGeometry, labelMaterial);
      orient(label, new THREE.Vector3(0, side, 0), new THREE.Vector3(side, 0, 0), new THREE.Vector3(side * LABEL.x, 0, LABEL.z));
      this.root.add(label);
    }
  }

  /** Grove HY2.0-4P sockets, opening upwards, pins along Y. */
  private buildSockets() {
    const body = new RoundedBoxGeometry(SOCKET.w, SOCKET.h, SOCKET.d, 2, 0.35);
    const cavity = new THREE.BoxGeometry(SOCKET.w - 1.2, SOCKET.h - 1.3, 0.2);
    const key = new THREE.BoxGeometry(0.9, 1.6, 0.25);
    const pin = new THREE.BoxGeometry(0.5, 0.5, 0.35);
    const pinMat = new THREE.MeshStandardMaterial({ color: 0xd9c27a, metalness: 0.9, roughness: 0.3 });
    const cavityMat = new THREE.MeshBasicMaterial({ color: 0x0d0f11 });
    const ringGeo = frameGeometry(SOCKET.w + 1.1, SOCKET.h + 1.1, 0.42, 0.7);
    const hatchGeo = plateGeometry(SOCKET.w + 1.1, SOCKET.h + 1.1, 0.7);
    const hatchMat = new THREE.MeshBasicMaterial({ map: hatchTexture(), transparent: true, depthWrite: false, polygonOffset: true, polygonOffsetFactor: -4, polygonOffsetUnits: -4 });
    const tagW = STICKER.w * (TAG_COLS[0][1] - TAG_COLS[0][0]);
    const tagH = STICKER.h * (TAG_ROWS[0][1] - TAG_ROWS[0][0]);
    const tagGeo = frameGeometry(tagW + 0.5, tagH + 0.2, 0.45, 0.5);
    for (let id = 0; id < 16; id++) {
      const { x, y } = socketPosition(id);
      const group = new THREE.Group();
      group.position.set(x, y, SOCKET.top - SOCKET.d / 2);
      const color = HOUSING[id] ?? 0x1b1e21;
      const housing = new THREE.Mesh(body, new THREE.MeshStandardMaterial({ color, roughness: 0.7 }));
      housing.userData.port = id;
      housing.userData.base = color;
      const hole = new THREE.Mesh(cavity, cavityMat);
      hole.position.z = SOCKET.d / 2 + 0.01;
      const notch = new THREE.Mesh(key, housing.material);
      // Latch key sits on the outer side of the socket (towards the case wall).
      notch.position.set((x < 0 ? -1 : 1) * (SOCKET.w / 2 - 1.05), 0, SOCKET.d / 2 + 0.02);
      group.add(housing, hole, notch);
      for (let p = 0; p < 4; p++) {
        const contact = new THREE.Mesh(pin, pinMat);
        contact.position.set(0, (p - 1.5) * PIN_PITCH, SOCKET.d / 2 - 0.05);
        group.add(contact);
      }
      this.root.add(group);
      this.pickables.push(housing);

      const ring = new THREE.Mesh(ringGeo, new THREE.MeshBasicMaterial({ color: SELECT_COLOR, transparent: true, opacity: 0, depthWrite: false }));
      ring.position.set(x, y, SOCKET.top + 0.05);
      // Enabled ports get a hatched fill over the socket opening.
      const hatch = new THREE.Mesh(hatchGeo, hatchMat);
      hatch.position.set(x, y, SOCKET.top + 0.03);
      hatch.renderOrder = 1;
      hatch.visible = false;
      const g = Math.floor(id / 4), r = id % 4;
      const tx = STICKER.cx + STICKER.w * ((TAG_COLS[g][0] + TAG_COLS[g][1]) / 2 - 0.5);
      const ty = STICKER.cy + STICKER.h * (0.5 - (TAG_ROWS[r][0] + TAG_ROWS[r][1]) / 2);
      const tag = new THREE.Mesh(tagGeo, new THREE.MeshBasicMaterial({ color: SELECT_COLOR, transparent: true, opacity: 0, depthWrite: false, polygonOffset: true, polygonOffsetFactor: -6, polygonOffsetUnits: -6 }));
      tag.position.set(tx, ty, STICKER.z + 0.12);
      tag.renderOrder = 2;
      ring.renderOrder = 2;
      this.root.add(hatch, ring, tag);
      this.marks[id] = { ring, hatch, tag, housing };
    }
  }

  private buildWallConnectors() {
    const metal = new THREE.MeshStandardMaterial({ color: 0xc8ccd0, metalness: 0.9, roughness: 0.35 });
    const dark = new THREE.MeshStandardMaterial({ color: 0x15181b, roughness: 0.8 });
    const blue = new THREE.MeshStandardMaterial({ color: 0x2c5fa8, roughness: 0.6 });
    const add = (geometry: THREE.BufferGeometry, material: THREE.Material, x: number, y: number, z: number) => {
      const mesh = new THREE.Mesh(geometry, material);
      mesh.position.set(x, y, z);
      this.root.add(mesh);
      return mesh;
    };
    // +Y wall: RJ45 shell + port, DC barrel jack.
    const wy = 26.2;
    add(new THREE.BoxGeometry(RJ45.w, 1.2, RJ45.h), metal, RJ45.x, wy, RJ45.z);
    add(new THREE.BoxGeometry(RJ45.w - 3.4, 1.3, RJ45.h - 3.6), dark, RJ45.x, wy + 0.05, RJ45.z + 0.6);
    add(new THREE.BoxGeometry(3.4, 1.3, 1.6), dark, RJ45.x, wy + 0.05, RJ45.z - 3.2);
    this.ethLed = new THREE.MeshBasicMaterial({ color: 0x6b7a3a });
    for (const side of [-1, 1]) add(new THREE.BoxGeometry(1.6, 0.2, 0.8), this.ethLed, RJ45.x + side * 5.6, wy + 0.65, RJ45.z + 4.3);
    add(new THREE.BoxGeometry(DC.w, 1.2, DC.h + 2), dark, DC.x, wy - 0.2, DC.z - 1);
    add(new THREE.CylinderGeometry(1.95, 1.95, 1.3, 24), dark, DC.x, wy + 0.1, DC.z - 1).material = new THREE.MeshBasicMaterial({ color: 0x050607 });
    add(new THREE.CylinderGeometry(0.6, 0.6, 1.4, 12), metal, DC.x, wy + 0.15, DC.z - 1);
    // -Y wall: USB-C, USB-A, and a tactile button.
    const vy = -26.2;
    add(new RoundedBoxGeometry(USBC.w, 1.2, USBC.h, 2, 1.2), metal, USBC.x, vy, USBC.z);
    add(new RoundedBoxGeometry(USBC.w - 1.2, 1.25, USBC.h - 1.1, 2, 0.6), dark, USBC.x, vy - 0.03, USBC.z);
    add(new THREE.BoxGeometry(USBA.w, 1.2, USBA.h), metal, USBA.x, vy, USBA.z);
    add(new THREE.BoxGeometry(USBA.w - 1.2, 1.25, USBA.h - 1.2), dark, USBA.x, vy - 0.03, USBA.z);
    const usbTongue = add(new THREE.BoxGeometry(USBA.w - 2.4, 1.3, 1.6), blue, USBA.x, vy - 0.06, USBA.z - 0.4);
    usbTongue.userData.usba = true;
    const usbRingMat = new THREE.MeshBasicMaterial({ color: 0x0a8de0, transparent: true, opacity: 0, depthWrite: false });
    this.usbRingMat = usbRingMat;
    const usbRing = new THREE.Mesh(frameGeometry(USBA.w + 1.4, USBA.h + 1.4, 0.45, 0.7).rotateX(Math.PI / 2), usbRingMat);
    usbRing.position.set(USBA.x, vy - 0.65, USBA.z);
    this.root.add(usbRing);
    const usbHit = new THREE.Mesh(
      new THREE.BoxGeometry(USBA.w + 2.5, 3, USBA.h + 2.5),
      new THREE.MeshBasicMaterial({ transparent: true, opacity: 0, depthWrite: false }),
    );
    usbHit.position.set(USBA.x, vy - 0.2, USBA.z);
    usbHit.userData.usba = true;
    this.root.add(usbHit);
    this.pickables.push(usbHit, usbTongue);
    add(new RoundedBoxGeometry(BUTTON.w - 1, 1.6, BUTTON.h - 1, 2, 0.8), new THREE.MeshStandardMaterial({ color: 0xd6dadc, roughness: 0.5 }), BUTTON.x, vy + 0.2, BUTTON.z);
  }

  /* ---------- public API ---------- */

  setPorts(ports: PortVisual[]) {
    this.ports = ports;
    this.applyPorts();
  }

  setSelected(id: number) {
    this.selected = id;
    this.applyPorts();
  }

  setEthernetLink(up: boolean) {
    this.ethLed?.color.set(up ? 0x7dff5a : 0x6b7a3a);
    this.dirty = true;
  }

  setUsbActive(enabled: boolean, mounted: boolean) {
    if (!this.usbRingMat) return;
    this.usbRingMat.color.set(mounted ? 0x168a63 : 0x0a8de0);
    this.usbRingMat.opacity = enabled ? 0.95 : 0;
    this.dirty = true;
  }

  setStatusLed(color: string) {
    this.ledColor = color || "#000000";
    const isOff = this.ledColor.toLowerCase() === "#000000";
    const c = new THREE.Color(this.ledColor);
    if (this.ledCoreMat) {
      this.ledCoreMat.color.set(isOff ? 0x1a1e22 : c);
    }
    if (this.ledLight) {
      this.ledLight.color.copy(c);
      this.ledLight.intensity = isOff ? 0 : 9;
    }
    if (this.ledGlow) {
      this.ledGlow.visible = !isOff;
      (this.ledGlow.material as THREE.SpriteMaterial).color.copy(c);
    }
    this.dirty = true;
  }

  resetView() {
    this.target = { ...REST };
    this.dirty = true;
  }

  zoom(factor: number) {
    this.target.distance = THREE.MathUtils.clamp(this.target.distance * factor, 0.55, 1.6);
    if (this.reduceMotion) this.view.distance = this.target.distance;
    this.dirty = true;
  }

  /** Socket top centre in CSS pixels relative to the canvas, or null if behind the camera. */
  screenPosition(id: number): { x: number; y: number } | null {
    const { x, y } = socketPosition(id);
    const v = new THREE.Vector3(x, y, SOCKET.top + this.root.position.z).project(this.camera);
    if (v.z > 1) return null;
    const rect = this.canvas.getBoundingClientRect();
    return { x: ((v.x + 1) / 2) * rect.width, y: ((1 - v.y) / 2) * rect.height };
  }

  dispose() {
    this.disposed = true;
    cancelAnimationFrame(this.frame);
    this.resizeObserver.disconnect();
    this.root.traverse((object) => {
      const mesh = object as THREE.Mesh;
      mesh.geometry?.dispose();
      const materials = Array.isArray(mesh.material) ? mesh.material : mesh.material ? [mesh.material] : [];
      materials.forEach((m) => { (m as THREE.MeshStandardMaterial).map?.dispose(); m.dispose(); });
    });
    this.renderer.dispose();
  }

  /* ---------- state -> visuals ---------- */

  private applyPorts() {
    this.marks.forEach((mark, id) => {
      const port = this.ports.find((p) => p.id === id);
      const selected = id === this.selected;
      const hovered = id === this.hovered;
      let color = SELECT_COLOR;
      let opacity = 0;
      if (port?.state === "error") { color = new THREE.Color(0xe5484d); opacity = 0.95; }
      else if (port?.color) { color = new THREE.Color(port.color); opacity = 0.9; }
      else if (port?.state === "online") { color = new THREE.Color(0x168a63); opacity = 0.85; }
      // Inactive/disabled sockets show diagonal hatch lines; enabled sockets are clean.
      mark.hatch.visible = !port || port.state === "idle";
      if (selected) { color = SELECT_COLOR; opacity = 1; }
      else if (hovered) opacity = Math.max(opacity, 0.5);
      mark.ring.material.color.copy(color);
      mark.ring.material.opacity = opacity;
      mark.tag.material.color.copy(SELECT_COLOR);
      mark.tag.material.opacity = selected ? 1 : hovered ? 0.45 : 0;
      const housing = mark.housing as THREE.Mesh<THREE.BufferGeometry, THREE.MeshStandardMaterial>;
      housing.material.emissive.set(selected ? 0x0a4d80 : hovered ? 0x10324d : 0x000000);
    });
    this.dirty = true;
  }

  /* ---------- camera ---------- */

  private resize() {
    const rect = this.canvas.getBoundingClientRect();
    if (!rect.width || !rect.height) return;
    this.renderer.setSize(rect.width, rect.height, false);
    this.camera.aspect = rect.width / rect.height;
    const halfFov = THREE.MathUtils.degToRad(this.camera.fov / 2);
    const span = 41; // half of the footprint incl. connectors, with margin
    this.fitDistance = span / Math.tan(halfFov) / Math.min(1, this.camera.aspect);
    this.camera.updateProjectionMatrix();
    this.dirty = true;
  }

  private placeCamera() {
    const { azimuth, polar, distance } = this.view;
    const r = this.fitDistance * distance;
    this.camera.position.set(r * Math.sin(polar) * Math.sin(azimuth), -r * Math.sin(polar) * Math.cos(azimuth), r * Math.cos(polar));
    this.camera.lookAt(0, 0, 0);
  }

  private loop = () => {
    if (this.disposed) return;
    this.frame = requestAnimationFrame(this.loop);
    const ease = this.reduceMotion ? 1 : 0.14;
    let moving = false;
    for (const key of ["azimuth", "polar", "distance"] as const) {
      const delta = this.target[key] - this.view[key];
      if (Math.abs(delta) > 1e-4) { this.view[key] += delta * ease; moving = true; }
      else this.view[key] = this.target[key];
    }
    if (!moving && !this.dirty) return;
    this.dirty = false;
    this.placeCamera();
    this.renderer.render(this.scene, this.camera);
    this.onFrame?.();
  };

  /* ---------- pointer ---------- */

  private pickTarget(clientX: number, clientY: number): { kind: "port"; id: number } | { kind: "led" } | { kind: "usba" } | null {
    const rect = this.canvas.getBoundingClientRect();
    const ndc = new THREE.Vector2(((clientX - rect.left) / rect.width) * 2 - 1, -((clientY - rect.top) / rect.height) * 2 + 1);
    this.raycaster.setFromCamera(ndc, this.camera);
    const hit = this.raycaster.intersectObjects(this.pickables, false)[0];
    if (!hit) return null;
    if (hit.object.userData.led) return { kind: "led" };
    if (hit.object.userData.usba) return { kind: "usba" };
    if (typeof hit.object.userData.port === "number") return { kind: "port", id: hit.object.userData.port };
    if (hit.object === this.sticker && hit.uv) {
      const u = hit.uv.x, v = 1 - hit.uv.y;
      const g = TAG_COLS.findIndex(([a, b]) => u >= a && u <= b);
      const r = TAG_ROWS.findIndex(([a, b]) => v >= a && v <= b);
      if (g >= 0 && r >= 0) return { kind: "port", id: g * 4 + r };
    }
    return null;
  }

  private bindPointer() {
    const el = this.canvas;
    el.addEventListener("pointerdown", (e) => {
      if (e.button !== 0) return;
      this.pointer = { x: e.clientX, y: e.clientY, az: this.target.azimuth, polar: this.target.polar, moved: false, id: e.pointerId };
    });
    el.addEventListener("pointermove", (e) => {
      const p = this.pointer;
      if (p && p.id === e.pointerId) {
        const dx = e.clientX - p.x, dy = e.clientY - p.y;
        if (!p.moved && Math.hypot(dx, dy) < 5) return;
        if (!p.moved) el.setPointerCapture(e.pointerId);
        p.moved = true;
        this.target.azimuth = THREE.MathUtils.clamp(p.az - dx * 0.008, -Math.PI, Math.PI);
        this.target.polar = THREE.MathUtils.clamp(p.polar - dy * 0.006, 0.05, 1.45);
        if (this.reduceMotion) this.view = { ...this.target };
        this.dirty = true;
        return;
      }
      if (e.pointerType !== "mouse") return;
      const hit = this.pickTarget(e.clientX, e.clientY);
      const id = hit?.kind === "port" ? hit.id : null;
      el.style.cursor = hit === null ? "grab" : "pointer";
      if (id !== this.hovered) {
        this.hovered = id;
        this.applyPorts();
        this.options.onHover(id);
      }
    });
    const end = (e: PointerEvent) => {
      const p = this.pointer;
      this.pointer = undefined;
      if (!p || p.id !== e.pointerId) return;
      if (el.hasPointerCapture(e.pointerId)) el.releasePointerCapture(e.pointerId);
      if (!p.moved && e.type === "pointerup") {
        const hit = this.pickTarget(e.clientX, e.clientY);
        if (hit?.kind === "led") this.options.onSelectLed?.();
        else if (hit?.kind === "usba") this.options.onSelectUsb?.();
        else if (hit?.kind === "port") this.options.onSelect(hit.id);
      }
    };
    el.addEventListener("pointerup", end);
    el.addEventListener("pointercancel", end);
    el.addEventListener("pointerleave", () => {
      if (this.hovered === null) return;
      this.hovered = null;
      this.applyPorts();
      this.options.onHover(null);
    });
    el.addEventListener("dblclick", () => this.resetView());
    el.addEventListener("wheel", (e) => {
      if (!e.ctrlKey && !e.metaKey) return; // plain wheel scrolls the page
      e.preventDefault();
      this.target.distance = THREE.MathUtils.clamp(this.target.distance * Math.exp(e.deltaY * 0.002), 0.55, 1.6);
      this.dirty = true;
    }, { passive: false });
  }
}
