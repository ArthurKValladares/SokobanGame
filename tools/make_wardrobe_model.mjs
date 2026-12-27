#!/usr/bin/env node
// Generate the Wardrobe model: a short passage that leads one way.
//
// Coordinates use the engine's tile space: x/y cover one cell and z points
// upward. The GLB conversion below maps that to glTF's X/Y/Z convention. The
// passage leads along x, from side to side of the board; a quarter turn of the
// tile makes it lead from top to bottom. An arch stands at both of its ends. A
// carpet with an arrow for each way runs through them, which shows them from
// above. The two other sides are closed to heroes: a rail joins the arches there,
// with a drawn curtain below it and not a wall, as a rock may still pass. A brass
// crown on the ridge supports the separately rendered character miniature.

import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const output = path.join(root, "assets", "custom", "models", "wardrobe.glb");

const sub = (a, b) => [a[0] - b[0], a[1] - b[1], a[2] - b[2]];
const cross = (a, b) => [
  a[1] * b[2] - a[2] * b[1],
  a[2] * b[0] - a[0] * b[2],
  a[0] * b[1] - a[1] * b[0],
];
const dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
const normalized = (v) => {
  const length = Math.sqrt(dot(v, v));
  return [v[0] / length, v[1] / length, v[2] / length];
};

class Primitive {
  positions = [];
  normals = [];

  triangle(a, b, c, outward) {
    let normal = cross(sub(b, a), sub(c, a));
    if (dot(normal, outward) < 0) {
      [b, c] = [c, b];
      normal = normal.map((value) => -value);
    }
    if (dot(normal, normal) < 1e-18) return;
    normal = normalized(normal);
    for (const vertex of [a, b, c]) {
      this.positions.push(vertex);
      this.normals.push(normal);
    }
  }

  quad(a, b, c, d, outward) {
    this.triangle(a, b, c, outward);
    this.triangle(a, c, d, outward);
  }

  box(x0, y0, z0, x1, y1, z1) {
    this.quad([x0, y0, z0], [x0, y1, z0], [x0, y1, z1], [x0, y0, z1], [-1, 0, 0]);
    this.quad([x1, y0, z0], [x1, y0, z1], [x1, y1, z1], [x1, y1, z0], [1, 0, 0]);
    this.quad([x0, y0, z0], [x0, y0, z1], [x1, y0, z1], [x1, y0, z0], [0, -1, 0]);
    this.quad([x0, y1, z0], [x1, y1, z0], [x1, y1, z1], [x0, y1, z1], [0, 1, 0]);
    this.quad([x0, y0, z0], [x1, y0, z0], [x1, y1, z0], [x0, y1, z0], [0, 0, -1]);
    this.quad([x0, y0, z1], [x0, y1, z1], [x1, y1, z1], [x1, y0, z1], [0, 0, 1]);
  }
}

// An arch across the way through, `depth` thick, whose middle is at `x`.
const spring = 0.57;
const outer = 0.5;
const inner = 0.415;
const segments = 20;

function addArch(mesh, x, depth) {
  const x0 = x - depth / 2;
  const x1 = x + depth / 2;
  mesh.box(x0, 0.5 - outer, 0.03, x1, 0.5 - inner, spring);
  mesh.box(x0, 0.5 + inner, 0.03, x1, 0.5 + outer, spring);
  for (let i = 0; i < segments; ++i) {
    const a = Math.PI * i / segments;
    const b = Math.PI * (i + 1) / segments;
    const ring = (radius, angle, along) =>
      [along, 0.5 + radius * Math.cos(angle), spring + radius * Math.sin(angle)];
    mesh.quad(ring(outer, a, x0), ring(inner, a, x0), ring(inner, b, x0), ring(outer, b, x0), [-1, 0, 0]);
    mesh.quad(ring(outer, a, x1), ring(outer, b, x1), ring(inner, b, x1), ring(inner, a, x1), [1, 0, 0]);
    const middle = (a + b) * 0.5;
    const radial = [0, Math.cos(middle), Math.sin(middle)];
    mesh.quad(ring(outer, a, x0), ring(outer, b, x0), ring(outer, b, x1), ring(outer, a, x1), radial);
    mesh.quad(ring(inner, a, x0), ring(inner, a, x1), ring(inner, b, x1), ring(inner, b, x0),
      radial.map((value) => -value));
  }
}

// A flat piece between z0 and z1 whose outline is the convex polygon `points`.
function addPlate(mesh, points, z0, z1) {
  const center = [0, 1].map((axis) => points.reduce((sum, p) => sum + p[axis], 0) / points.length);
  points.forEach((a, index) => {
    const b = points[(index + 1) % points.length];
    mesh.triangle([...center, z1], [...a, z1], [...b, z1], [0, 0, 1]);
    const outward = [(a[0] + b[0]) / 2 - center[0], (a[1] + b[1]) / 2 - center[1], 0];
    mesh.quad([...a, z0], [...b, z0], [...b, z1], [...a, z1], outward);
  });
}

function addCylinder(mesh, centerX, centerY, radius, z0, z1, segments = 16) {
  for (let i = 0; i < segments; ++i) {
    const a = Math.PI * 2 * i / segments;
    const b = Math.PI * 2 * (i + 1) / segments;
    const pa = [centerX + radius * Math.cos(a), centerY + radius * Math.sin(a)];
    const pb = [centerX + radius * Math.cos(b), centerY + radius * Math.sin(b)];
    mesh.triangle([centerX, centerY, z0], [pb[0], pb[1], z0], [pa[0], pa[1], z0], [0, 0, -1]);
    mesh.triangle([centerX, centerY, z1], [pa[0], pa[1], z1], [pb[0], pb[1], z1], [0, 0, 1]);
    mesh.quad(
      [pa[0], pa[1], z0], [pb[0], pb[1], z0],
      [pb[0], pb[1], z1], [pa[0], pa[1], z1],
      [Math.cos((a + b) * 0.5), Math.sin((a + b) * 0.5), 0],
    );
  }
}

const archX = 0.37;
const wood = new Primitive();
for (const x of [0.5 - archX, 0.5 + archX]) addArch(wood, x, 0.11);
// The ridge holds the arches together. Nothing else is above the carpet, so that
// it and a hero on it are seen from above.
wood.box(0.5 - archX, 0.455, 0.985, 0.5 + archX, 0.545, 1.07);

const brass = new Primitive();
for (const x of [0.5 - archX, 0.5 + archX]) {
  for (const y of [0.0425, 0.9575]) brass.box(x - 0.075, y - 0.0625, 0.02, x + 0.075, y + 0.0625, 0.1);
}
addCylinder(brass, 0.5, 0.5, 0.135, 1.07, 1.17, 16);
// The carpet's hems, and two arrows between the arches that point both ways.
for (const y of [0.235, 0.765]) brass.box(0.0, y - 0.014, 0.02, 1.0, y + 0.014, 0.042);
for (const side of [-1, 1]) {
  const x = (along) => 0.5 + side * along;
  for (const half of [-1, 1]) {
    addPlate(brass, [[x(0.29), 0.5], [x(0.19), 0.5], [x(0.05), 0.5 + half * 0.17], [x(0.15), 0.5 + half * 0.17]],
      0.034, 0.044);
  }
}

const cloth = new Primitive();
cloth.box(0.0, 0.235, 0.02, 1.0, 0.765, 0.036);

// A drawn curtain whose folds sway about `y`.
function addCurtain(mesh, y, x0, x1, z0, z1) {
  const folds = 6;
  const steps = folds * 8;
  const half = 0.014;
  const at = (i) => {
    const x = x0 + (x1 - x0) * i / steps;
    return [x, y + 0.021 * Math.sin(Math.PI * 2 * folds * i / steps)];
  };
  for (let i = 0; i < steps; ++i) {
    const a = at(i);
    const b = at(i + 1);
    const normal = [a[1] - b[1], b[0] - a[0], 0];
    const side = (p, s, z) => [p[0], p[1] + s * half, z];
    mesh.quad(side(a, 1, z0), side(b, 1, z0), side(b, 1, z1), side(a, 1, z1), normal);
    mesh.quad(side(a, -1, z0), side(b, -1, z0), side(b, -1, z1), side(a, -1, z1), normal.map((value) => -value));
    mesh.quad(side(a, -1, z1), side(b, -1, z1), side(b, 1, z1), side(a, 1, z1), [0, 0, 1]);
  }
}

// Low enough to see a hero between them.
for (const y of [0.045, 0.955]) {
  addCurtain(cloth, y, 0.18, 0.82, 0.0, 0.47);
  wood.box(0.18, y - 0.04, 0.46, 0.82, y + 0.04, 0.53);
}

const materials = [
  {
    name: "Warm Wood",
    pbrMetallicRoughness: {
      baseColorFactor: [0.32, 0.105, 0.035, 1],
      metallicFactor: 0,
      roughnessFactor: 0.72,
    },
  },
  {
    name: "Brass",
    pbrMetallicRoughness: {
      baseColorFactor: [0.78, 0.44, 0.09, 1],
      metallicFactor: 0.92,
      roughnessFactor: 0.27,
    },
  },
  {
    name: "Red Cloth",
    pbrMetallicRoughness: {
      baseColorFactor: [0.42, 0.022, 0.03, 1],
      metallicFactor: 0,
      roughnessFactor: 0.9,
    },
  },
];

const toGltf = ([x, y, z]) => [x, z, -y];
const binaryParts = [];
let binaryLength = 0;
const bufferViews = [];
const accessors = [];
const gltfPrimitives = [];

function appendBuffer(buffer, target) {
  const padding = (4 - binaryLength % 4) % 4;
  if (padding) {
    binaryParts.push(Buffer.alloc(padding));
    binaryLength += padding;
  }
  const offset = binaryLength;
  binaryParts.push(buffer);
  binaryLength += buffer.length;
  bufferViews.push({ buffer: 0, byteOffset: offset, byteLength: buffer.length, target });
  return bufferViews.length - 1;
}

function addPrimitive(primitive, material) {
  const positions = primitive.positions.map(toGltf);
  const normals = primitive.normals.map(toGltf);
  const uvs = primitive.positions.map(([x, y]) => [x, y]);
  const positionData = Buffer.alloc(positions.length * 12);
  const normalData = Buffer.alloc(normals.length * 12);
  const uvData = Buffer.alloc(uvs.length * 8);
  const indexData = Buffer.alloc(positions.length * 4);
  positions.forEach((value, index) => value.forEach((n, axis) => positionData.writeFloatLE(n, index * 12 + axis * 4)));
  normals.forEach((value, index) => value.forEach((n, axis) => normalData.writeFloatLE(n, index * 12 + axis * 4)));
  uvs.forEach((value, index) => value.forEach((n, axis) => uvData.writeFloatLE(n, index * 8 + axis * 4)));
  positions.forEach((_, index) => indexData.writeUInt32LE(index, index * 4));
  const min = [0, 1, 2].map((axis) => Math.min(...positions.map((p) => p[axis])));
  const max = [0, 1, 2].map((axis) => Math.max(...positions.map((p) => p[axis])));
  const positionAccessor = accessors.push({
    bufferView: appendBuffer(positionData, 34962), componentType: 5126,
    count: positions.length, type: "VEC3", min, max,
  }) - 1;
  const normalAccessor = accessors.push({
    bufferView: appendBuffer(normalData, 34962), componentType: 5126,
    count: normals.length, type: "VEC3",
  }) - 1;
  const uvAccessor = accessors.push({
    bufferView: appendBuffer(uvData, 34962), componentType: 5126,
    count: uvs.length, type: "VEC2",
  }) - 1;
  const indexAccessor = accessors.push({
    bufferView: appendBuffer(indexData, 34963), componentType: 5125,
    count: positions.length, type: "SCALAR",
  }) - 1;
  gltfPrimitives.push({
    attributes: { POSITION: positionAccessor, NORMAL: normalAccessor, TEXCOORD_0: uvAccessor },
    indices: indexAccessor,
    material,
    mode: 4,
  });
}

addPrimitive(wood, 0);
addPrimitive(brass, 1);
addPrimitive(cloth, 2);
const binary = Buffer.concat(binaryParts);
const document = {
  asset: { version: "2.0", generator: "tools/make_wardrobe_model.mjs" },
  scene: 0,
  scenes: [{ nodes: [0] }],
  nodes: [{ mesh: 0, name: "Wardrobe" }],
  meshes: [{ name: "Wardrobe", primitives: gltfPrimitives }],
  materials,
  buffers: [{ byteLength: binary.length }],
  bufferViews,
  accessors,
};
let json = Buffer.from(JSON.stringify(document));
json = Buffer.concat([json, Buffer.alloc((4 - json.length % 4) % 4, 0x20)]);
const paddedBinary = Buffer.concat([binary, Buffer.alloc((4 - binary.length % 4) % 4)]);
const total = 12 + 8 + json.length + 8 + paddedBinary.length;
const glb = Buffer.alloc(total);
glb.writeUInt32LE(0x46546c67, 0);
glb.writeUInt32LE(2, 4);
glb.writeUInt32LE(total, 8);
glb.writeUInt32LE(json.length, 12);
glb.writeUInt32LE(0x4e4f534a, 16);
json.copy(glb, 20);
const binaryHeader = 20 + json.length;
glb.writeUInt32LE(paddedBinary.length, binaryHeader);
glb.writeUInt32LE(0x004e4942, binaryHeader + 4);
paddedBinary.copy(glb, binaryHeader + 8);
fs.mkdirSync(path.dirname(output), { recursive: true });
if (!fs.existsSync(output) || !fs.readFileSync(output).equals(glb)) {
  fs.writeFileSync(output, glb);
}
console.log(`Wrote ${output} (${wood.positions.length + brass.positions.length + cloth.positions.length} vertices)`);
