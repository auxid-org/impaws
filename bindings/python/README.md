# Impaws for Python

Imports 3D models: glTF, FBX, OBJ, PLY and STL.

```python
import impaws

scene = impaws.load("model.glb")
for node in scene.nodes:
    for index in node.meshes:
        mesh = scene.meshes[index]
        material = scene.materials[mesh.material]
        print(node.name, mesh.vertex_count, "vertices", material.base_color_factor)
```

Arrays such as `mesh.positions` are read-only `memoryview`s of the library's memory. NumPy takes them without a copy, and the scene stays in memory as long as one of them is used:

```python
positions = numpy.asarray(mesh.positions)  # shape (vertex_count, 3), float32
```

What a mesh does not have is empty. An index that leads nowhere, such as the parent of a root node, is `None`.

`impaws.parse(data, "glb")` imports from memory. `files=` gives the files that the model refers to, as a dict or a function:

```python
scene = impaws.parse(obj, "obj", files={"model.mtl": mtl})
```

`decode_image` gives the pixels of an image, from PNG, JPEG, WebP, DDS and KTX2:

```python
image = scene.decode_image(0)
pixels = numpy.asarray(image.pixels)  # shape (height, width, 4), uint8
```

`process` gives a new scene that is easier to draw:

```python
ready = scene.process(impaws.ProcessSteps.GENERATE_NORMALS | impaws.ProcessSteps.WELD_VERTICES)
```

`save` writes it as glTF, GLB, OBJ, STL or PLY, and `export` gives the files as bytes. There is a Python warning for what a format cannot keep:

```python
scene.save("model.glb")
files = scene.export(impaws.Format.GLTF)  # {"scene.gltf": b"...", "scene.bin": b"..."}
```

A model that cannot be imported raises `impaws.ImpawsError`, with a `status` and all messages in `report`. Warnings are in `scene.report`.

## Installing

It builds the library, so you need CMake 3.28, Ninja and Clang 21 or newer, as [for the library](../../README.md#building-and-testing). On Linux and Windows, set `CC` and `CXX` to them:

```bash
CC=clang CXX=clang++ pip install "git+https://github.com/auxid-org/impaws.git#subdirectory=bindings/python"
```

The package works with every Python 3.10 and newer on the same kind of computer. The environment variable `IMPAWS_LIBRARY` makes it use another build of the library.
