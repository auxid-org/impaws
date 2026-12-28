// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

use std::cell::RefCell;

use impaws::{
    DecodeOptions, ExportOptions, Format, ImportOptions, Limits, PixelFormat, ProcessOptions, ProcessSteps, Scene,
    Severity, Status,
};

const TRIANGLE: &[u8] = b"mtllib a.mtl\no first\nusemtl red\nv 0 0 0\nv 2 0 0\nv 0 3 0\nf 1 2 3\n";

#[test]
fn loads_a_file() {
    let path = concat!(env!("CARGO_MANIFEST_DIR"), "/../../examples/models/character.glb");
    let scene = Scene::load(path, &ImportOptions::default()).unwrap();
    assert_eq!(scene.info().source_format, Format::GLB);
    assert!(scene.clip_count() > 0 && scene.skeleton_count() > 0);
    let mesh = scene.mesh(0).unwrap();
    assert_eq!(mesh.positions.len(), mesh.vertex_count as usize);
    assert!(mesh.indices.iter().all(|index| index < mesh.vertex_count));
    assert_eq!(scene.node(scene.info().root_nodes[0]).unwrap().parent, None);
    assert!(scene.mesh(scene.mesh_count() as u32).is_none());
}

#[test]
fn asks_for_files() {
    let asked = RefCell::new(Vec::new());
    let find = |path: &str| {
        asked.borrow_mut().push(path.to_owned());
        Some(b"newmtl red\nKd 1 0 0\n".to_vec())
    };
    let scene = Scene::parse(TRIANGLE, "obj", &ImportOptions { files: Some(&find), ..Default::default() }).unwrap();
    let mesh = scene.mesh(0).unwrap();
    assert_eq!(scene.material(mesh.material).unwrap().base_color_factor, [1.0, 0.0, 0.0, 1.0]);
    assert_eq!(*asked.borrow(), ["a.mtl"]);
    let nothing = |_: &str| None;
    let scene = Scene::parse(TRIANGLE, "obj", &ImportOptions { files: Some(&nothing), ..Default::default() }).unwrap();
    assert!(!scene.report().is_empty());
    let options = ImportOptions { files: Some(&find), no_external_files: true, ..Default::default() };
    Scene::parse(TRIANGLE, "obj", &options).unwrap();
    assert_eq!(asked.borrow().len(), 1);
}

#[test]
fn gives_errors() {
    let error = Scene::parse(b"v 0 0 zero\n", "obj", &ImportOptions::default()).unwrap_err();
    assert_eq!(error.status, Status::PARSE_ERROR);
    assert_eq!(error.report[0].severity, Severity::ERROR);
    assert_eq!(error.to_string(), error.report[0].message);
    let error = Scene::load("not-there.glb", &ImportOptions::default()).unwrap_err();
    assert_eq!(error.status, Status::IO_ERROR);
    let limits = Limits { max_vertices: 2, ..Default::default() };
    let error = Scene::parse(TRIANGLE, "obj", &ImportOptions { limits, ..Default::default() }).unwrap_err();
    assert_eq!(error.status, Status::LIMIT_EXCEEDED);
}

#[test]
fn many_threads_can_read() {
    let scene = Scene::parse(TRIANGLE, "obj", &ImportOptions::default()).unwrap();
    std::thread::scope(|scope| {
        for _ in 0..4 {
            scope.spawn(|| assert_eq!(scene.mesh(0).unwrap().positions.len(), 3));
        }
    });
}

// One image of 2 x 1 pixels in it, and one next to it.
const PICTURE: &str = r#"{"asset": {"version": "2.0"}, "images": [{"uri": "data:image/vnd-ms.dds;base64,RERTIHwAAAAAAAAAAQAAAAIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAAAABBAAAAAAAAACAAAAD/AAAAAP8AAAAA/wAAAAD/AAAAAAAAAAAAAAAAAAAAAAAAAAAKFB4oMjxGUA=="}, {"uri": "there.dds"}]}"#;

#[test]
fn decodes_images() {
    let scene = Scene::parse(PICTURE.as_bytes(), "gltf", &ImportOptions::default()).unwrap();
    let image = scene.decode_image(0, &DecodeOptions::default()).unwrap();
    assert_eq!((image.width, image.height, image.format), (2, 1, PixelFormat::RGBA8));
    assert_eq!(image.pixels, [10, 20, 30, 40, 50, 60, 70, 80]);
    let options = DecodeOptions { format: PixelFormat::RGBA32F, width: 4, height: 3, ..Default::default() };
    assert_eq!(scene.decode_image(0, &options).unwrap().pixels.len(), 4 * 3 * 16);

    let nothing = |_: &str| None;
    let error = scene.decode_image(1, &DecodeOptions { files: Some(&nothing), ..Default::default() }).unwrap_err();
    assert_eq!(error.status, Status::IO_ERROR);
    let text = |_: &str| Some(b"text".to_vec());
    let error = scene.decode_image(1, &DecodeOptions { files: Some(&text), ..Default::default() }).unwrap_err();
    assert_eq!(error.status, Status::UNSUPPORTED);
    assert_eq!(scene.decode_image(2, &DecodeOptions::default()).unwrap_err().status, Status::INVALID_ARGUMENT);
}

#[test]
fn processes() {
    let scene = Scene::parse(TRIANGLE, "obj", &ImportOptions::default()).unwrap();
    let steps = ProcessSteps::GENERATE_NORMALS | ProcessSteps::CONVERT_TO_LEFT_HANDED;
    let done = scene.process(&ProcessOptions { steps, ..Default::default() }).unwrap();
    assert!(scene.mesh(0).unwrap().normals.is_empty());
    drop(scene);
    let mesh = done.mesh(0).unwrap();
    assert_eq!((mesh.normals.len(), mesh.normals[0][2], mesh.positions[1][0]), (3, -1.0, 2.0));

    let error = done.process(&ProcessOptions { weld_epsilon: -1.0, ..Default::default() }).unwrap_err();
    assert_eq!(error.status, Status::INVALID_ARGUMENT);
    let limits = Limits { max_arena_bytes: 1, ..Default::default() };
    let error = done.process(&ProcessOptions { steps, limits, ..Default::default() }).unwrap_err();
    assert_eq!(error.status, Status::LIMIT_EXCEEDED);
}

#[test]
fn exports() {
    let find = |path: &str| (path == "a.mtl").then(|| b"newmtl red\nKd 1 0 0\n".to_vec());
    let options = ImportOptions { files: Some(&find), ..Default::default() };
    let scene = Scene::parse(TRIANGLE, "obj", &options).unwrap();
    for (format, extension, count) in [
        (Format::GLB, "glb", 1),
        (Format::GLTF, "gltf", 2),
        (Format::OBJ, "obj", 2),
        (Format::STL, "stl", 1),
        (Format::PLY, "ply", 1),
    ] {
        let files = scene.export(format, &ExportOptions::default()).unwrap().files;
        assert_eq!((files.len(), &files[0].name), (count, &format!("scene.{extension}")));
        let find = |path: &str| files.iter().find(|file| file.name == path).map(|file| file.bytes.clone());
        let options = ImportOptions { files: Some(&find), ..Default::default() };
        let again = Scene::parse(&files[0].bytes, extension, &options).unwrap();
        assert_eq!(again.mesh(0).unwrap().positions, scene.mesh(0).unwrap().positions);
    }
    let text = scene.export(Format::STL, &ExportOptions { ascii: true, ..Default::default() }).unwrap();
    assert!(text.files[0].bytes.starts_with(b"solid"));
    let error = scene.export(Format::FBX, &ExportOptions::default()).unwrap_err();
    assert_eq!(error.status, Status::UNSUPPORTED);

    let path = std::env::temp_dir().join(format!("impaws-rust-{}.ply", std::process::id()));
    assert!(scene.save(&path, &ExportOptions::default()).unwrap().is_empty());
    assert_eq!(Scene::load(&path, &ImportOptions::default()).unwrap().mesh(0).unwrap().vertex_count, 3);
    std::fs::remove_file(&path).unwrap();
    let error = scene.save("no extension", &ExportOptions::default()).unwrap_err();
    assert_eq!(error.status, Status::INVALID_ARGUMENT);
}
