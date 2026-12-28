# Impaws for Rust

Imports 3D models: glTF, FBX, OBJ, PLY and STL.

```rust
use impaws::{ImportOptions, Scene};

fn main() -> Result<(), impaws::Error> {
    let scene = Scene::load("model.glb", &ImportOptions::default())?;
    for node in scene.nodes() {
        for &index in node.meshes {
            let mesh = scene.mesh(index).unwrap();
            let material = scene.material(mesh.material).unwrap();
            println!("{} {} vertices {:?}", node.name, mesh.positions.len(), material.base_color_factor);
        }
    }
    Ok(())
}
```

Slices such as `mesh.positions` and texts are those of the library, without a copy. They borrow the scene, so the compiler makes sure that it lives long enough. A scene can be read by many threads.

`Scene::parse(&bytes, "glb", &options)` imports from memory, and `ImportOptions::files` gives the files that the model refers to. The whole C API is in `impaws::ffi`.

`scene.decode_image(0, &DecodeOptions::default())` gives the pixels of an image, from PNG, JPEG, WebP, DDS and KTX2. `scene.process(&ProcessOptions { steps: ProcessSteps::GENERATE_NORMALS, ..Default::default() })` gives a new scene that is easier to draw. `scene.save("model.glb", &ExportOptions::default())` writes it as glTF, GLB, OBJ, STL or PLY, and `scene.export(Format::GLB, &ExportOptions::default())` gives the files as bytes.

## Installing

```toml
[dependencies]
impaws = { git = "https://github.com/auxid-org/impaws.git" }
```

Its `build.rs` builds the library, so you need CMake 3.28, Ninja and Clang 21 or newer, as [for the library](../../README.md#building-and-testing). `IMPAWS_CC` and `IMPAWS_CXX` name the compilers if they are not `clang` and `clang++`. If you have [installed the library](../../README.md#quick-start), `IMPAWS_DIR` makes it use that one instead. On Windows, its `bin` folder then has to be in `PATH`.

The library is a shared one: `cargo run` and `cargo test` find it, and a program that you give away needs it next to it.
