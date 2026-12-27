// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

//! Writes everything in some models as text, the same as the bindings of the other languages. tests/bindings.py
//! compares them.

use std::collections::BTreeMap;
use std::io::Read;

use impaws::{AttributeValues, Indices, MetaValue, ReportEntry};

#[rustfmt::skip]
mod records;

pub struct Out;

impl Out {
    fn line(&mut self, path: &str, text: &str) {
        println!("{path} {text}");
    }
}

pub trait Dump {
    fn dump(&self, path: &str, out: &mut Out);
}

fn crc32(bytes: impl Iterator<Item = u8>) -> u32 {
    !bytes.fold(!0, |crc, byte| {
        (0..8).fold(crc ^ u32::from(byte), |crc, _| crc >> 1 ^ if crc & 1 == 1 { 0xEDB8_8320 } else { 0 })
    })
}

fn number(value: f64) -> String {
    if value.is_nan() { "nan".into() } else { format!("{:016x}", value.to_bits()) }
}

macro_rules! dump_numbers {
    ($($type:ty),*) => {$(
        impl Dump for $type {
            fn dump(&self, path: &str, out: &mut Out) {
                #[allow(clippy::cast_lossless)]
                out.line(path, &number(*self as f64));
            }
        }
        impl Dump for &[$type] {
            fn dump(&self, path: &str, out: &mut Out) {
                let crc = crc32(self.iter().flat_map(|one| one.to_le_bytes()));
                let mut text = format!("{} {crc}", self.len());
                if stringify!($type) == "f32" {
                    let (mut total, mut size) = (0.0_f64, 0.0_f64);
                    #[allow(clippy::cast_lossless)]
                    for (i, one) in self.iter().map(|&one| one as f64).enumerate() {
                        total += one * (i % 7 + 1) as f64;
                        size += one.abs();
                    }
                    text = format!("{text} {} {}", number(total), number(size));
                }
                out.line(path, &text);
            }
        }
        impl<const N: usize> Dump for &[[$type; N]] {
            fn dump(&self, path: &str, out: &mut Out) {
                self.as_flattened().dump(path, out);
            }
        }
    )*};
}
dump_numbers!(f32, f64, u8, u16, u32, u64, i8, i16, i32, i64);

impl<T: Dump, const N: usize> Dump for [T; N] {
    fn dump(&self, path: &str, out: &mut Out) {
        for (i, one) in self.iter().enumerate() {
            one.dump(&format!("{path}[{i}]"), out);
        }
    }
}

impl<T: Dump> Dump for Vec<T> {
    fn dump(&self, path: &str, out: &mut Out) {
        for (i, one) in self.iter().enumerate() {
            one.dump(&format!("{path}[{i}]"), out);
        }
    }
}

impl<T: Dump> Dump for Option<T> {
    fn dump(&self, path: &str, out: &mut Out) {
        match self {
            Some(value) => value.dump(path, out),
            None => out.line(path, "none"),
        }
    }
}

impl Dump for bool {
    fn dump(&self, path: &str, out: &mut Out) {
        u8::from(*self).dump(path, out);
    }
}

impl Dump for &str {
    fn dump(&self, path: &str, out: &mut Out) {
        self.as_bytes().dump(path, out);
    }
}

impl Dump for Indices<'_> {
    fn dump(&self, path: &str, out: &mut Out) {
        match self {
            Self::U16(all) => all.dump(path, out),
            Self::U32(all) => all.dump(path, out),
        }
    }
}

impl Dump for AttributeValues<'_> {
    fn dump(&self, path: &str, out: &mut Out) {
        match self {
            Self::F32(all) => all.dump(path, out),
            Self::U8(all) => all.dump(path, out),
            Self::U16(all) => all.dump(path, out),
            Self::U32(all) => all.dump(path, out),
            Self::I8(all) => all.dump(path, out),
            Self::I16(all) => all.dump(path, out),
            Self::I32(all) => all.dump(path, out),
        }
    }
}

// The other languages have a map, so the last of two with the same name counts.
impl Dump for Vec<(&str, MetaValue<'_>)> {
    fn dump(&self, path: &str, out: &mut Out) {
        for (i, (key, value)) in self.iter().copied().collect::<BTreeMap<_, _>>().into_iter().enumerate() {
            key.dump(&format!("{path}[{i}].key"), out);
            let path = format!("{path}[{i}].value");
            match value {
                MetaValue::Bool(value) => value.dump(&path, out),
                MetaValue::I64(value) => value.dump(&path, out),
                MetaValue::F64(value) => value.dump(&path, out),
                MetaValue::String(value) => value.dump(&path, out),
                MetaValue::Vec3(value) => value.dump(&path, out),
                MetaValue::Bytes(value) => value.dump(&path, out),
            }
        }
    }
}

impl Dump for ReportEntry {
    fn dump(&self, path: &str, out: &mut Out) {
        self.severity.dump(&format!("{path}.severity"), out);
        self.status.dump(&format!("{path}.status"), out);
        self.message.as_str().dump(&format!("{path}.message"), out);
        self.source_file.as_str().dump(&format!("{path}.source_file"), out);
        self.byte_offset.dump(&format!("{path}.byte_offset"), out);
        self.line.dump(&format!("{path}.line"), out);
    }
}

fn main() {
    let mut names = String::new();
    std::io::stdin().read_to_string(&mut names).expect("a list of files");
    for name in names.lines() {
        println!("# {name}");
        let data = std::fs::read(name).expect("a file");
        match impaws::Scene::parse(&data, name.rsplit('.').next().unwrap_or(""), &Default::default()) {
            Ok(scene) => {
                records::dump_scene(&scene, &mut Out);
                scene.report().to_vec().dump("report", &mut Out);
            }
            Err(error) => {
                error.status.dump("status", &mut Out);
                error.report.dump("report", &mut Out);
            }
        }
    }
}
