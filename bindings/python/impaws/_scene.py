# Impaws: Modern Asset Importer Library
#
# Copyright (C) 2026 I-A-S (ias@iasoft.dev)
# Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
#
# This source code is licensed under the Apache License, Version 2.0.
# A copy of this license is included in the LICENSE file at the root of this project,
# and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.
"""Loads the library, imports models, and reads what the C API gives out."""

from __future__ import annotations

import ctypes
import os
import sys
import warnings
from collections.abc import Callable, Mapping
from dataclasses import dataclass
from functools import cached_property
from pathlib import Path
from typing import Any, Union

from . import _native, _records
from ._records import Severity, Status

Files = Union[Mapping[str, bytes], Callable[[str], "bytes | None"]]


def _open_library() -> ctypes.CDLL:
    chosen = os.environ.get("IMPAWS_LIBRARY")
    if chosen:
        path = Path(chosen)
    else:
        names = {"win32": "impaws.dll", "darwin": "libimpaws*.dylib"}
        found = sorted(Path(__file__).parent.glob(names.get(sys.platform, "libimpaws.so*")))
        if not found:
            raise ImportError("the library of impaws is not in its package. Set IMPAWS_LIBRARY to its path")
        path = found[0]
    library = ctypes.CDLL(str(path))
    _native.declare(library)
    packed = [int(part) for part in _native.VERSION.split(".")]
    if library.impaws_check_version(packed[0] << 22 | packed[1] << 12 | packed[2]) != Status.OK:
        raise ImportError(f"{path} is version {_version_of(library)}, and this package needs {_native.VERSION}")
    return library


def _version_of(library: ctypes.CDLL) -> str:
    packed = library.impaws_version()
    return f"{packed >> 22}.{packed >> 12 & 0x3FF}.{packed & 0xFFF}"


_library = _open_library()


def version() -> str:
    """The version of the library, such as "1.2.3"."""
    return _version_of(_library)


@dataclass(frozen=True)
class ReportEntry:
    """An error, a warning or a note of the importer."""

    severity: Severity
    status: Status
    message: str
    source_file: str
    byte_offset: int
    line: int


class ImpawsError(Exception):
    """A model that could not be imported. `status` tells what kind of error it is, and `report` has all messages."""

    def __init__(self, status: Status, report: list[ReportEntry]):
        errors = [entry.message for entry in report if entry.severity == Severity.ERROR]
        super().__init__(errors[0] if errors else status.name.lower().replace("_", " "))
        self.status = status
        self.report = report


@dataclass(frozen=True)
class Limits:
    """What a model may use at most. 0 is the default of the library."""

    max_input_bytes: int = 0
    max_arena_bytes: int = 0
    max_vertices: int = 0
    max_indices: int = 0
    max_node_depth: int = 0
    max_texture_dimension: int = 0
    max_external_files: int = 0


@dataclass(frozen=True)
class DecodedImage:
    """The pixels of an image. `pixels[y, x, channel]` starts at the top left, and has red, green, blue and alpha."""

    width: int
    height: int
    format: _records.PixelFormat
    pixels: memoryview


class _Handle:
    """Owns a scene of the library. Everything that shows its memory refers to this."""

    def __init__(self, pointer: int):
        self.pointer = pointer

    def __del__(self, destroy=_library.impaws_scene_destroy) -> None:
        destroy(self.pointer)


def _warn(entries: list[ReportEntry]) -> None:
    for entry in entries:
        if entry.severity == Severity.WARNING:
            warnings.warn(entry.message, stacklevel=3)


def _text(text: _native.ImpawsText) -> str:
    return ctypes.string_at(text.data, text.size).decode("utf-8", "replace") if text.size else ""


_FORMATS = {
    _records.ScalarType.F32: "f", _records.ScalarType.U8: "B", _records.ScalarType.U16: "H",
    _records.ScalarType.U32: "I", _records.ScalarType.I8: "b", _records.ScalarType.I16: "h",
    _records.ScalarType.I32: "i", _records.ScalarType.UNORM8: "B", _records.ScalarType.UNORM16: "H",
    _records.ScalarType.SNORM8: "b", _records.ScalarType.SNORM16: "h",
}


class Reader:
    """Turns the structs of the C API into the records of this package."""

    text = staticmethod(_text)

    def __init__(self, handle: _Handle):
        self.handle = handle

    def _view(self, address: int, format_: str, count: int, width: int) -> memoryview:
        if not address or not count or not width:
            return memoryview(b"").cast(format_)
        memory = (ctypes.c_ubyte * (count * width * ctypes.sizeof(_SIZES[format_]))).from_address(address)
        memory.owner = self.handle  # The view refers to `memory`, and so keeps the scene.
        shape = (count,) if width == 1 else (count, width)
        return memoryview(memory).toreadonly().cast("B").cast(format_, shape)

    def array(self, span: Any, format_: str, width: int) -> memoryview:
        return self._view(span.data, format_, span.count, width)

    def bytes(self, span: _native.ImpawsBytes) -> memoryview:
        return self._view(span.data, "B", span.size, 1)

    def indices(self, span: _native.ImpawsIndexSpan) -> memoryview:
        return self._view(span.data, "H" if span.index_size == 2 else "I", span.count, 1)

    def values(self, c: _native.ImpawsCustomAttribute) -> memoryview:
        return self._view(c.data, _FORMATS[_records.ScalarType(c.type)], c.vertex_count, c.components)

    def get(self, function: str, struct: Any, *place: int) -> Any:
        out = struct(struct_size=ctypes.sizeof(struct))
        status = getattr(_library, function)(self.handle.pointer, *place, ctypes.byref(out))
        if status != Status.OK:
            raise ImpawsError(Status(status), [])
        return out

    def list(self, function: str, struct: Any, count: int, read: Callable, *place: int) -> list:
        return [read(self, self.get(function, struct, *place, i), i) for i in range(count)]

    def metadata(self, entries: _native.ImpawsMetaRange) -> dict[str, _records.MetaValue]:
        out: dict[str, _records.MetaValue] = {}
        for i in range(entries.begin, entries.begin + entries.count):
            c = self.get("impaws_scene_get_metadata", _native.ImpawsMetadataEntry, i)
            kind = _records.MetaType(c.type)
            value: _records.MetaValue
            if kind == _records.MetaType.BOOL:
                value = bool(c.b)
            elif kind == _records.MetaType.I64:
                value = c.i
            elif kind == _records.MetaType.F64:
                value = c.f
            elif kind == _records.MetaType.STRING:
                value = _text(c.string)
            elif kind == _records.MetaType.VEC3:
                value = (c.v.x, c.v.y, c.v.z)
            else:
                value = bytes(self.bytes(c.bytes))
            out[_text(c.key)] = value
        return out


_SIZES = {"f": ctypes.c_float, "B": ctypes.c_uint8, "H": ctypes.c_uint16, "I": ctypes.c_uint32, "b": ctypes.c_int8,
          "h": ctypes.c_int16, "i": ctypes.c_int32}


class Scene:
    """An imported model. Its lists refer to each other by index, such as `scene.materials[mesh.material]`."""

    def __init__(self, handle: _Handle, report: list[ReportEntry]):
        self._reader = Reader(handle)
        self.report = report
        """Warnings and notes of the importer."""

    def _table(self, name: str) -> list:
        function, struct, read = _records.TABLES[name]
        counts = self._reader.get("impaws_scene_get_counts", _native.ImpawsSceneCounts)
        return self._reader.list(function, struct, getattr(counts, name), read)

    @cached_property
    def info(self) -> _records.SceneInfo:
        return _records._scene_info(self._reader, self._reader.get("impaws_scene_get_info", _native.ImpawsSceneInfo))

    @cached_property
    def nodes(self) -> list[_records.Node]:
        return self._table("nodes")

    @cached_property
    def meshes(self) -> list[_records.Mesh]:
        return self._table("meshes")

    @cached_property
    def materials(self) -> list[_records.Material]:
        return self._table("materials")

    @cached_property
    def textures(self) -> list[_records.Texture]:
        return self._table("textures")

    @cached_property
    def images(self) -> list[_records.Image]:
        return self._table("images")

    def decode_image(self, index: int, *, format: _records.PixelFormat = _records.PixelFormat.RGBA8, width: int = 0,
                     height: int = 0, files: Files | None = None, limits: Limits | None = None) -> DecodedImage:
        """Decodes one of `images`: PNG, JPEG, WebP, DDS or KTX2. Raises ImpawsError if that is not possible.

        width, height: the size to give it. 0 keeps its own.
        files: gives images that are files of their own, as for parse(). A scene from load() finds them in its folder.
        """
        options = _native.ImpawsDecodeOptions(struct_size=ctypes.sizeof(_native.ImpawsDecodeOptions), format=format,
                                              resize_width=width, resize_height=height)
        native_limits = _limits(limits)
        if native_limits is not None:
            options.limits = ctypes.addressof(native_limits)
        system = None
        if files is not None:
            system = _FileSystem(files)
            options.file_system = ctypes.addressof(system.native)
        image, report = ctypes.c_void_p(), ctypes.c_void_p()
        status = _library.impaws_scene_decode_image(self._reader.handle.pointer, index, ctypes.byref(options),
                                                    ctypes.byref(image), ctypes.byref(report))
        entries = _take_report(report)
        try:
            if system is not None and system.error is not None:
                raise system.error
            if status != Status.OK:
                raise ImpawsError(Status(status), entries)
            view = _native.ImpawsDecodedImageView(struct_size=ctypes.sizeof(_native.ImpawsDecodedImageView))
            _library.impaws_decoded_image_get_view(image, ctypes.byref(view))
            data = memoryview(ctypes.string_at(view.pixels.data, view.pixels.size))
            kind = _records.PixelFormat(view.format)
            return DecodedImage(view.width, view.height, kind,
                                data.cast("BHf"[kind], (view.height, view.width, 4)))
        finally:
            _library.impaws_decoded_image_destroy(image)

    def process(self, steps: _records.ProcessSteps, *, normal_smoothing_angle: float = 0.0, weld_epsilon: float = 0.0,
                max_weights: int = 0, bake_frame_rate: float = 0.0,
                bake_layout: _records.BakeLayout = _records.BakeLayout.LOCAL_TRS,
                limits: Limits | None = None) -> Scene:
        """Gives a new scene with those steps done, such as `ProcessSteps.GENERATE_NORMALS | ProcessSteps.WELD_VERTICES`.

        This one stays as it is. Raises ImpawsError if it is not possible. 0 is the default of the library:
        normal_smoothing_angle: edges that are sharper stay sharp. In radians, 60 degrees.
        weld_epsilon: how far the numbers of two vertices that become one can be apart. They have to be equal.
        max_weights: how many joints can move a vertex. 4.
        bake_frame_rate: how many frames a second of `baked_clips` has. 30.
        """
        options = _native.ImpawsProcessOptions(struct_size=ctypes.sizeof(_native.ImpawsProcessOptions), steps=steps,
                                               normal_smoothing_angle=normal_smoothing_angle, weld_epsilon=weld_epsilon,
                                               max_weights=max_weights, bake_frame_rate=bake_frame_rate,
                                               bake_layout=bake_layout)
        native_limits = _limits(limits)
        if native_limits is not None:
            options.limits = ctypes.addressof(native_limits)
        scene, report = ctypes.c_void_p(), ctypes.c_void_p()
        status = _library.impaws_scene_process(self._reader.handle.pointer, ctypes.byref(options), ctypes.byref(scene),
                                               ctypes.byref(report))
        return _take_scene(status, scene, _take_report(report))

    def _export_options(self, ascii: bool, embed_images: bool, system: _FileSystem | None) -> _native.ImpawsExportOptions:
        return _native.ImpawsExportOptions(
            struct_size=ctypes.sizeof(_native.ImpawsExportOptions),
            flags=(_native.EXPORT_ASCII if ascii else 0) | (_native.EXPORT_EMBED_IMAGES if embed_images else 0),
            file_system=ctypes.addressof(system.native) if system is not None else None)

    def export(self, format: _records.Format, *, ascii: bool = False, embed_images: bool = False,
               files: Files | None = None) -> dict[str, bytes]:
        """Gives the scene as files, by their names: GLTF, GLB, OBJ, STL or PLY. The first one is the main file.

        Raises ImpawsError if it is not possible. There is a warning for what the format cannot keep.
        ascii: STL and PLY as text.
        embed_images: glTF has the images in it that are files of their own.
        files: gives these images, as for parse(). A scene from load() finds them in its folder.
        """
        system = _FileSystem(files) if files is not None else None
        options = self._export_options(ascii, embed_images, system)
        result, report = ctypes.c_void_p(), ctypes.c_void_p()
        status = _library.impaws_scene_export_memory(self._reader.handle.pointer, format, ctypes.byref(options),
                                                     ctypes.byref(result), ctypes.byref(report))
        entries = _take_report(report)
        try:
            if system is not None and system.error is not None:
                raise system.error
            if status != Status.OK:
                raise ImpawsError(Status(status), entries)
            _warn(entries)
            out = {}
            for index in range(_library.impaws_export_result_get_file_count(result)):
                file = _native.ImpawsExportedFile(struct_size=ctypes.sizeof(_native.ImpawsExportedFile))
                _library.impaws_export_result_get_file(result, index, ctypes.byref(file))
                out[_text(file.name)] = ctypes.string_at(file.bytes.data, file.bytes.size)
            return out
        finally:
            _library.impaws_export_result_destroy(result)

    def save(self, path: str | os.PathLike[str], *, ascii: bool = False, embed_images: bool = False) -> None:
        """Writes the scene to a file, such as "model.glb". Its extension picks the format, as in export().

        Other files that belong to it are written next to it. Raises ImpawsError if it is not possible.
        """
        options = self._export_options(ascii, embed_images, None)
        report = ctypes.c_void_p()
        status = _library.impaws_scene_export_file(self._reader.handle.pointer, os.fspath(path).encode("utf-8"),
                                                   ctypes.byref(options), ctypes.byref(report))
        entries = _take_report(report)
        if status != Status.OK:
            raise ImpawsError(Status(status), entries)
        _warn(entries)

    @cached_property
    def skeletons(self) -> list[_records.Skeleton]:
        return self._table("skeletons")

    @cached_property
    def clips(self) -> list[_records.AnimationClip]:
        return self._table("clips")

    @cached_property
    def baked_clips(self) -> list[_records.BakedClip]:
        """Empty unless process() made them."""
        return self._table("baked_clips")

    @cached_property
    def cameras(self) -> list[_records.Camera]:
        return self._table("cameras")

    @cached_property
    def lights(self) -> list[_records.Light]:
        return self._table("lights")


_Open = ctypes.CFUNCTYPE(ctypes.c_int32, ctypes.c_void_p, ctypes.c_char_p, ctypes.POINTER(ctypes.c_void_p))
_Size = ctypes.CFUNCTYPE(ctypes.c_int32, ctypes.c_void_p, ctypes.c_void_p, ctypes.POINTER(ctypes.c_uint64))
_Read = ctypes.CFUNCTYPE(ctypes.c_int32, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint64, ctypes.c_void_p,
                         ctypes.c_uint64, ctypes.POINTER(ctypes.c_uint64))
_Close = ctypes.CFUNCTYPE(None, ctypes.c_void_p, ctypes.c_void_p)


class _FileSystem:
    """Gives the library the files that a model refers to."""

    def __init__(self, files: Files):
        self.find = files if callable(files) else files.get
        self.open_files: dict[int, bytes] = {}
        self.error: BaseException | None = None
        self.last = 0
        self.callbacks = (_Open(self.open), _Size(self.size), _Read(self.read), _Close(self.close))
        self.native = _native.ImpawsFileSystem(ctypes.sizeof(_native.ImpawsFileSystem), None,
                                               *(ctypes.cast(one, ctypes.c_void_p).value for one in self.callbacks))

    # Nothing may be raised through the library, so load() and parse() raise it afterwards.
    def open(self, _: Any, path: bytes, out: Any) -> int:
        try:
            data = self.find(path.decode("utf-8"))
            if data is None:
                return 1
            self.last += 1
            self.open_files[self.last] = bytes(data)
            out[0] = self.last
            return 0
        except BaseException as error:
            self.error = error
            return 1

    def size(self, _: Any, file: int, out: Any) -> int:
        out[0] = len(self.open_files[file])
        return 0

    def read(self, _: Any, file: int, offset: int, buffer: int, size: int, out: Any) -> int:
        part = self.open_files[file][offset:offset + size]
        ctypes.memmove(buffer, part, len(part))
        out[0] = len(part)
        return 0

    def close(self, _: Any, file: int) -> None:
        self.open_files.pop(file, None)


def _take_report(report: ctypes.c_void_p) -> list[ReportEntry]:
    entries = []
    for i in range(_library.impaws_report_get_entry_count(report)):
        c = _native.ImpawsReportEntry(struct_size=ctypes.sizeof(_native.ImpawsReportEntry))
        _library.impaws_report_get_entry(report, i, ctypes.byref(c))
        entries.append(ReportEntry(Severity(c.severity), Status(c.status), _text(c.message), _text(c.source_file),
                                   c.byte_offset, c.line))
    _library.impaws_report_destroy(report)
    return entries


def _limits(limits: Limits | None) -> _native.ImpawsLimits | None:
    if limits is None:
        return None
    return _native.ImpawsLimits(ctypes.sizeof(_native.ImpawsLimits), *vars(limits).values())


def _import(function: Any, source: tuple, files: Files | None, scene_index: int | None, curve_tolerance: float,
            limits: Limits | None, external_files: bool, rebase_large_coordinates: bool,
            subdivision: bool) -> Scene:
    options = _native.ImpawsImportOptions(struct_size=ctypes.sizeof(_native.ImpawsImportOptions))
    options.flags = ((0 if external_files else _native.IMPORT_NO_EXTERNAL_FILES)
                     | (_native.IMPORT_REBASE_LARGE_COORDINATES if rebase_large_coordinates else 0)
                     | (0 if subdivision else _native.IMPORT_NO_SUBDIVISION))
    options.scene_index = _native.INVALID_INDEX if scene_index is None else scene_index
    options.curve_tolerance = curve_tolerance
    native_limits = _limits(limits)
    if native_limits is not None:
        options.limits = ctypes.addressof(native_limits)
    system = None
    if files is not None:
        system = _FileSystem(files)
        options.file_system = ctypes.addressof(system.native)
    scene, report = ctypes.c_void_p(), ctypes.c_void_p()
    status = function(*source, ctypes.byref(options), ctypes.byref(scene), ctypes.byref(report))
    entries = _take_report(report)
    if system is not None and system.error is not None:
        if scene.value:
            _Handle(scene.value)
        raise system.error
    return _take_scene(status, scene, entries)


def _take_scene(status: int, scene: ctypes.c_void_p, entries: list[ReportEntry]) -> Scene:
    handle = _Handle(scene.value) if scene.value else None
    if status != Status.OK or handle is None:
        raise ImpawsError(Status(status), entries)
    return Scene(handle, entries)


def load(path: str | os.PathLike[str], *, files: Files | None = None, scene_index: int | None = None,
         curve_tolerance: float = 0.0, limits: Limits | None = None, external_files: bool = True,
         rebase_large_coordinates: bool = False, subdivision: bool = True) -> Scene:
    """Imports a file, and those in its folder that it refers to. Raises ImpawsError if that is not possible.

    files: gives the other files instead: a dict from path to bytes, or a function that gets a path and returns bytes or
        None. Paths are relative to the model.
    scene_index: which scene of a glTF file. None is its default.
    curve_tolerance: how far animations may be off when their curves are converted. 0 is the default, 1e-4.
    external_files: False reads nothing but the file itself.
    rebase_large_coordinates: moves a scene that is far away to the middle, and says how far in `scene.info.origin`.
    subdivision: False imports the meshes that a file has, also if it says that they are drawn smoother than that.
    """
    return _import(_library.impaws_scene_load, (os.fspath(path).encode("utf-8"),), files, scene_index, curve_tolerance,
                   limits, external_files, rebase_large_coordinates, subdivision)


def parse(data: bytes, format: str = "", *, files: Files | None = None, scene_index: int | None = None,
          curve_tolerance: float = 0.0, limits: Limits | None = None, external_files: bool = True,
          rebase_large_coordinates: bool = False, subdivision: bool = True) -> Scene:
    """Imports a model from memory. `format` is a file extension such as "glb"; without it, the bytes tell. Other files
    come only from `files`. The rest is as for load().
    """
    data = bytes(data)
    pointer = ctypes.cast(ctypes.c_char_p(data), ctypes.c_void_p)
    return _import(_library.impaws_scene_parse, (pointer, len(data), format.encode("utf-8")), files, scene_index,
                   curve_tolerance, limits, external_files, rebase_large_coordinates, subdivision)
