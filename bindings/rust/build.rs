// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

//! Finds the library in IMPAWS_DIR, where `cmake --install` has put it, or builds it with CMake, Ninja and Clang.

use std::env;
use std::path::{Path, PathBuf};
use std::process::Command;

fn run(command: &mut Command) {
    let status = command.status().unwrap_or_else(|error| panic!("{command:?} does not start: {error}"));
    assert!(status.success(), "{command:?} has failed");
}

fn build() -> PathBuf {
    let root = Path::new(&env::var("CARGO_MANIFEST_DIR").unwrap()).join("../..").canonicalize().unwrap();
    // A path that starts with \\?\ is too much for some of the tools.
    let root = PathBuf::from(root.to_str().unwrap().trim_start_matches(r"\\?\"));
    let system = env::var("CARGO_CFG_TARGET_OS").unwrap();
    let machine = env::var("CARGO_CFG_TARGET_ARCH").unwrap();
    let toolchain = match (system.as_str(), machine.as_str()) {
        ("linux", "x86_64") => "x64-linux-clang",
        ("linux", "aarch64") => "arm64-linux-native-clang",
        ("macos", "aarch64") => "arm64-darwin-clang",
        ("macos", "x86_64") => "x64-darwin-clang",
        ("windows", "x86_64") => "x64-windows-clang",
        _ => panic!("there is no build of impaws for {system} on {machine}. Set IMPAWS_DIR if you have one"),
    };
    let out = PathBuf::from(env::var("OUT_DIR").unwrap());
    let (binary, installed) = (out.join("build"), out.join("impaws"));
    let mut configure = Command::new("cmake");
    // Otherwise it would remember a compiler that does not work.
    configure.arg("--fresh").arg("-S").arg(&root).arg("-B").arg(&binary);
    configure.args(["-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release", "-Dimpaws_BUILD_TESTS=OFF"]);
    configure.arg("--toolchain").arg(root.join(format!("libauxid/cmake/toolchains/{toolchain}.cmake")));
    // CMake would take the first compiler it finds, and only Clang can build this. On macOS it has to be that of Homebrew.
    println!("cargo::rerun-if-env-changed=AUXID_LLVM_ROOT");
    let folder = match system.as_str() {
        "macos" => env::var("AUXID_LLVM_ROOT").unwrap_or("/opt/homebrew/opt/llvm".into()) + "/bin/",
        _ => String::new(),
    };
    for (name, variable, usual) in
        [("CMAKE_C_COMPILER", "IMPAWS_CC", "clang"), ("CMAKE_CXX_COMPILER", "IMPAWS_CXX", "clang++")]
    {
        println!("cargo::rerun-if-env-changed={variable}");
        configure.arg(format!("-D{name}={}", env::var(variable).unwrap_or(format!("{folder}{usual}"))));
    }
    run(&mut configure);
    run(Command::new("cmake").arg("--build").arg(&binary).args(["--target", "impaws_shared"]));
    run(Command::new("cmake")
        .arg("--install")
        .arg(&binary)
        .args(["--component", "impaws", "--prefix"])
        .arg(&installed));
    for part in ["src", "include", "vendor", "libauxid", "iamath", "CMakeLists.txt"] {
        println!("cargo::rerun-if-changed={}", root.join(part).display());
    }
    installed
}

fn main() {
    println!("cargo::rerun-if-env-changed=IMPAWS_DIR");
    println!("cargo::rerun-if-changed=build.rs");
    if env::var_os("DOCS_RS").is_some() {
        return;
    }
    let folder = env::var_os("IMPAWS_DIR").map_or_else(build, PathBuf::from);
    let library = ["lib", "lib64", "lib/x86_64-linux-gnu", "lib/aarch64-linux-gnu"]
        .iter()
        .map(|name| folder.join(name))
        .find(|path| ["libimpaws.so", "libimpaws.dylib", "impaws.lib"].iter().any(|name| path.join(name).exists()))
        .unwrap_or_else(|| panic!("the library of impaws is not in {}", folder.display()));
    println!("cargo::rustc-link-search=native={}", library.display());
    println!("cargo::rustc-link-lib=dylib=impaws");
    if env::var("CARGO_CFG_TARGET_OS").unwrap() == "windows" {
        // `cargo run` and `cargo test` find a DLL there if it is below the target folder.
        println!("cargo::rustc-link-search=native={}", folder.join("bin").display());
    } else {
        // For the tests and examples here. Other programs find it with the variable DEP_IMPAWS_LIBRARY in their build.rs.
        println!("cargo::rustc-link-arg=-Wl,-rpath,{}", library.display());
    }
    println!("cargo::metadata=library={}", library.display());
}
