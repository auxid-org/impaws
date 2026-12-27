# Impaws viewer

Opens glTF, FBX, OBJ, PLY and STL files with [Impaws](../README.md) and shows them in the browser. Everything runs on the computer of the user, and no file is sent anywhere. The desktop app is the same web app in a [LaVista](https://github.com/auxid-org/lavista) window.

**[Open it in your browser](https://auxid-org.github.io/impaws/)**. It starts with an example, a character by [Kenney](https://kenney.nl). CI puts the newest version there after every change of the main branch.

It draws with [IAVis](https://github.com/auxid-org/iavis), with WebGPU where the browser has it and with WebGL 2 where it does not.

## Using it

Drop a model on the page, or open it from the `File` menu. If it needs other files, such as textures, a `.bin` or an `.mtl`, open them together with it, or open their folder.

| Input | What it does |
| --- | --- |
| Drag | Turns the model |
| Shift + drag, or the right or middle button | Moves it |
| Wheel | Closer or further away |
| Double-click, or `Home` | Shows everything |
| `F` | Shows the selected node |
| Space | Plays or stops the animation |
| `Ctrl+O` or `Cmd+O` | Opens files |

The panel lists the nodes, which can be hidden and selected, the materials, and what the file and the importer say about it.

If the file has animations, the first one plays. Below the picture you can choose another one or the model at rest, go to any time, and change the speed. It moves nodes, skeletons and morph targets.

It draws neither transparency, points nor lines. Of a material it shows the base color with its texture. The panel says what is missing from a model. Names are shown in Latin letters only.

## Building the web app

With [Emscripten](https://emscripten.org) 7.0.1, CMake and Ninja:

```bash
./build-web.sh
python3 -m http.server --directory out/web
```

Then open `http://localhost:8000`. The folder `out/web` is all there is to it, and any web server can serve it. `?api=webgl2` at the end of the address shows what a browser without WebGPU gets, and `?example` opens the example at once.

## Building the desktop app

After the web app, with Clang as [for the library](../README.md#building-and-testing), and [what LaVista needs](https://github.com/auxid-org/lavista#readme):

```bash
cmake -S desktop -B out/desktop -G "Ninja Multi-Config"
cmake --build out/desktop --config Release
./out/desktop/bin/Release/impaws-viewer
```

## Testing

```bash
ctest --test-dir out/build/WEBGL2 -C Release --output-on-failure
```

This opens models in Chrome without a window, and needs Node 22 or newer. `node tests/viewer_tests.mjs out/web webgpu` does the same with WebGPU, which needs a GPU. What works without a page, such as posing skeletons, is also tested with the library.
