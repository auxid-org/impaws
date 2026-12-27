// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

//! Imports 3D models: glTF, FBX, OBJ, PLY and STL.
//!
//! ```no_run
//! let scene = impaws::Scene::load("model.glb", &Default::default())?;
//! for mesh in scene.meshes() {
//!     println!("{}: {} vertices, {} indices", mesh.name, mesh.positions.len(), mesh.indices.len());
//! }
//! # Ok::<(), impaws::Error>(())
//! ```
//!
//! Slices and texts are those of the library, without a copy, and borrow the [`Scene`]. Its lists refer to each other by
//! index, such as `scene.material(mesh.material)`.

#![warn(missing_docs)]

// tools/bindings.py writes these two.
#[rustfmt::skip]
pub mod ffi;
#[rustfmt::skip]
mod records;
mod scene;

pub use records::*;
pub use scene::*;
