// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// Reads the structs of the C API from the memory of the library. Everything is copied, so that nothing of a scene stays
// in there, and nothing can change under the hands of the caller.

import { EXPORT, IMPORT, LAYOUT, TABLES } from './records.js';

const INVALID_INDEX = 0xffffffff;
const decoder = new TextDecoder();
const encoder = new TextEncoder();
const SCALARS = [Float32Array, Uint8Array, Uint16Array, Uint32Array, Int8Array, Int16Array, Int32Array, Uint8Array,
                 Uint16Array, Int8Array, Int16Array];

export class Memory {
  constructor(module) {
    this.module = module;
    this.scene = 0;
    this.files = new Map();
    this.lastFile = 0;
    this.find = null;
    this.error = null;
    const { FileSystem } = LAYOUT;
    // One for all imports, because functions cannot leave the table of WebAssembly.
    this.fileSystem = this.allocate(FileSystem.size);
    this.setU32(this.fileSystem, FileSystem.size);
    this.setU32(this.fileSystem + FileSystem.open, module.addFunction((_, path, out) => this.openFile(path, out), 'iiii'));
    this.setU32(this.fileSystem + FileSystem.size_, module.addFunction((_, file, out) => {
      this.setU64(out, this.files.get(file).length);
      return 0;
    }, 'iiii'));
    this.setU32(this.fileSystem + FileSystem.read, module.addFunction((_, file, offset, buffer, size, out) => {
      const from = Number(offset);
      const part = this.files.get(file).subarray(from, from + Number(size));
      module.HEAPU8.set(part, buffer >>> 0);
      this.setU64(out, part.length);
      return 0;
    }, 'iiijiji'));
    this.setU32(this.fileSystem + FileSystem.close, module.addFunction((_, file) => {
      this.files.delete(file);
    }, 'vii'));
  }

  // The memory moves when it grows, so this is asked for every time.
  get view() {
    const { buffer } = this.module.HEAPU8;
    if (this.lastView?.buffer !== buffer) this.lastView = new DataView(buffer);
    return this.lastView;
  }

  allocate(size) {
    const pointer = this.module._malloc(size) >>> 0;
    if (!pointer) throw new RangeError('there is not enough memory');
    this.module.HEAPU8.fill(0, pointer, pointer + size);
    return pointer;
  }

  /** Memory with these bytes and a zero behind them. */
  keep(bytes) {
    const pointer = this.module._malloc(bytes.length + 1) >>> 0;
    if (!pointer) throw new RangeError('there is not enough memory');
    this.module.HEAPU8.set(bytes, pointer);
    this.module.HEAPU8[pointer + bytes.length] = 0;
    return pointer;
  }

  setU32(at, value) { this.view.setUint32(at >>> 0, value, true); }
  setU64(at, value) { this.view.setBigUint64(at >>> 0, BigInt(value), true); }

  openFile(path, out) {
    try {
      const start = path >>> 0;
      const name = decoder.decode(this.module.HEAPU8.subarray(start, this.module.HEAPU8.indexOf(0, start)));
      const found = this.find(name);
      if (found == null) return 1;
      this.files.set(++this.lastFile, asBytes(found));
      this.setU32(out, this.lastFile);
      return 0;
    } catch (error) {
      // It must not go through the library, so parse() throws it.
      this.error = error;
      return 1;
    }
  }

  u32(at) { return this.view.getUint32(at, true); }
  f32(at) { return this.view.getFloat32(at, true); }
  f64(at) { return this.view.getFloat64(at, true); }
  f32s(at, count) { return Array.from({ length: count }, (_, i) => this.f32(at + 4 * i)); }

  index(at) {
    const index = this.u32(at);
    return index === INVALID_INDEX ? null : index;
  }

  copy(from, length) { return this.module.HEAPU8.slice(from, from + length); }
  text(at) { return decoder.decode(this.copy(this.u32(at), this.u32(at + 4))); }
  bytes(at) { return this.copy(this.u32(at), Number(this.view.getBigUint64(at + 8, true))); }

  typed(type, from, count) {
    return count === 0 ? new type(0) : new type(this.copy(from, count * type.BYTES_PER_ELEMENT).buffer);
  }

  array(type, at, width) { return this.typed(type, this.u32(at), this.u32(at + 4) * width); }
  indices(at) { return this.typed(this.u32(at + 8) === 2 ? Uint16Array : Uint32Array, this.u32(at), this.u32(at + 4)); }
  values(type, at, count) { return this.typed(SCALARS[type], this.u32(at), count); }

  /** Calls a function that fills a struct of `size` bytes, and reads it. */
  get(name, size, read, ...place) {
    const pointer = this.allocate(size);
    try {
      this.setU32(pointer, size);
      const status = this.module[name](this.scene, ...place, pointer);
      if (status !== 0) throw new Error(`${name} fails with ${status}`);
      return read(this, pointer, place.at(-1));
    } finally {
      this.module._free(pointer);
    }
  }

  list(name, size, count, read, ...place) {
    return Array.from({ length: count }, (_, i) => this.get(name, size, read, ...place, i));
  }

  metadata(at) {
    const { MetadataEntry: entry } = LAYOUT;
    const begin = this.u32(at);
    const out = new Map();
    for (let i = 0; i < this.u32(at + 4); ++i)
      this.get('_impaws_scene_get_metadata', entry.size, (_, p) => {
        const read = [
          () => this.u32(p + entry.b) !== 0,
          () => {
            const value = this.view.getBigInt64(p + entry.i, true);
            return Number.isSafeInteger(Number(value)) ? Number(value) : value;
          },
          () => this.f64(p + entry.f),
          () => this.text(p + entry.string),
          () => this.f32s(p + entry.v, 3),
          () => this.bytes(p + entry.bytes),
        ][this.u32(p + entry.type)];
        out.set(this.text(p + entry.key), read());
      }, begin + i);
    return out;
  }
}

/** @param {ArrayBuffer | ArrayBufferView} data */
export function asBytes(data) {
  if (ArrayBuffer.isView(data)) return new Uint8Array(data.buffer, data.byteOffset, data.byteLength);
  if (data instanceof ArrayBuffer || Object.prototype.toString.call(data) === '[object SharedArrayBuffer]')
    return new Uint8Array(data);
  throw new TypeError('the data has to be an ArrayBuffer or a view of one');
}

export const encode = (text) => encoder.encode(text);
export { EXPORT, IMPORT, LAYOUT, TABLES };
