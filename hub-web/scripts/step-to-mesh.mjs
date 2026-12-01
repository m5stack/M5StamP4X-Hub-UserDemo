#!/usr/bin/env node
// Convert the enclosure STEP into a compact mesh for src/board3d.ts.
//
// Output layout (little endian):
//   u32 magic "HUB1", u32 partCount
//   per part: u32 vertexCount, u32 indexCount
//   per part: i16 positions[vertexCount * 3] (0.01 mm units), u16 indices[indexCount]
// Normals are rebuilt in the browser.
import fs from "node:fs";
import path from "node:path";
import occtFactory from "occt-import-js";

const [input, output] = process.argv.slice(2);
if (!input || !output) {
  console.error("usage: step-to-mesh.mjs <model.stp> <out.bin>");
  process.exit(1);
}

const occt = await occtFactory();
const result = occt.ReadStepFile(new Uint8Array(fs.readFileSync(input)), {
  linearUnit: "millimeter",
  linearDeflectionType: "absolute_value",
  linearDeflection: 0.04,
  angularDeflection: 0.4,
});
if (!result.success) throw new Error("STEP import failed");

const parts = result.meshes.map((mesh) => {
  const pos = mesh.attributes.position.array;
  if (pos.length / 3 > 65535) throw new Error("part too large for u16 indices");
  return {
    positions: Int16Array.from(pos, (v) => Math.round(v * 100)),
    indices: Uint16Array.from(mesh.index.array),
  };
});

const header = new Uint32Array(2 + parts.length * 2);
header[0] = 0x31425548; // "HUB1"
header[1] = parts.length;
parts.forEach((part, i) => {
  header[2 + i * 2] = part.positions.length / 3;
  header[3 + i * 2] = part.indices.length;
});
const chunks = [header, ...parts.flatMap((p) => [p.positions, p.indices])].map((a) => Buffer.from(a.buffer, a.byteOffset, a.byteLength));
fs.mkdirSync(path.dirname(output), { recursive: true });
fs.writeFileSync(output, Buffer.concat(chunks));
const tris = parts.reduce((n, p) => n + p.indices.length / 3, 0);
console.log(`${output}: ${parts.length} parts, ${tris} triangles, ${fs.statSync(output).size} bytes`);
