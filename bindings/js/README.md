# Impaws for JavaScript and TypeScript

Imports 3D models: glTF, FBX, OBJ, PLY and STL. It is WebAssembly, so it runs in browsers, in workers and in Node.

```js
import { parse } from 'impaws';

const response = await fetch('model.glb');
const scene = await parse(await response.arrayBuffer());
for (const node of scene.nodes)
  for (const index of node.meshes) {
    const mesh = scene.meshes[index];
    console.log(node.name, mesh.vertexCount, scene.materials[mesh.material].baseColorFactor);
  }
```

A scene consists of plain objects and typed arrays of its own, so there is nothing to free. `mesh.positions` is a `Float32Array` with x, y and z of each vertex, ready for a buffer of WebGL or WebGPU. What a mesh does not have is empty. An index that leads nowhere, such as the parent of a root node, is `null`.

`files` gives the files that the model refers to, as an object or a function:

```js
const scene = await parse(obj, { format: 'obj', files: { 'model.mtl': mtl } });
```

With `decodeImages: true`, `scene.pixels[i]` has the pixels of `scene.images[i]`, from PNG, JPEG, WebP, DDS and KTX2.

`process` changes the scene, such as `{ steps: ['generate-normals', 'weld-vertices'] }`.

With `export: { format: 'glb' }`, `scene.files` has the model as GLB, each file with its `name` and `bytes`. `'gltf'`, `'obj'`, `'stl'` and `'ply'` work too, so this converts models.

A model that cannot be imported throws an `ImpawsError`, with a `status` such as `'parse-error'` and all messages in `report`. Warnings are in `scene.report`.

Importing keeps the thread busy. For large models in a page, call it in a worker.

## Building

With [Emscripten](https://emscripten.org) 7.0.1, CMake and Ninja:

```bash
npm run build
npm test
npm pack
```

`npm pack` makes a file that `npm install <file>` takes in another project. All of the package is in `dist/`.
