<div align="center">
  <img src="logo.png" alt="Impaws Logo" width="170" style="border-radius: 1.15rem;"/>
  <br/>

  <img src="https://img.shields.io/badge/license-Apache_2.0-darkblue.svg" alt="License"/>
  <img src="https://img.shields.io/badge/standard-C%2B%2B20-darkred.svg" alt="C++ Standard"/>
  <img src="https://img.shields.io/badge/compiler-Clang_21+-darkgreen.svg" alt="Compiler"/>
  <img src="https://img.shields.io/badge/platforms-Linux | Windows | macOS | WASM-darkslateblue.svg" alt="Platforms"/>

  <p style="padding-top: 0.2rem;">
    <b>Impaws: Modern Asset Importer Library</b>
  </p>
</div>

Impaws is a C++20 library for importing 3D assets: meshes, materials, scenes, skeletons and animations. It is written the [Rigid C++](https://github.com/I-A-S/Rigid-Cpp) way, with no exceptions, no RTTI and explicit allocators, and is built on [Auxid](https://github.com/auxid-org/libauxid).

Bindings are available for **C, C++17, Rust, Python and JavaScript/TypeScript**.

<div align="center">
  <a href="https://auxid-org.github.io/impaws/?example">
    <img src="docs/viewer.png" alt="The Impaws viewer with an FBX model: its nodes on the left, the selected mesh in a box on the right" width="820"/>
  </a>
  <p>The viewer with a model from Maya.</p>
</div>

<b><a href="https://auxid-org.github.io/impaws/">Try the viewer in your browser!</a></b>

## You're in safe paws

We gave Impaws and [assimp](https://github.com/assimp/assimp) the same 100,000 broken model files, with the same checks and limits:

| | Impaws | assimp 6.0.6 | assimp master |
| --- | ---: | ---: | ---: |
| Files with a memory error | **0** | 3 | 3 |
| Files that need more than 2 GB of memory | **0** | 305 | 279 |
| Files that take more than 10 seconds | **0** | 67 | 67 |
| Places in the code with undefined behavior | **0** | 11 | 11 |
| Ways to open a file outside of the model's folder, of 10 tried | **0** | 6 | 6 |

Impaws also refuses more of the broken files, which is a part of the difference. [How we measured this, what it does not say, and how to repeat it](tests/security/README.md).

## Use of AI in Impaws

Impaws is built on [Auxid](https://github.com/auxid-org/libauxid), IASoft's effort to build a platform that lets AI agents write safer and more stable code. **Human engineers make the design and architectural decisions and direct the agents that write the actual code.** As our [AI-Human Map](AI-Human-Map.md) shows, **most of Impaws was written this way: by agents, led by IASoft engineers.**

We're watching with curiosity how AI is shaping our industry. It's already a core part of software engineering, and we seem to be heading towards a future where agents write most production code.

## Quick start

### Linking

Impaws has three interfaces. Which one you use depends on your compiler:

| Your compiler | Interface | Link with |
| --- | --- | --- |
| Clang 21 or newer (22 on Windows), with C++20 or newer | C++ modules: `import impaws;` | `impaws` |
| Any other C++ compiler, with C++17 or newer | [impaws.hpp](include/impaws/impaws.hpp), a header-only wrapper in standard C++ | `impaws::impaws` |
| Any C compiler, with C99 or newer | [impaws.h](include/impaws/impaws.h), a plain C header | `impaws::impaws` |

The modules are the first choice, because [Auxid's validator](https://github.com/auxid-org/auxid-cli) can check the code that uses them. Clang builds them together with your program, so both need the same C++ standard.

The two headers use Impaws as a shared library with a C API, so your compiler and C++ standard don't have to match the ones it was built with. Building that library still takes Clang. The C++ wrapper has the names and classes of the modules, and CI tests it with GCC and Microsoft's `cl`. Use either the modules or the wrapper in one file, not both. [Using it from another compiler](#using-it-from-another-compiler) has more, and there are [bindings for Python, Rust and JavaScript](#python-rust-and-javascript) too.

### A first program

In a project made with `auxid new`, `auxid add package impaws` is all it takes. Then `import impaws;` gives you the C++ API.

Other programs use Impaws through CMake. [Build it](#building-and-testing), then install it as one shared library with everything inside:

```bash
cmake --install out/build/impaws-x64-linux --config Release --component impaws --prefix /where/you/want/it
```

Your project then finds it like any other CMake package:

```cmake
find_package(impaws 1.0 REQUIRED)
target_link_libraries(MyProgram PRIVATE impaws::impaws)
```

This is a whole program with the C++17 header. It prints the size of every mesh of a model:

```cpp
#include <impaws/impaws.hpp>

#include <cstdio>

auto main(int argc, char **argv) -> int
{
  auto loaded = impaws::Scene::load(argc > 1 ? argv[1] : "model.glb");
  if (loaded.is_err())
  {
    std::printf("%s\n", loaded.unwrap_err().describe().c_str());
    return 1;
  }
  const impaws::Scene scene = std::move(loaded).unwrap();
  for (std::uint32_t i = 0; i < scene.get_counts().meshes; ++i)
  {
    const impaws::Mesh mesh = scene.get_mesh(i).unwrap();
    std::printf("%s: %u vertices, %u indices\n", mesh.name.data, mesh.vertex_count, mesh.indices.count);
  }
  return 0;
}
```

With Clang and `import impaws;`, the calls are the same, and the data is there directly, such as `scene->meshes[0].positions`.

[tests/consumer](tests/consumer) is a complete project that uses the installed library.

## What's in it

| Part | What it does |
| --- | --- |
| [`impaws`](src/modules/impaws.cppm) | The C++ API: file formats and the version. Brings in the two modules below |
| [`impaws.scene`](src/modules/impaws-scene.cppm) | `Scene`: importing it from a file or from memory, reading it, and what can be done with it |
| [`impaws.definitions`](src/modules/impaws-definitions.cppm) | What a scene consists of, and options, reports and results |
| [`impaws/impaws.h`](include/impaws/impaws.h) | The C API |
| [`impaws/impaws.hpp`](include/impaws/impaws.hpp) | The C API with the names and the shape of the C++ API, for C++17 |
| [`bindings`](bindings/README.md) | Python, Rust, and JavaScript and TypeScript |

| What | Which |
| --- | --- |
| Import | glTF 2.0 (.gltf and .glb), also compressed with Draco or meshopt; FBX, also with subdivision surfaces, NURBS and geometry caches; OBJ with its MTL materials; PLY; STL |
| Export | glTF 2.0 (.gltf and .glb), OBJ, PLY and STL |
| Decode images | PNG, JPEG, WebP, DDS and KTX2 |
| Process | Normals, tangents, welding, vertex order, weights, hierarchy, duplicates, baked animations and conventions |

All files give the same kind of scene. Vectors, quaternions and matrices are those of [iamath](https://github.com/auxid-org/iamath).

There is also a [viewer](viewer/README.md), which shows models [in the browser](https://auxid-org.github.io/impaws/) or in a window. The [examples](examples/README.md) show how to draw a model with OpenGL, Vulkan, Direct3D 11 and 12 and WebGPU, and how to play its animations.

## Python, Rust and JavaScript

All three have the same records, written from the C header, and can do all of the above. They import a model in one call:

```python
scene = impaws.load("model.glb")                                  # Python
```

```rust
let scene = Scene::load("model.glb", &ImportOptions::default())?; // Rust
```

```js
const scene = await parse(await response.arrayBuffer());          // JavaScript, in browsers and Node
```

[bindings](bindings/README.md) tells how to install and use them. They are not on PyPI, crates.io or npm yet.

## Using it from another compiler

The C++ API needs Clang. The C API doesn't: it comes as a shared library with everything inside, which works from GCC, Microsoft's `cl` and any language that can call C. For C++17 there is `impaws.hpp` on top of it.

CI builds [tests/consumer](tests/consumer) with GCC and with `cl`. The code behind the C API is the same checked code, but the compiler can't stop your side from using a scene after `impaws_scene_destroy()`.

## Building and testing

You need CMake 3.28 or newer, Ninja, and Clang 21 or newer (22 or newer on Windows, because of Microsoft's C++ library). Clone with submodules:

```bash
git clone --recursive https://github.com/auxid-org/impaws.git
```

Then build and run the tests:

```bash
cmake --preset impaws-x64-linux
cmake --build --preset impaws-x64-linux --config Release
ctest --preset impaws-x64-linux --output-on-failure
```

| Target | Preset |
| --- | --- |
| Linux x64 | `impaws-x64-linux` |
| Linux ARM64 | `impaws-arm64-linux` (cross-compiled) |
| macOS | `impaws-arm64-darwin` (Homebrew LLVM: `brew install llvm ninja`) |
| Windows | `impaws-x64-windows-clang`, `impaws-arm64-windows-clang` |
| WebAssembly | `impaws-wasm32-emscripten` |

AppleClang doesn't work; use Homebrew LLVM on macOS. [CI](.github/workflows/ci.yaml) builds and tests on Linux, Windows, macOS and WebAssembly.

To run the Strict checks, install the [`auxid` command](https://github.com/auxid-org/auxid-cli) and run:

```bash
auxid validate
```

After changing code, commit it and run `python3 tools/authorship_map.py` to update the [AI-Human Map](AI-Human-Map.md). CI checks that it is up to date.

## Dependencies

Auxid, iamath and the vendored libraries below are git submodules or files under `vendor/`. meshoptimizer and earcut.hpp are fetched by CMake at configure time, pinned to release tags.

| Library | License |
| --- | --- |
| [Auxid](https://github.com/auxid-org/libauxid) | Apache-2.0 or MIT |
| [ufbx](https://github.com/ufbx/ufbx) | MIT or public domain |
| [cgltf](https://github.com/jkuhlmann/cgltf) | MIT |
| [Wuffs](https://github.com/google/wuffs) | Apache-2.0 |
| [MikkTSpace](https://github.com/mmikk/MikkTSpace) | zlib |
| [stb_image_resize2](https://github.com/nothings/stb) | MIT or public domain |
| [iamath](https://github.com/auxid-org/iamath) | Apache-2.0 |
| [meshoptimizer](https://github.com/zeux/meshoptimizer) | MIT |
| [earcut.hpp](https://github.com/mapbox/earcut.hpp) | ISC |

## License

Impaws is licensed under the [Apache License, Version 2.0](LICENSE).

Unless you explicitly state otherwise, any contribution you submit for inclusion in Impaws is licensed as above, without any additional terms or conditions.

The libraries listed under [Dependencies](#dependencies) keep their own licenses.
