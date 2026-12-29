// Prepare the supplied Sketchfab golf glove for the hand overlay.
// Usage: node renderer/tools/prepare-golf-glove.mjs
// The source is unrigged and contains many separate high-poly material meshes. This script
// welds/decimates them, creates WebXR hand joints and distance-based skin weights, and writes
// a compact single-mesh GLB consumed by hand-asset.py.
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const dir = path.join(root, 'assets', 'hands', 'golf');
const source = path.join(dir, 'source.glb');
const output = path.join(dir, 'right.glb');
const previewOutput = path.join(root, '..', 'dashboard', 'assets', 'hand-model-previews.rgb');
const cell = 0.002; // 2 mm vertex clustering keeps the overlay under the renderer's 16-bit limit.
const uvCell = 1 / 32; // retain texture seams while limiting UV duplicates.

const input = fs.readFileSync(source);
if (input.toString('ascii', 0, 4) !== 'glTF') throw new Error(`${source}: expected a binary glTF`);
let gltf, binary;
for (let offset = 12; offset < input.length;) {
  const length = input.readUInt32LE(offset), type = input.readUInt32LE(offset + 4);
  const chunk = input.subarray(offset + 8, offset + 8 + length);
  if (type === 0x4e4f534a) gltf = JSON.parse(chunk.toString('utf8'));
  if (type === 0x004e4942) binary = chunk;
  offset += 8 + ((length + 3) & ~3);
}
if (!gltf || !binary || gltf.skins?.length) throw new Error('Expected the supplied unrigged GLB.');
const asset = gltf.asset?.extras || {};
if (asset.license !== 'CC-BY-4.0 (http://creativecommons.org/licenses/by/4.0/)')
  throw new Error('The source GLB no longer reports the expected CC BY 4.0 license.');

function accessor(index) {
  const a = gltf.accessors[index], view = gltf.bufferViews[a.bufferView];
  const size = { SCALAR: 1, VEC2: 2, VEC3: 3, VEC4: 4 }[a.type];
  const bytes = { 5121: 1, 5123: 2, 5125: 4, 5126: 4 }[a.componentType];
  if (!size || !bytes || a.sparse) throw new Error(`Unsupported source accessor ${index}.`);
  const stride = view.byteStride || size * bytes;
  const base = (view.byteOffset || 0) + (a.byteOffset || 0);
  const read = a.componentType === 5126 ? (at) => binary.readFloatLE(at) :
    a.componentType === 5121 ? (at) => binary.readUInt8(at) :
    a.componentType === 5123 ? (at) => binary.readUInt16LE(at) : (at) => binary.readUInt32LE(at);
  const values = new Array(a.count);
  for (let i = 0; i < a.count; i++) {
    const at = base + i * stride;
    values[i] = size === 1 ? read(at) : Array.from({ length: size }, (_, k) => read(at + k * bytes));
  }
  return values;
}

const cells = new Map(), positions = [], normals = [], uvs = [], counts = [], triangles = [], triangleKeys = new Set();
for (const mesh of gltf.meshes || []) for (const primitive of mesh.primitives || []) {
  if ((primitive.mode ?? 4) !== 4 || primitive.attributes?.POSITION === undefined ||
      primitive.attributes?.NORMAL === undefined || primitive.attributes?.TEXCOORD_0 === undefined)
    throw new Error('Every source primitive must contain triangle positions, normals and UVs.');
  const pos = accessor(primitive.attributes.POSITION), nrm = accessor(primitive.attributes.NORMAL);
  const uv = accessor(primitive.attributes.TEXCOORD_0);
  const map = new Uint32Array(pos.length);
  for (let i = 0; i < pos.length; i++) {
    const p = pos[i].map((v) => v / 1000); // the Sketchfab source uses millimetres
    const t = uv[i];
    const key = p.map((v) => Math.round(v / cell)).join(',') + '|' + t.map((v) => Math.round(v / uvCell)).join(',');
    let index = cells.get(key);
    if (index === undefined) {
      index = positions.length;
      cells.set(key, index);
      positions.push([0, 0, 0]); normals.push([0, 0, 0]); uvs.push([0, 0]); counts.push(0);
    }
    map[i] = index;
    counts[index]++;
    for (let axis = 0; axis < 3; axis++) {
      positions[index][axis] += p[axis];
      normals[index][axis] += nrm[i][axis];
    }
    uvs[index][0] += t[0]; uvs[index][1] += t[1];
  }
  const sourceIndices = primitive.indices === undefined ? Array.from({ length: pos.length }, (_, i) => i) : accessor(primitive.indices);
  for (let i = 0; i + 2 < sourceIndices.length; i += 3) {
    const tri = [map[sourceIndices[i]], map[sourceIndices[i + 1]], map[sourceIndices[i + 2]]];
    if (new Set(tri).size !== 3) continue;
    const key = [...tri].sort((a, b) => a - b).join(',');
    if (triangleKeys.has(key)) continue;
    triangleKeys.add(key);
    triangles.push(tri);
  }
}
if (positions.length > 65535) throw new Error(`Decimation left ${positions.length} vertices; the overlay supports at most 65535.`);
for (let i = 0; i < positions.length; i++) {
  positions[i] = positions[i].map((v) => v / counts[i]);
  uvs[i] = uvs[i].map((v) => v / counts[i]);
  const n = Math.hypot(...normals[i]) || 1;
  normals[i] = normals[i].map((v) => v / n);
}

// Bind points follow the glove's palm-to-fingertip axis (+Z), measured against the source shape.
const bind = [
  [0, 0, 0.006],
  [-0.024, 0, 0.036], [-0.039, 0, 0.056], [-0.047, 0, 0.076], [-0.0322, 0.0015, 0.0957],
  [-0.025, -0.020, 0.061], [-0.025, -0.020, 0.088], [-0.025, -0.020, 0.112], [-0.025, -0.020, 0.138], [-0.025, -0.020, 0.168],
  [-0.006, 0, 0.069], [-0.006, 0, 0.099], [-0.006, 0, 0.127], [-0.006, 0, 0.153], [-0.006, 0, 0.178],
  [0.014, 0, 0.067], [0.014, 0, 0.095], [0.014, 0, 0.122], [0.014, 0, 0.147], [0.014, 0, 0.170],
  [0.033, 0, 0.060], [0.033, 0, 0.084], [0.033, 0, 0.108], [0.033, 0, 0.132], [0.033, 0, 0.165],
];
const segments = [];
for (let finger = 0; finger < 5; finger++) {
  const first = finger === 0 ? 0 : 5 + (finger - 1) * 5;
  const end = finger === 0 ? 4 : first + 4;
  for (let joint = first; joint < end; joint++) segments.push([joint, joint + 1]);
}
function distanceToSegment(point, a, b) {
  const d = b.map((v, k) => v - a[k]);
  const den = d.reduce((sum, v) => sum + v * v, 0) || 1;
  const t = Math.max(0, Math.min(1, point.reduce((sum, v, k) => sum + (v - a[k]) * d[k], 0) / den));
  const delta = point.map((v, k) => v - (a[k] + d[k] * t));
  return { t, d2: delta.reduce((sum, v) => sum + v * v, 0) };
}
const joints = [], weights = [];
for (const point of positions) {
  const nearest = segments.map(([a, b]) => ({ a, b, ...distanceToSegment(point, bind[a], bind[b]) }))
    .sort((a, b) => a.d2 - b.d2).slice(0, 2);
  const blend = new Map();
  for (const segment of nearest) {
    const influence = 1 / (segment.d2 + 0.000004);
    blend.set(segment.a, (blend.get(segment.a) || 0) + influence * (1 - segment.t));
    blend.set(segment.b, (blend.get(segment.b) || 0) + influence * segment.t);
  }
  const entries = [...blend].sort((a, b) => b[1] - a[1]).slice(0, 4);
  while (entries.length < 4) entries.push([0, 0]);
  const total = entries.reduce((sum, entry) => sum + entry[1], 0) || 1;
  const raw = entries.map((entry) => 255 * entry[1] / total), packed = raw.map(Math.floor);
  for (let n = 255 - packed.reduce((sum, value) => sum + value, 0), k = 0; n > 0; n--, k++) packed[k % 4]++;
  joints.push(...entries.map((entry) => entry[0])); weights.push(...packed);
}

const bytes = [];
function addView(data, target, componentType, type, count, normalized = false) {
  while (bytes.length % 4) bytes.push(0);
  const offset = bytes.length;
  const componentBytes = { 5121: 1, 5123: 2, 5126: 4 }[componentType];
  for (const value of data) {
    bytes.push(value & 255);
    if (componentBytes >= 2) bytes.push((value >>> 8) & 255);
    if (componentBytes === 4) bytes.push((value >>> 16) & 255, (value >>> 24) & 255);
  }
  const view = { buffer: 0, byteOffset: offset, byteLength: bytes.length - offset };
  if (target) view.target = target;
  const bufferView = views.push(view) - 1;
  const accessor = { bufferView, componentType, count, type };
  if (normalized) accessor.normalized = true;
  if (type === 'VEC3' && componentType === 5126 && target === 34962) {
    const values = Array.from({ length: count }, (_, i) => data.slice(i * 3, i * 3 + 3));
    accessor.min = [0, 1, 2].map((k) => Math.min(...values.map((p) => p[k])));
    accessor.max = [0, 1, 2].map((k) => Math.max(...values.map((p) => p[k])));
  }
  return accessors.push(accessor) - 1;
}
const views = [], accessors = [];
const flat = (values) => values.flat();
const positionAccessor = addView(flat(positions).map((v) => { const b = Buffer.allocUnsafe(4); b.writeFloatLE(v); return b.readUInt32LE(); }), 34962, 5126, 'VEC3', positions.length);
const normalAccessor = addView(flat(normals).map((v) => { const b = Buffer.allocUnsafe(4); b.writeFloatLE(v); return b.readUInt32LE(); }), 34962, 5126, 'VEC3', normals.length);
const jointsAccessor = addView(joints, 34962, 5121, 'VEC4', positions.length);
const weightsAccessor = addView(weights, 34962, 5121, 'VEC4', positions.length, true);
const uvAccessor = addView(flat(uvs).map((v) => { const b = Buffer.allocUnsafe(4); b.writeFloatLE(v); return b.readUInt32LE(); }),
  34962, 5126, 'VEC2', positions.length);
const indices = triangles.flat();
const indexAccessor = addView(indices, 34963, 5123, 'SCALAR', indices.length);
const ibm = [];
for (const [x, y, z] of bind) ibm.push(1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -x, -y, -z, 1);
const ibmAccessor = addView(ibm.map((v) => { const b = Buffer.allocUnsafe(4); b.writeFloatLE(v); return b.readUInt32LE(); }), 34962, 5126, 'MAT4', bind.length);
const jointNames = [
  'wrist', 'thumb-metacarpal', 'thumb-phalanx-proximal', 'thumb-phalanx-distal', 'thumb-tip',
  ...['index-finger', 'middle-finger', 'ring-finger', 'pinky-finger'].flatMap((finger) =>
    [`${finger}-metacarpal`, `${finger}-phalanx-proximal`, `${finger}-phalanx-intermediate`, `${finger}-phalanx-distal`, `${finger}-tip`]),
];
const outBin = Buffer.from(bytes);
const outGltf = {
  asset: { version: '2.0', generator: 'FrameHands golf glove preparation', extras: asset },
  scene: 0, scenes: [{ nodes: [0, ...jointNames.map((_, i) => i + 1)] }],
  nodes: [{ name: 'golf-glove', mesh: 0, skin: 0 }, ...jointNames.map((name, i) => ({ name, translation: bind[i] }))],
  meshes: [{ name: 'Golf glove', primitives: [{ attributes: { POSITION: positionAccessor, NORMAL: normalAccessor, JOINTS_0: jointsAccessor,
    WEIGHTS_0: weightsAccessor, TEXCOORD_0: uvAccessor }, indices: indexAccessor, mode: 4 }] }],
  skins: [{ name: 'Golf glove hand rig', inverseBindMatrices: ibmAccessor, joints: jointNames.map((_, i) => i + 1) }],
  accessors, bufferViews: views, buffers: [{ byteLength: outBin.length }],
};
let json = Buffer.from(JSON.stringify(outGltf));
while (json.length % 4) json = Buffer.concat([json, Buffer.from(' ')]);
while (outBin.length % 4) Buffer.concat([outBin, Buffer.from([0])]);
const total = 12 + 8 + json.length + 8 + outBin.length;
const header = Buffer.alloc(12); header.write('glTF', 0); header.writeUInt32LE(2, 4); header.writeUInt32LE(total, 8);
const jsonHeader = Buffer.alloc(8); jsonHeader.writeUInt32LE(json.length, 0); jsonHeader.writeUInt32LE(0x4e4f534a, 4);
const binHeader = Buffer.alloc(8); binHeader.writeUInt32LE(outBin.length, 0); binHeader.writeUInt32LE(0x004e4942, 4);
fs.writeFileSync(output, Buffer.concat([header, jsonHeader, json, binHeader, outBin]));
console.log(`wrote ${output}: ${positions.length} vertices, ${triangles.length} triangles`);

// The Sketchfab materials share a single 4096 px base-colour texture. Decode its PNG and
// box-filter it to the renderer's 512 px RGBA8 format; flip rows for OpenGL texture coordinates.
const image = gltf.images[gltf.textures[0].source], imageView = gltf.bufferViews[image.bufferView];
const png = binary.subarray(imageView.byteOffset || 0, (imageView.byteOffset || 0) + imageView.byteLength);
if (png.toString('hex', 0, 8) !== '89504e470d0a1a0a') throw new Error('Golf glove base colour must be a PNG.');
let pngWidth, pngHeight, bitDepth, colourType; const idat = [];
for (let at = 8; at < png.length;) {
  const size = png.readUInt32BE(at), kind = png.toString('ascii', at + 4, at + 8), data = png.subarray(at + 8, at + 8 + size);
  if (kind === 'IHDR') { pngWidth = data.readUInt32BE(0); pngHeight = data.readUInt32BE(4); bitDepth = data[8]; colourType = data[9]; }
  if (kind === 'IDAT') idat.push(data);
  at += size + 12;
}
if (bitDepth !== 8 || colourType !== 2) throw new Error('Expected an 8-bit RGB golf glove texture.');
const { inflateSync } = await import('node:zlib');
const packed = inflateSync(Buffer.concat(idat)), channels = 3, rowBytes = pngWidth * channels;
const pixels = Buffer.alloc(pngHeight * rowBytes);
function paeth(a, b, c) { const p = a + b - c, pa = Math.abs(p - a), pb = Math.abs(p - b), pc = Math.abs(p - c); return pa <= pb && pa <= pc ? a : pb <= pc ? b : c; }
for (let y = 0; y < pngHeight; y++) {
  const filter = packed[y * (rowBytes + 1)], src = y * (rowBytes + 1) + 1, dst = y * rowBytes;
  for (let x = 0; x < rowBytes; x++) {
    const raw = packed[src + x], left = x >= channels ? pixels[dst + x - channels] : 0;
    const up = y ? pixels[dst + x - rowBytes] : 0, upperLeft = y && x >= channels ? pixels[dst + x - rowBytes - channels] : 0;
    const value = filter === 0 ? raw : filter === 1 ? raw + left : filter === 2 ? raw + up :
      filter === 3 ? raw + Math.floor((left + up) / 2) : filter === 4 ? raw + paeth(left, up, upperLeft) : NaN;
    if (!Number.isFinite(value)) throw new Error(`Unsupported PNG filter ${filter}.`);
    pixels[dst + x] = value & 255;
  }
}
if (pngWidth % 8 || pngHeight % 8) throw new Error('Expected base-colour dimensions divisible by 8.');
const size = 512, rgba = Buffer.alloc(size * size * 4), step = pngWidth / size;
for (let y = 0; y < size; y++) for (let x = 0; x < size; x++) {
  const at = (y * size + x) * 4, top = (size - 1 - y) * step, left = x * step;
  for (let channel = 0; channel < 3; channel++) {
    let sum = 0;
    for (let dy = 0; dy < step; dy++) for (let dx = 0; dx < step; dx++)
      sum += pixels[((top + dy) * pngWidth + left + dx) * 3 + channel];
    rgba[at + channel] = Math.round(sum / (step * step));
  }
  rgba[at + 3] = 255;
}
fs.writeFileSync(path.join(dir, 'right.rgba'), rgba);
fs.writeFileSync(path.join(dir, 'left.rgba'), rgba);
console.log('wrote 512 x 512 golf glove textures');

// Compact front-view thumbnail matching the gallery's 160 x 150 RGB format.
const width = 160, height = 150, preview = Buffer.alloc(width * height * 3);
for (let y = 0; y < height; y++) for (let x = 0; x < width; x++) {
  const i = (y * width + x) * 3, glow = Math.max(0, 1 - Math.hypot((x - 80) / 100, (y - 67) / 100));
  preview[i] = 24 + glow * 11; preview[i + 1] = 33 + glow * 12; preview[i + 2] = 39 + glow * 14;
}
const depth = new Float32Array(width * height); depth.fill(-Infinity);
const screen = positions.map(([x, , z]) => [80 + x * 720, 143 - z * 720]);
const light = [0.38, 0.25, 0.89];
for (const tri of triangles) {
  const [a, b, c] = tri.map((v) => screen[v]);
  const minX = Math.max(1, Math.floor(Math.min(a[0], b[0], c[0]))), maxX = Math.min(width - 2, Math.ceil(Math.max(a[0], b[0], c[0])));
  const minY = Math.max(1, Math.floor(Math.min(a[1], b[1], c[1]))), maxY = Math.min(height - 2, Math.ceil(Math.max(a[1], b[1], c[1])));
  const area = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
  if (Math.abs(area) < 0.001) continue;
  const n = normals[tri[0]].map((v, k) => v + normals[tri[1]][k] + normals[tri[2]][k]);
  const nl = Math.hypot(...n) || 1, shade = 0.56 + 0.44 * Math.max(0, n.reduce((s, v, k) => s + v / nl * light[k], 0));
  const base = [145, 171, 160];
  for (let y = minY; y <= maxY; y++) for (let x = minX; x <= maxX; x++) {
    const p = [x + 0.5, y + 0.5];
    const u = ((b[0] - p[0]) * (c[1] - p[1]) - (b[1] - p[1]) * (c[0] - p[0])) / area;
    const v = ((c[0] - p[0]) * (a[1] - p[1]) - (c[1] - p[1]) * (a[0] - p[0])) / area;
    const w = 1 - u - v;
    if (u < -0.001 || v < -0.001 || w < -0.001) continue;
    const d = u * positions[tri[0]][1] + v * positions[tri[1]][1] + w * positions[tri[2]][1], at = y * width + x;
    if (d <= depth[at]) continue;
    depth[at] = d;
    const i = at * 3;
    for (let k = 0; k < 3; k++) preview[i + k] = base[k] * shade;
  }
}
const modelCount = fs.readFileSync(path.join(root, '..', 'config', 'hand-models.tsv'), 'utf8')
  .split(/\r?\n/).filter((line) => line.trim()).length;
const oldPreviews = fs.readFileSync(previewOutput), previewBytes = width * height * 3;
const priorCount = modelCount - 1;
if (oldPreviews.length !== priorCount * previewBytes && oldPreviews.length !== modelCount * previewBytes)
  throw new Error(`${previewOutput}: expected ${priorCount} or ${modelCount} thumbnails, found ${oldPreviews.length / previewBytes}.`);
const allPreviews = Buffer.alloc(modelCount * previewBytes);
oldPreviews.copy(allPreviews, 0, 0, priorCount * previewBytes);
preview.copy(allPreviews, priorCount * previewBytes);
fs.writeFileSync(previewOutput, allPreviews);
console.log(`updated final gallery thumbnail in ${previewOutput}`);
