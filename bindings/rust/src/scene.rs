// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

use std::ffi::{CStr, CString, c_char, c_void};
use std::fmt;
use std::path::Path;
use std::ptr;

use crate::ffi;
use crate::records::{BakeLayout, Format, MetaType, PixelFormat, ProcessSteps, ScalarType, Severity, Status};

/// The structs that start with `struct_size`.
///
/// # Safety
/// The first field has to be `struct_size: u32`, and zeros have to be valid in all others.
pub(crate) unsafe trait Sized32: Copy {
    fn new() -> Self {
        // SAFETY: the trait promises that zeros are valid, and that a u32 comes first.
        unsafe {
            let mut value: Self = std::mem::zeroed();
            ptr::from_mut(&mut value).cast::<u32>().write(size_of::<Self>() as u32);
            value
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Reading what the C API gives out
// ---------------------------------------------------------------------------------------------------------------------

/// # Safety
/// `data` has to lead to `count` values that stay as they are during `'a`, or be null.
pub(crate) unsafe fn slice<'a, T>(data: *const T, count: u32) -> &'a [T] {
    if data.is_null() || count == 0 {
        return &[];
    }
    debug_assert!(data.is_aligned());
    // SAFETY: see above.
    unsafe { std::slice::from_raw_parts(data, count as usize) }
}

/// # Safety
/// As for [`slice`].
pub(crate) unsafe fn bytes<'a>(bytes: ffi::ImpawsBytes) -> &'a [u8] {
    if bytes.data.is_null() || bytes.size == 0 {
        return &[];
    }
    // SAFETY: see above.
    unsafe { std::slice::from_raw_parts(bytes.data, bytes.size as usize) }
}

/// # Safety
/// As for [`slice`].
pub(crate) unsafe fn text<'a>(text: ffi::ImpawsText) -> &'a str {
    // SAFETY: see above. The library promises UTF-8, but that is cheap to make sure of.
    std::str::from_utf8(unsafe { slice(text.data.cast(), text.size) }).unwrap_or("")
}

/// # Safety
/// As for [`slice`].
pub(crate) unsafe fn indices<'a>(span: ffi::ImpawsIndexSpan) -> Indices<'a> {
    // SAFETY: see above.
    unsafe {
        match span.index_size {
            2 => Indices::U16(slice(span.data.cast(), span.count)),
            4 => Indices::U32(slice(span.data.cast(), span.count)),
            _ => Indices::U32(&[]),
        }
    }
}

/// # Safety
/// As for [`slice`].
pub(crate) unsafe fn values<'a>(c: ffi::ImpawsCustomAttribute) -> AttributeValues<'a> {
    let count = c.vertex_count.saturating_mul(c.components);
    // SAFETY: see above.
    unsafe {
        match ScalarType(c.r#type) {
            ScalarType::F32 => AttributeValues::F32(slice(c.data.cast(), count)),
            ScalarType::U8 | ScalarType::UNORM8 => AttributeValues::U8(slice(c.data.cast(), count)),
            ScalarType::U16 | ScalarType::UNORM16 => AttributeValues::U16(slice(c.data.cast(), count)),
            ScalarType::U32 => AttributeValues::U32(slice(c.data.cast(), count)),
            ScalarType::I8 | ScalarType::SNORM8 => AttributeValues::I8(slice(c.data.cast(), count)),
            ScalarType::I16 | ScalarType::SNORM16 => AttributeValues::I16(slice(c.data.cast(), count)),
            ScalarType::I32 => AttributeValues::I32(slice(c.data.cast(), count)),
            _ => AttributeValues::U8(&[]),
        }
    }
}

pub(crate) fn index_of(index: u32) -> Option<u32> {
    (index != ffi::IMPAWS_INVALID_INDEX).then_some(index)
}

/// The index buffer of a mesh. Points have none.
#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Indices<'a> {
    /// For meshes with few vertices.
    U16(&'a [u16]),
    /// For all others.
    U32(&'a [u32]),
}

impl<'a> Indices<'a> {
    /// How many there are.
    pub fn len(&self) -> usize {
        match self {
            Self::U16(all) => all.len(),
            Self::U32(all) => all.len(),
        }
    }

    /// Whether there are none.
    pub fn is_empty(&self) -> bool {
        self.len() == 0
    }

    /// All of them, whatever their size.
    pub fn iter(self) -> impl Iterator<Item = u32> + 'a {
        let (short, long): (&[u16], &[u32]) = match self {
            Self::U16(all) => (all, &[]),
            Self::U32(all) => (&[], all),
        };
        short.iter().map(|&index| u32::from(index)).chain(long.iter().copied())
    }
}

/// The values of a custom attribute: `components` for each vertex.
#[derive(Clone, Copy, Debug, PartialEq)]
#[allow(missing_docs)]
pub enum AttributeValues<'a> {
    F32(&'a [f32]),
    U8(&'a [u8]),
    U16(&'a [u16]),
    U32(&'a [u32]),
    I8(&'a [i8]),
    I16(&'a [i16]),
    I32(&'a [i32]),
}

/// A value of the metadata of a record.
#[derive(Clone, Copy, Debug, PartialEq)]
#[allow(missing_docs)]
pub enum MetaValue<'a> {
    Bool(bool),
    I64(i64),
    F64(f64),
    String(&'a str),
    Vec3([f32; 3]),
    Bytes(&'a [u8]),
}

// ---------------------------------------------------------------------------------------------------------------------
// Errors and options
// ---------------------------------------------------------------------------------------------------------------------

/// An error, a warning or a note of the importer.
#[derive(Clone, Debug, PartialEq)]
pub struct ReportEntry {
    /// How bad it is.
    pub severity: Severity,
    /// What kind of error it is.
    pub status: Status,
    /// What happened.
    pub message: String,
    /// The file that it is about, if that is known.
    pub source_file: String,
    /// Where in the file, or 0.
    pub byte_offset: u64,
    /// The line of a text file, or 0.
    pub line: u32,
}

/// A model that could not be imported.
#[derive(Clone, Debug, PartialEq)]
pub struct Error {
    /// What kind of error it is.
    pub status: Status,
    /// All messages of the importer.
    pub report: Vec<ReportEntry>,
}

impl fmt::Display for Error {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self.report.iter().find(|entry| entry.severity == Severity::ERROR) {
            Some(entry) => f.write_str(&entry.message),
            None => f.write_str(&self.status.name().replace('_', " ")),
        }
    }
}

impl std::error::Error for Error {}

/// What a model may use at most. 0 is the default of the library.
#[derive(Clone, Copy, Debug, Default, PartialEq)]
#[allow(missing_docs)]
pub struct Limits {
    pub max_input_bytes: u64,
    pub max_arena_bytes: u64,
    pub max_vertices: u32,
    pub max_indices: u32,
    pub max_node_depth: u32,
    pub max_texture_dimension: u32,
    pub max_external_files: u32,
}

impl Limits {
    fn native(&self) -> ffi::ImpawsLimits {
        let mut limits = ffi::ImpawsLimits::new();
        limits.max_input_bytes = self.max_input_bytes;
        limits.max_arena_bytes = self.max_arena_bytes;
        limits.max_vertices = self.max_vertices;
        limits.max_indices = self.max_indices;
        limits.max_node_depth = self.max_node_depth;
        limits.max_texture_dimension = self.max_texture_dimension;
        limits.max_external_files = self.max_external_files;
        limits
    }
}

/// Gets a path relative to the model, and returns the file, or `None` if there is none.
pub type FindFile<'a> = &'a dyn Fn(&str) -> Option<Vec<u8>>;

/// How to import a model. [`Default`] is right for most.
#[derive(Clone, Copy, Default)]
pub struct ImportOptions<'a> {
    /// Gives the files that the model refers to. Without it, [`Scene::load`] reads them from the folder of the model.
    pub files: Option<FindFile<'a>>,
    /// Reads nothing but the model itself.
    pub no_external_files: bool,
    /// Moves a scene that is far away to the middle, and says how far in [`crate::SceneInfo::origin`].
    pub rebase_large_coordinates: bool,
    /// Imports the meshes that a file has, also if it says that they are drawn smoother than that.
    pub no_subdivision: bool,
    /// Which scene of a glTF file. `None` is its default.
    pub scene_index: Option<u32>,
    /// How far animations may be off when their curves are converted. 0 is the default, 1e-4.
    pub curve_tolerance: f32,
    /// What the model may use at most.
    pub limits: Limits,
}

/// How to process a scene. [`Default`] does nothing, and 0 is the default of the library for each option.
#[derive(Clone, Copy)]
pub struct ProcessOptions {
    /// What to do, such as `ProcessSteps::GENERATE_NORMALS | ProcessSteps::WELD_VERTICES`.
    pub steps: ProcessSteps,
    /// Edges that are sharper stay sharp. In radians, 60 degrees by default.
    pub normal_smoothing_angle: f32,
    /// How far the numbers of two vertices that become one can be apart. By default they have to be equal.
    pub weld_epsilon: f32,
    /// How many joints can move a vertex. 4 by default.
    pub max_weights: u32,
    /// How many frames a second of a baked clip has. 30 by default.
    pub bake_frame_rate: f32,
    /// What the numbers of a baked clip are.
    pub bake_layout: BakeLayout,
    /// What the new scene may use at most.
    pub limits: Limits,
}

impl Default for ProcessOptions {
    fn default() -> Self {
        Self {
            steps: ProcessSteps::default(),
            normal_smoothing_angle: 0.0,
            weld_epsilon: 0.0,
            max_weights: 0,
            bake_frame_rate: 0.0,
            bake_layout: BakeLayout::LOCAL_TRS,
            limits: Limits::default(),
        }
    }
}

/// How to decode an image. [`Default`] gives it 8 bits per channel and its own size.
#[derive(Clone, Copy)]
pub struct DecodeOptions<'a> {
    /// Gives images that are files of their own. Without it, scenes from [`Scene::load`] find them in their folder.
    pub files: Option<FindFile<'a>>,
    /// What the numbers are.
    pub format: PixelFormat,
    /// The width to give it. 0 keeps its own.
    pub width: u32,
    /// The height to give it. 0 keeps its own.
    pub height: u32,
    /// What the image may use at most.
    pub limits: Limits,
}

impl Default for DecodeOptions<'_> {
    fn default() -> Self {
        Self { files: None, format: PixelFormat::RGBA8, width: 0, height: 0, limits: Limits::default() }
    }
}

/// How to export a scene. [`Default`] writes binary files, and leaves images where they are.
#[derive(Clone, Copy, Default)]
pub struct ExportOptions<'a> {
    /// STL and PLY as text.
    pub ascii: bool,
    /// glTF has the images in it that are files of their own.
    pub embed_images: bool,
    /// Gives these images. Without it, scenes from [`Scene::load`] find them in their folder.
    pub files: Option<FindFile<'a>>,
}

/// A file that an export has made.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct ExportedFile {
    /// Its name, relative to the main file.
    pub name: String,
    /// What is in it.
    pub bytes: Vec<u8>,
}

/// The files of an export.
#[derive(Clone, Debug, PartialEq)]
pub struct Exported {
    /// The main file is the first one.
    pub files: Vec<ExportedFile>,
    /// Has a warning for what the format cannot keep.
    pub report: Vec<ReportEntry>,
}

/// The pixels of an image, row by row from the top left, each with red, green, blue and alpha.
#[derive(Clone, Debug, PartialEq)]
pub struct DecodedImage {
    /// How many pixels a row has.
    pub width: u32,
    /// How many rows there are.
    pub height: u32,
    /// What the numbers are.
    pub format: PixelFormat,
    /// The numbers as bytes, in the order of this computer.
    pub pixels: Vec<u8>,
}

// The library calls these. A panic in them ends the program, because it cannot go through the library.

unsafe extern "C" fn open_file(user: *mut c_void, path: *const c_char, out: *mut *mut c_void) -> i32 {
    // SAFETY: `user` is the function in `import()`, and the library gives a text and a place for the result.
    unsafe {
        let find = *user.cast::<FindFile<'_>>();
        let Some(data) = CStr::from_ptr(path).to_str().ok().and_then(find) else {
            return 1;
        };
        out.write(Box::into_raw(Box::new(data)).cast());
    }
    0
}

unsafe extern "C" fn size_of_file(_: *mut c_void, file: *mut c_void, out: *mut u64) -> i32 {
    // SAFETY: `file` comes from open_file().
    unsafe { out.write((*file.cast::<Vec<u8>>()).len() as u64) };
    0
}

unsafe extern "C" fn read_file(
    _: *mut c_void,
    file: *mut c_void,
    offset: u64,
    buffer: *mut c_void,
    size: u64,
    out: *mut u64,
) -> i32 {
    // SAFETY: `file` comes from open_file(), and `buffer` has room for `size` bytes.
    unsafe {
        let data = &*file.cast::<Vec<u8>>();
        let from = usize::try_from(offset).unwrap_or(usize::MAX).min(data.len());
        let count = usize::try_from(size).unwrap_or(usize::MAX).min(data.len() - from);
        ptr::copy_nonoverlapping(data.as_ptr().add(from), buffer.cast(), count);
        out.write(count as u64);
    }
    0
}

unsafe extern "C" fn close_file(_: *mut c_void, file: *mut c_void) {
    // SAFETY: `file` comes from open_file(), and the library closes it once.
    drop(unsafe { Box::from_raw(file.cast::<Vec<u8>>()) });
}

fn file_system() -> ffi::ImpawsFileSystem {
    let mut system = ffi::ImpawsFileSystem::new();
    system.open = Some(open_file);
    system.size = Some(size_of_file);
    system.read = Some(read_file);
    system.close = Some(close_file);
    system
}

// ---------------------------------------------------------------------------------------------------------------------
// The scene
// ---------------------------------------------------------------------------------------------------------------------

/// An imported model.
pub struct Scene {
    pointer: ptr::NonNull<ffi::ImpawsScene>,
    counts: ffi::ImpawsSceneCounts,
    report: Vec<ReportEntry>,
}

// SAFETY: nothing changes a scene, and the library lets many threads read one.
unsafe impl Send for Scene {}
// SAFETY: see above.
unsafe impl Sync for Scene {}

impl Drop for Scene {
    fn drop(&mut self) {
        // SAFETY: this owns the scene, and everything that was read from it borrows this.
        unsafe { ffi::impaws_scene_destroy(self.pointer.as_ptr()) }
    }
}

impl fmt::Debug for Scene {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.debug_struct("Scene")
            .field("nodes", &self.node_count())
            .field("meshes", &self.mesh_count())
            .finish_non_exhaustive()
    }
}

impl Scene {
    /// Imports a file, and those in its folder that it refers to.
    pub fn load(path: impl AsRef<Path>, options: &ImportOptions<'_>) -> Result<Self, Error> {
        let path = path.as_ref().to_str().and_then(|path| CString::new(path).ok());
        let Some(path) = path else {
            return Err(Error { status: Status::INVALID_ARGUMENT, report: Vec::new() });
        };
        import(options, |options, scene, report| {
            // SAFETY: everything lives during the call.
            unsafe { ffi::impaws_scene_load(path.as_ptr(), options, scene, report) }
        })
    }

    /// Imports a model from memory. `format` is a file extension such as `"glb"`; if it is empty, the bytes tell.
    pub fn parse(data: &[u8], format: &str, options: &ImportOptions<'_>) -> Result<Self, Error> {
        let Ok(format) = CString::new(format) else {
            return Err(Error { status: Status::INVALID_ARGUMENT, report: Vec::new() });
        };
        import(options, |options, scene, report| {
            // SAFETY: everything lives during the call.
            unsafe {
                ffi::impaws_scene_parse(
                    data.as_ptr().cast(),
                    data.len() as u64,
                    format.as_ptr(),
                    options,
                    scene,
                    report,
                )
            }
        })
    }

    /// Warnings and notes of the importer.
    pub fn report(&self) -> &[ReportEntry] {
        &self.report
    }

    /// Decodes one of the images: PNG, JPEG, WebP, DDS or KTX2.
    pub fn decode_image(&self, index: u32, options: &DecodeOptions<'_>) -> Result<DecodedImage, Error> {
        let limits = options.limits.native();
        let mut find = options.files;
        let mut system = file_system();
        let mut native = ffi::ImpawsDecodeOptions::new();
        native.format = options.format.0;
        native.resize_width = options.width;
        native.resize_height = options.height;
        native.limits = &limits;
        if let Some(find) = &mut find {
            system.user_data = ptr::from_mut(find).cast();
            native.file_system = &system;
        }
        let mut image = ptr::null_mut();
        let mut report = ptr::null_mut();
        // SAFETY: the scene is valid, and everything else lives during the call.
        let status =
            unsafe { ffi::impaws_scene_decode_image(self.pointer.as_ptr(), index, &native, &mut image, &mut report) };
        let report = take_report(report);
        if status != Status::OK.0 {
            return Err(Error { status: Status(status), report });
        }
        let mut view = ffi::ImpawsDecodedImageView::new();
        // SAFETY: the image is valid until it is destroyed, once, after its pixels are copied.
        unsafe {
            let status = ffi::impaws_decoded_image_get_view(image, &mut view);
            assert_eq!(status, Status::OK.0, "an image always has its pixels");
            let pixels = bytes(view.pixels).to_vec();
            ffi::impaws_decoded_image_destroy(image);
            Ok(DecodedImage { width: view.width, height: view.height, format: PixelFormat(view.format), pixels })
        }
    }

    /// Gives a new scene with the steps of `options` done. This one stays as it is.
    pub fn process(&self, options: &ProcessOptions) -> Result<Self, Error> {
        let limits = options.limits.native();
        let mut native = ffi::ImpawsProcessOptions::new();
        native.steps = options.steps.0;
        native.normal_smoothing_angle = options.normal_smoothing_angle;
        native.weld_epsilon = options.weld_epsilon;
        native.max_weights = options.max_weights;
        native.bake_frame_rate = options.bake_frame_rate;
        native.bake_layout = options.bake_layout.0;
        native.limits = &limits;
        let mut scene = ptr::null_mut();
        let mut report = ptr::null_mut();
        // SAFETY: the scene is valid, and everything else lives during the call.
        let status = unsafe { ffi::impaws_scene_process(self.pointer.as_ptr(), &native, &mut scene, &mut report) };
        take_scene(status, scene, report)
    }

    /// Gives the scene as files: glTF, GLB, OBJ, STL or PLY.
    pub fn export(&self, format: Format, options: &ExportOptions<'_>) -> Result<Exported, Error> {
        let mut result = ptr::null_mut();
        let (status, report) = with_export_options(options, |native, report| {
            // SAFETY: the scene is valid, and everything else lives during the call.
            unsafe { ffi::impaws_scene_export_memory(self.pointer.as_ptr(), format.0, native, &mut result, report) }
        });
        if status != Status::OK.0 {
            return Err(Error { status: Status(status), report });
        }
        // SAFETY: the result is valid until it is destroyed, once, after its files are copied.
        unsafe {
            let files = (0..ffi::impaws_export_result_get_file_count(result))
                .map(|i| {
                    let mut file = ffi::ImpawsExportedFile::new();
                    let status = ffi::impaws_export_result_get_file(result, i, &mut file);
                    assert_eq!(status, Status::OK.0, "the index is in the result");
                    ExportedFile { name: text(file.name).to_owned(), bytes: bytes(file.bytes).to_vec() }
                })
                .collect();
            ffi::impaws_export_result_destroy(result);
            Ok(Exported { files, report })
        }
    }

    /// Writes the scene to a file, and others that belong to it next to it. Its extension picks the format.
    /// What it gives has a warning for what the format cannot keep.
    pub fn save(&self, path: impl AsRef<Path>, options: &ExportOptions<'_>) -> Result<Vec<ReportEntry>, Error> {
        let Some(path) = path.as_ref().to_str().and_then(|path| CString::new(path).ok()) else {
            return Err(Error { status: Status::INVALID_ARGUMENT, report: Vec::new() });
        };
        let (status, report) = with_export_options(options, |native, report| {
            // SAFETY: the scene is valid, and everything else lives during the call.
            unsafe { ffi::impaws_scene_export_file(self.pointer.as_ptr(), path.as_ptr(), native, report) }
        });
        if status != Status::OK.0 {
            return Err(Error { status: Status(status), report });
        }
        Ok(report)
    }

    pub(crate) fn counts(&self) -> &ffi::ImpawsSceneCounts {
        &self.counts
    }

    pub(crate) fn get_info(&self) -> ffi::ImpawsSceneInfo {
        let mut out = ffi::ImpawsSceneInfo::new();
        // SAFETY: the scene is valid, and `out` has its size.
        let status = unsafe { ffi::impaws_scene_get_info(self.pointer.as_ptr(), &mut out) };
        assert_eq!(status, Status::OK.0, "a scene always has its information");
        out
    }

    /// `index` has to be in the scene.
    pub(crate) fn get<T: Sized32>(
        &self,
        function: unsafe extern "C" fn(*const ffi::ImpawsScene, u32, *mut T) -> i32,
        index: u32,
    ) -> T {
        let mut out = T::new();
        // SAFETY: the scene is valid, and `out` has its size.
        let status = unsafe { function(self.pointer.as_ptr(), index, &mut out) };
        assert_eq!(status, Status::OK.0, "the index is in the scene");
        out
    }

    /// `outer` and `index` have to be in the scene.
    pub(crate) fn get_inner<T: Sized32>(
        &self,
        function: unsafe extern "C" fn(*const ffi::ImpawsScene, u32, u32, *mut T) -> i32,
        outer: u32,
        index: u32,
    ) -> T {
        let mut out = T::new();
        // SAFETY: the scene is valid, and `out` has its size.
        let status = unsafe { function(self.pointer.as_ptr(), outer, index, &mut out) };
        assert_eq!(status, Status::OK.0, "the index is in the scene");
        out
    }

    pub(crate) fn metadata(&self, range: ffi::ImpawsMetaRange) -> Vec<(&str, MetaValue<'_>)> {
        (0..range.count)
            .map(|i| {
                let c = self.get(ffi::impaws_scene_get_metadata, range.begin + i);
                // SAFETY: what the struct points to belongs to this scene.
                unsafe {
                    let value = match MetaType(c.r#type) {
                        MetaType::BOOL => MetaValue::Bool(c.b != 0),
                        MetaType::I64 => MetaValue::I64(c.i),
                        MetaType::F64 => MetaValue::F64(c.f),
                        MetaType::STRING => MetaValue::String(text(c.string)),
                        MetaType::VEC3 => MetaValue::Vec3([c.v.x, c.v.y, c.v.z]),
                        _ => MetaValue::Bytes(bytes(c.bytes)),
                    };
                    (text(c.key), value)
                }
            })
            .collect()
    }
}

fn import(
    options: &ImportOptions<'_>,
    call: impl FnOnce(*const ffi::ImpawsImportOptions, *mut *mut ffi::ImpawsScene, *mut *mut ffi::ImpawsReport) -> i32,
) -> Result<Scene, Error> {
    // SAFETY: no arguments, no pointers.
    let is_same = unsafe {
        ffi::impaws_check_version(
            ffi::IMPAWS_VERSION_MAJOR << 22 | ffi::IMPAWS_VERSION_MINOR << 12 | ffi::IMPAWS_VERSION_PATCH,
        )
    };
    if is_same != Status::OK.0 {
        return Err(Error { status: Status::UNSUPPORTED, report: Vec::new() });
    }
    let limits = options.limits.native();
    let mut find = options.files;
    let mut system = file_system();
    let mut native = ffi::ImpawsImportOptions::new();
    if options.no_external_files {
        native.flags |= ffi::IMPAWS_IMPORT_NO_EXTERNAL_FILES;
    }
    if options.rebase_large_coordinates {
        native.flags |= ffi::IMPAWS_IMPORT_REBASE_LARGE_COORDINATES;
    }
    if options.no_subdivision {
        native.flags |= ffi::IMPAWS_IMPORT_NO_SUBDIVISION;
    }
    native.scene_index = options.scene_index.unwrap_or(ffi::IMPAWS_INVALID_INDEX);
    native.curve_tolerance = options.curve_tolerance;
    native.limits = &limits;
    if let Some(find) = &mut find {
        system.user_data = ptr::from_mut(find).cast();
        native.file_system = &system;
    }
    let mut scene = ptr::null_mut();
    let mut report = ptr::null_mut();
    let status = call(&native, &mut scene, &mut report);
    take_scene(status, scene, report)
}

/// The three have to come from one call of the library.
fn with_export_options(
    options: &ExportOptions<'_>,
    call: impl FnOnce(*const ffi::ImpawsExportOptions, *mut *mut ffi::ImpawsReport) -> i32,
) -> (i32, Vec<ReportEntry>) {
    let mut find = options.files;
    let mut system = file_system();
    let mut native = ffi::ImpawsExportOptions::new();
    native.flags = if options.ascii { ffi::IMPAWS_EXPORT_ASCII } else { 0 }
        | if options.embed_images { ffi::IMPAWS_EXPORT_EMBED_IMAGES } else { 0 };
    if let Some(find) = &mut find {
        system.user_data = ptr::from_mut(find).cast();
        native.file_system = &system;
    }
    let mut report = ptr::null_mut();
    let status = call(&native, &mut report);
    (status, take_report(report))
}

fn take_scene(status: i32, scene: *mut ffi::ImpawsScene, report: *mut ffi::ImpawsReport) -> Result<Scene, Error> {
    let report = take_report(report);
    let Some(pointer) = ptr::NonNull::new(scene) else {
        return Err(Error { status: Status(status), report });
    };
    let mut scene = Scene { pointer, counts: ffi::ImpawsSceneCounts::new(), report };
    // SAFETY: the scene is valid, and the struct has its size.
    let status = unsafe { ffi::impaws_scene_get_counts(pointer.as_ptr(), &mut scene.counts) };
    assert_eq!(status, Status::OK.0, "a scene always has its counts");
    Ok(scene)
}

fn take_report(report: *mut ffi::ImpawsReport) -> Vec<ReportEntry> {
    // SAFETY: the report is valid or null, which these functions allow. The texts are copied before it goes.
    unsafe {
        let entries = (0..ffi::impaws_report_get_entry_count(report))
            .map(|i| {
                let mut c = ffi::ImpawsReportEntry::new();
                ffi::impaws_report_get_entry(report, i, &mut c);
                ReportEntry {
                    severity: Severity(c.severity),
                    status: Status(c.status),
                    message: text(c.message).to_owned(),
                    source_file: text(c.source_file).to_owned(),
                    byte_offset: c.byte_offset,
                    line: c.line,
                }
            })
            .collect();
        ffi::impaws_report_destroy(report);
        entries
    }
}

/// The version of the library, such as `"1.2.3"`.
pub fn version() -> String {
    // SAFETY: no arguments, no pointers.
    let packed = unsafe { ffi::impaws_version() };
    format!("{}.{}.{}", packed >> 22, packed >> 12 & 0x3FF, packed & 0xFFF)
}
