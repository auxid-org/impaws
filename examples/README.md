# Examples

Seven small programs that load a model with [Impaws](../README.md) and draw it, each with another graphics API. They all have the same structure, so you can read one next to the other.

| Example | What it shows | Runs on |
| --- | --- | --- |
| [`opengl`](opengl/main.cpp) | A model with OpenGL 3.3 | Windows, Linux, macOS |
| [`vulkan`](vulkan/main.cpp) | A model with Vulkan 1.3 | Windows, Linux, macOS |
| [`d3d11`](d3d11/main.cpp) | A model with Direct3D 11 | Windows |
| [`d3d12`](d3d12/main.cpp) | A model with Direct3D 12 | Windows |
| [`webgpu`](webgpu/main.cpp) | A model with WebGPU | Browsers |
| [`opengl-skeletal-animation`](opengl-skeletal-animation/main.cpp) | A character that moves, with OpenGL 3.3 | Windows, Linux, macOS |
| [`vulkan-skeletal-animation`](vulkan-skeletal-animation/main.cpp) | A character that moves, with Vulkan 1.3 | Windows, Linux, macOS |

## How they work

- [`common/example-model.cpp`](common/example-model.cpp) is the part about Impaws. It loads a file of any format, and puts its triangles, materials and textures into a few arrays that every API can draw. For the animations it also finds the matrix of each joint at a time.
- `main.cpp` of each example has a class `Renderer`. Its functions have the same names and order everywhere: `create_pipeline`, `create_mesh`, `create_textures`, `create_uniforms` and `render`.
- `device.hpp` has what an API needs before it can draw, such as the device, the swapchain and buffers. The skeletal animations use that of `opengl` and `vulkan`.
- `shaders/` has the shaders. They compute the same in every language.
- [`common/app.hpp`](common/app.hpp) opens the window and has the main loop.

The programs show one texture for each material, its base color, and light from one side. Transparency, metal and roughness, and morph targets are left out.

## Building them

You need Clang 21 or newer, CMake 3.28 or newer and Ninja. On Linux, GLFW also needs the headers of X11 and Wayland (`xorg-dev`, `libwayland-dev` and `libxkbcommon-dev` on Ubuntu). The Vulkan examples are only built where the build finds Vulkan and `glslc`, for example from the [Vulkan SDK](https://vulkan.lunarg.com).

```bash
cmake -S examples -B out/examples -G "Ninja Multi-Config" -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
cmake --build out/examples --config Release
out/examples/Release/vulkan-skeletal-animation/vulkan-skeletal-animation
```

On Windows, run it in a developer prompt of Visual Studio, and replace both compiler options with `-DCMAKE_TOOLCHAIN_FILE=libauxid/cmake/toolchains/x64-windows-clang.cmake`.

For the WebGPU example you need [Emscripten](https://emscripten.org) 7.0.1 instead of Clang:

```bash
emcmake cmake -S examples -B out/examples-web -G "Ninja Multi-Config" -DAUXID_WASM_THREADS=OFF
cmake --build out/examples-web --config Release
python3 -m http.server --directory out/examples-web/Release/webgpu
```

## Options

```text
<example> [model] [--clip name] [--at seconds]
```

Without a model they show the character. `--clip` is for the skeletal animations, which play the last clip of the file if you leave it out. The character has `Idle` and `Run`. `--at` stops the time there. Escape closes the window.

## Credits

The character is from [Animated Characters Protagonists](https://kenney.nl) by Kenney, under [CC0](models/LICENSE-Kenney.txt).
