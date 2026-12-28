// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

import createModule from './impaws.mjs';
import { EXPORT, IMPORT, LAYOUT, Memory, TABLES, asBytes, encode } from './memory.js';
import { BAKE_LAYOUT, FORMAT, PIXEL_FORMAT, PROCESS_STEPS, SEVERITY, STATUS, readSceneInfo } from './records.js';

export class ImpawsError extends Error {
  constructor(status, report) {
    super(report.find((entry) => entry.severity === 'error')?.message ?? status.replaceAll('-', ' '));
    this.name = 'ImpawsError';
    this.status = status;
    this.report = report;
  }
}

let memory;
const getMemory = () => {
  memory ??= createModule().then((module) => new Memory(module));
  // So that the next call tries again, for example after the network was gone.
  memory.catch(() => { memory = undefined; });
  return memory;
};

export async function version() {
  const packed = (await getMemory()).module._impaws_version() >>> 0;
  return `${packed >>> 22}.${(packed >>> 12) & 0x3ff}.${packed & 0xfff}`;
}

function takeReport(m, report) {
  const { ReportEntry: entry } = LAYOUT;
  const pointer = m.allocate(entry.size);
  const out = [];
  for (let i = 0; i < m.module._impaws_report_get_entry_count(report); ++i) {
    m.setU32(pointer, entry.size);
    m.module._impaws_report_get_entry(report, i, pointer);
    out.push({
      severity: SEVERITY[m.u32(pointer + entry.severity)],
      status: STATUS[m.u32(pointer + entry.status)],
      message: m.text(pointer + entry.message),
      sourceFile: m.text(pointer + entry.sourceFile),
      byteOffset: Number(m.view.getBigUint64(pointer + entry.byteOffset, true)),
      line: m.u32(pointer + entry.line),
    });
  }
  m.module._free(pointer);
  m.module._impaws_report_destroy(report);
  return out;
}

/** The pixels of all images. An image that cannot be decoded is null, and the report tells why. */
function decodeImages(m, count, wanted, limits, take, report) {
  const { DecodeOptions, DecodedImageView: view } = LAYOUT;
  const format = PIXEL_FORMAT.indexOf(wanted.format ?? 'rgba8');
  if (format < 0) throw new TypeError(`there is no pixel format ${wanted.format}`);
  const native = take(m.allocate(DecodeOptions.size));
  m.setU32(native, DecodeOptions.size);
  m.setU32(native + DecodeOptions.format, format);
  m.setU32(native + DecodeOptions.resizeWidth, wanted.width ?? 0);
  m.setU32(native + DecodeOptions.resizeHeight, wanted.height ?? 0);
  m.setU32(native + DecodeOptions.limits, limits);
  m.setU32(native + DecodeOptions.fileSystem, m.find ? m.fileSystem : 0);
  const pointer = take(m.allocate(view.size));
  const out = take(m.allocate(8));
  return Array.from({ length: count }, (_, index) => {
    m.setU32(out, 0);
    const status = m.module._impaws_scene_decode_image(m.scene, index, native, out, out + 4);
    const image = m.u32(out);
    try {
      report.push(...takeReport(m, m.u32(out + 4)));
      if (m.error) throw m.error;
      if (status !== 0) return null;
      m.setU32(pointer, view.size);
      m.module._impaws_decoded_image_get_view(image, pointer);
      const [width, height] = [m.u32(pointer + view.width), m.u32(pointer + view.height)];
      const data = m.typed([Uint8Array, Uint16Array, Float32Array][format], m.u32(pointer + view.pixels), width * height * 4);
      return { width, height, format: PIXEL_FORMAT[format], data };
    } finally {
      m.module._impaws_decoded_image_destroy(image);
    }
  });
}

/** Puts a scene with those steps done in the place of m.scene. */
function processScene(m, wanted, limits, take, report) {
  const { ProcessOptions } = LAYOUT;
  const layout = BAKE_LAYOUT.indexOf(wanted.bakeLayout ?? 'local-trs');
  if (layout < 0) throw new TypeError(`there is no layout ${wanted.bakeLayout}`);
  let steps = 0;
  for (const step of wanted.steps) {
    if (!Object.hasOwn(PROCESS_STEPS, step)) throw new TypeError(`there is no step ${step}`);
    steps |= PROCESS_STEPS[step];
  }
  const native = take(m.allocate(ProcessOptions.size));
  m.setU32(native, ProcessOptions.size);
  m.setU32(native + ProcessOptions.steps, steps);
  m.view.setFloat32(native + ProcessOptions.normalSmoothingAngle, wanted.normalSmoothingAngle ?? 0, true);
  m.view.setFloat32(native + ProcessOptions.weldEpsilon, wanted.weldEpsilon ?? 0, true);
  m.setU32(native + ProcessOptions.maxWeights, wanted.maxWeights ?? 0);
  m.view.setFloat32(native + ProcessOptions.bakeFrameRate, wanted.bakeFrameRate ?? 0, true);
  m.setU32(native + ProcessOptions.bakeLayout, layout);
  m.setU32(native + ProcessOptions.limits, limits);
  const out = take(m.allocate(8));
  const status = m.module._impaws_scene_process(m.scene, native, out, out + 4);
  report.push(...takeReport(m, m.u32(out + 4)));
  if (status !== 0) throw new ImpawsError(STATUS[status], report);
  m.module._impaws_scene_destroy(m.scene);
  m.scene = m.u32(out);
}

/** The scene as files, the main one first. */
function exportScene(m, wanted, take, report) {
  const { ExportOptions, ExportedFile: file } = LAYOUT;
  const format = FORMAT.indexOf(wanted.format);
  if (format < 1) throw new TypeError(`there is no format ${wanted.format}`);
  const native = take(m.allocate(ExportOptions.size));
  m.setU32(native, ExportOptions.size);
  m.setU32(native + ExportOptions.flags, (wanted.ascii ? EXPORT.ascii : 0) | (wanted.embedImages ? EXPORT.embedImages : 0));
  m.setU32(native + ExportOptions.fileSystem, m.find ? m.fileSystem : 0);
  const pointer = take(m.allocate(file.size));
  const out = take(m.allocate(8));
  const status = m.module._impaws_scene_export_memory(m.scene, format, native, out, out + 4);
  const result = m.u32(out);
  try {
    report.push(...takeReport(m, m.u32(out + 4)));
    if (m.error) throw m.error;
    if (status !== 0) throw new ImpawsError(STATUS[status], report);
    return Array.from({ length: m.module._impaws_export_result_get_file_count(result) }, (_, index) => {
      m.setU32(pointer, file.size);
      m.module._impaws_export_result_get_file(result, index, pointer);
      return { name: m.text(pointer + file.name), bytes: m.bytes(pointer + file.bytes) };
    });
  } finally {
    m.module._impaws_export_result_destroy(result);
  }
}

export async function parse(data, options = {}) {
  const m = await getMemory();
  // From here on nothing waits, so two imports never mix.
  const bytes = asBytes(data);
  const { ImportOptions, Limits, SceneCounts, SceneInfo } = LAYOUT;
  const used = [];
  const take = (pointer) => { used.push(pointer); return pointer; };
  try {
    const native = take(m.allocate(ImportOptions.size));
    m.setU32(native, ImportOptions.size);
    m.setU32(native + ImportOptions.flags, (options.externalFiles === false ? IMPORT.noExternalFiles : 0)
      | (options.rebaseLargeCoordinates ? IMPORT.rebaseLargeCoordinates : 0)
      | (options.noSubdivision ? IMPORT.noSubdivision : 0));
    m.setU32(native + ImportOptions.sceneIndex, options.sceneIndex ?? 0xffffffff);
    m.view.setFloat32(native + ImportOptions.curveTolerance, options.curveTolerance ?? 0, true);
    let limits = 0;
    if (options.limits) {
      limits = take(m.allocate(Limits.size));
      m.setU32(limits, Limits.size);
      for (const [name, value] of Object.entries(options.limits)) {
        if (!name.startsWith('max') || !(name in Limits)) throw new TypeError(`there is no limit ${name}`);
        name.endsWith('Bytes') ? m.setU64(limits + Limits[name], value) : m.setU32(limits + Limits[name], value);
      }
      m.setU32(native + ImportOptions.limits, limits);
    }
    const { files } = options;
    if (files) {
      m.find = typeof files === 'function' ? files : (path) => (Object.hasOwn(files, path) ? files[path] : null);
      m.setU32(native + ImportOptions.fileSystem, m.fileSystem);
    }
    const model = take(m.keep(bytes));
    const format = take(m.keep(encode(options.format ?? '')));
    const out = take(m.allocate(8));
    const status = m.module._impaws_scene_parse(model, BigInt(bytes.length), format, native, out, out + 4);
    m.scene = m.u32(out);
    const report = takeReport(m, m.u32(out + 4));
    if (m.error) throw m.error;
    if (status !== 0) throw new ImpawsError(STATUS[status], report);
    // The model is not needed any more, and the scene can need the room.
    m.module._free(used.splice(used.indexOf(model), 1)[0]);

    if (options.process) processScene(m, options.process, limits, take, report);

    const scene = { info: m.get('_impaws_scene_get_info', SceneInfo.size, readSceneInfo) };
    const counts = m.get('_impaws_scene_get_counts', SceneCounts.size, (_, p) =>
      Object.fromEntries(Object.entries(TABLES).map(([name, [, , place]]) => [name, m.u32(p + place)])));
    for (const [name, [getter, size, , read]] of Object.entries(TABLES))
      scene[name] = m.list(getter, size, counts[name], read);
    if (options.decodeImages)
      scene.pixels = decodeImages(m, counts.images, options.decodeImages, limits, take, report);
    if (options.export) scene.files = exportScene(m, options.export, take, report);
    scene.report = report;
    return scene;
  } finally {
    m.module._impaws_scene_destroy(m.scene);
    m.scene = 0;
    m.find = null;
    m.error = null;
    for (const pointer of used) m.module._free(pointer);
  }
}
