// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { test } from 'node:test';

import { ImpawsError, parse } from '../dist/index.js';

const bytes = (text) => new TextEncoder().encode(text);
const TRIANGLE = bytes('mtllib a.mtl\no first\nusemtl red\nv 0 0 0\nv 2 0 0\nv 0 3 0\nf 1 2 3\n');
const RED = bytes('newmtl red\nKd 1 0 0\n');

test('a file', async () => {
  const scene = await parse(readFileSync(new URL('../../../examples/models/character.glb', import.meta.url)));
  assert.equal(scene.info.sourceFormat, 'glb');
  assert.ok(scene.clips.length > 0 && scene.skeletons.length > 0);
  const [mesh] = scene.meshes;
  assert.equal(mesh.positions.length, mesh.vertexCount * 3);
  assert.ok(mesh.indices.every((index) => index < mesh.vertexCount));
  assert.equal(scene.nodes[scene.info.rootNodes[0]].parent, null);
});

test('other files', async () => {
  const asked = [];
  for (const files of [{ 'a.mtl': RED }, (path) => { asked.push(path); return RED; }]) {
    const scene = await parse(TRIANGLE, { format: 'obj', files });
    assert.deepEqual(scene.materials[scene.meshes[0].material].baseColorFactor, [1, 0, 0, 1]);
  }
  assert.deepEqual(asked, ['a.mtl']);
  assert.ok((await parse(TRIANGLE, { format: 'obj', files: {} })).report.length > 0);
  await parse(TRIANGLE, { format: 'obj', files: (path) => asked.push(path), externalFiles: false });
  assert.deepEqual(asked, ['a.mtl']);
  await assert.rejects(parse(TRIANGLE, { format: 'obj', files: () => { throw new TypeError('mine'); } }), /mine/);
});

test('errors', async () => {
  await assert.rejects(parse(bytes('v 0 0 zero\n'), { format: 'obj' }), (error) =>
    error instanceof ImpawsError && error.status === 'parse-error' && error.report[0].severity === 'error');
  await assert.rejects(parse(TRIANGLE, { format: 'obj', limits: { maxVertices: 2 } }), { status: 'limit-exceeded' });
  await assert.rejects(parse('text'), TypeError);
});

// One image of 2 x 1 pixels in it, and one next to it.
const PICTURE = bytes('{"asset": {"version": "2.0"}, "images": [{"uri": "data:image/vnd-ms.dds;base64,RERTIHwAAAAAAAAAAQAAAAIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAAAABBAAAAAAAAACAAAAD/AAAAAP8AAAAA/wAAAAD/AAAAAAAAAAAAAAAAAAAAAAAAAAAKFB4oMjxGUA=="}, {"uri": "there.dds"}]}');

test('images', async () => {
  assert.equal((await parse(PICTURE)).pixels, undefined);
  const scene = await parse(PICTURE, { decodeImages: true });
  assert.deepEqual(scene.pixels, [{ width: 2, height: 1, format: 'rgba8', data: new Uint8Array([10, 20, 30, 40, 50, 60, 70, 80]) }, null]);
  assert.ok(scene.report.some((entry) => entry.severity === 'error' && entry.message.includes('there.dds')));
  const files = { 'there.dds': Buffer.from(scene.images[0].bytes) };
  const large = await parse(PICTURE, { files, decodeImages: { format: 'rgba32f', width: 4, height: 3 } });
  for (const image of large.pixels) {
    assert.equal(image.data.length, 4 * 3 * 4);
    assert.ok(image.data instanceof Float32Array && Math.abs(image.data[0] - 10 / 255) < 0.04);
  }
  await assert.rejects(parse(PICTURE, { decodeImages: { format: 'rgb' } }), TypeError);
});

test('processing', async () => {
  const process = { steps: ['generate-normals', 'convert-to-left-handed'] };
  const [mesh] = (await parse(TRIANGLE, { format: 'obj', process })).meshes;
  assert.deepEqual([...mesh.normals].map((x) => x + 0), [0, 0, -1, 0, 0, -1, 0, 0, -1]);
  const model = readFileSync(new URL('../../../examples/models/character.glb', import.meta.url));
  const baked = await parse(model, { process: { steps: ['bake-animation'], bakeLayout: 'skin-matrices', bakeFrameRate: 10 } });
  assert.ok(baked.bakedClips.length > 0);
  for (const clip of baked.bakedClips) assert.equal(clip.data.length, clip.frameCount * clip.jointCount * 12);
  await assert.rejects(parse(TRIANGLE, { format: 'obj', process: { steps: ['bake'] } }), TypeError);
  await assert.rejects(parse(TRIANGLE, { format: 'obj', process: { steps: [], weldEpsilon: -1 } }), { status: 'invalid-argument' });
});

test('exporting', async () => {
  const files = { 'a.mtl': RED };
  for (const [format, ...names] of [['glb', 'scene.glb'], ['gltf', 'scene.gltf', 'scene.bin'], ['obj', 'scene.obj', 'scene.mtl'],
    ['stl', 'scene.stl'], ['ply', 'scene.ply']]) {
    const made = (await parse(TRIANGLE, { format: 'obj', files, export: { format } })).files;
    assert.deepEqual(made.map((file) => file.name), names);
    const again = await parse(made[0].bytes, { format, files: Object.fromEntries(made.map((file) => [file.name, file.bytes])) });
    assert.deepEqual([...again.meshes[0].positions], [0, 0, 0, 2, 0, 0, 0, 3, 0]);
  }
  const text = await parse(TRIANGLE, { format: 'obj', files, export: { format: 'stl', ascii: true } });
  assert.ok(new TextDecoder().decode(text.files[0].bytes).startsWith('solid'));
  await assert.rejects(parse(TRIANGLE, { format: 'obj', export: { format: 'fbx' } }), { status: 'unsupported' });
  await assert.rejects(parse(TRIANGLE, { format: 'obj', export: { format: 'max' } }), TypeError);
  // Images of other files move into a GLB.
  const scene = await parse(PICTURE);
  const there = { 'there.dds': scene.images[0].bytes };
  const { files: [glb] } = await parse(PICTURE, { files: there, export: { format: 'glb', embedImages: true } });
  assert.deepEqual((await parse(glb.bytes)).images.map((image) => image.encoding), ['png', 'png']);
});

test('many at once, and no memory is lost', async () => {
  const model = readFileSync(new URL('../../../examples/models/character.glb', import.meta.url));
  const scenes = await Promise.all(Array.from({ length: 8 }, () => parse(model)));
  for (const scene of scenes) assert.deepEqual(scene.meshes[0].positions, scenes[0].meshes[0].positions);
  // More than the 4 GB that WebAssembly can have, if anything of a scene stayed.
  const large = new Uint8Array(2 ** 28);
  for (let i = 0; i < 20; ++i) await parse(large, { format: 'stl' });
});
