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

## Use of AI in Impaws

Impaws is built on top of [Auxid](https://github.com/auxid-org/libauxid), an effort by IASoft to build a platform for AI Agents which enables them to build safer and more stable codebases on their own. **Human engineers make the design and architectural decisions and direct the flow of agents that write the actual code**. As you can see from our [AI-Human Map](AI-Human-Map.md), **Impaws is written largely by agents led by IASoft engineers following this philosophy**. We're curiously watching how AI is shaping the industry while acknowledging that AI has already become a core part of SWE in 2027 and that we seem to be heading towards AI agents writing most of production code.

## Status

Early development, without a stable API. glTF 2.0 (.gltf and .glb), FBX, OBJ (with its MTL materials), PLY and STL can be imported. Draco and meshopt compression in glTF, and subdivision, NURBS and geometry caches in FBX, are not supported yet. Processing, exporting and decoding images are declared, but return `Unsupported` for now.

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

## Using it from another compiler

The C++ API needs Clang. The C API doesn't: it comes as a shared library with everything inside, which works from GCC, Microsoft's `cl` and any language that can call C.

```bash
cmake --install out/build/impaws-x64-linux --config Release --component impaws --prefix /where/you/want/it
```

Your project then finds it like any other CMake package, and includes `<impaws/impaws.h>`:

```cmake
find_package(impaws 0.1 REQUIRED)
target_link_libraries(MyProgram PRIVATE impaws::impaws)
```

[tests/consumer](tests/consumer) is such a project. CI builds it with GCC and with `cl`. The code behind the C API is the same checked code, but the compiler can't stop your side from using a scene after `impaws_scene_destroy()`.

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

## Who wrote what

[AI-Human-Map.md](AI-Human-Map.md) records how much of the code in each area of Impaws was written by AI and how much by IASoft engineers. Run `python3 tools/authorship_map.py` when you change the code. CI checks it.

## License

Impaws is licensed under the [Apache License, Version 2.0](LICENSE).

Unless you explicitly state otherwise, any contribution you submit for inclusion in Impaws is licensed as above, without any additional terms or conditions.

The libraries listed under [Dependencies](#dependencies) keep their own licenses.
