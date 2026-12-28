// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// Only has to compile: the types are right if this is.

import { ImpawsError, parse, version, type Limits, type Mesh, type Scene } from '../dist/index.js';

const limits: Limits = { maxVertices: 1000 };
const scene: Scene = await parse(new Uint8Array(3), { format: 'glb', limits, files: (path) => (path ? new ArrayBuffer(1) : null) });
const mesh: Mesh | undefined = scene.meshes[0];
if (mesh?.primitive === 'triangles') {
  const positions: Float32Array = mesh.positions;
  const parent: number | null | undefined = scene.nodes[0]?.parent;
  const ior: number | undefined = scene.materials[mesh.material]?.volume?.thicknessFactor;
  console.log(positions.length, parent, ior, scene.info.metadata.get('x'), await version());
}
try {
  await parse(new ArrayBuffer(0));
} catch (error) {
  if (error instanceof ImpawsError && error.status === 'parse-error') console.log(error.report[0]?.sourceFile);
}
const { pixels } = await parse(new Uint8Array(3), { decodeImages: { format: 'rgba16', width: 64 } });
console.log(pixels[0]?.data.length);
const { bakedClips } = await parse(new Uint8Array(3), { process: { steps: ['bake-animation'], bakeLayout: 'skin-matrices' } });
console.log(bakedClips[0]?.frameCount);
const { files } = await parse(new Uint8Array(3), { export: { format: 'glb', embedImages: true } });
console.log(files[0]?.name, files[0]?.bytes.length);
// @ts-expect-error: they are only decoded if that is asked for.
console.log(scene.pixels);
// @ts-expect-error: there is no such format of an index.
const wrong: string = scene.nodes[0]!.parent;
console.log(wrong);
