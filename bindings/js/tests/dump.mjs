// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// Writes everything in some models as text, the same as the bindings of the other languages. tests/bindings.py compares
// them.

import { readFileSync } from 'node:fs';
import { crc32 } from 'node:zlib';

import { ImpawsError, parse } from '../dist/index.js';

const lines = [];
const out = (path, text) => lines.push(`${path} ${text}`);
const number = Buffer.alloc(8);
const snake = (name) => name.replace(/[A-Z]/g, (letter) => `_${letter.toLowerCase()}`);
// The fields with one of a few words, which the other languages have as enums.
const isWord = /(\.|^)(severity|status|source_format|source_up_axis|source_handedness|type|alpha_mode|shading|mag_filter|min_filter|mipmap_mode|wrap_u|wrap_v|source|encoding|pre|post|path|interpolation|primitive)$/;

const hex = (value) => {
  number.writeDoubleBE(Number(value));
  return Number.isNaN(value) ? 'nan' : number.toString('hex');
};

function dump(value, path) {
  if (value === null) out(path, 'none');
  else if (typeof value === 'string' && isWord.test(path)) out(path, value.replaceAll('-', '_'));
  else if (typeof value === 'string') out(path, `${Buffer.byteLength(value)} ${crc32(value)}`);
  else if (typeof value !== 'object') out(path, hex(value));
  else if (ArrayBuffer.isView(value)) {
    let text = `${value.length} ${crc32(new Uint8Array(value.buffer))}`;
    if (value instanceof Float32Array) {
      const total = value.reduce((sum, one, i) => sum + one * ((i % 7) + 1), 0);
      text += ` ${hex(total)} ${hex(value.reduce((sum, one) => sum + Math.abs(one), 0))}`;
    }
    out(path, text);
  }
  else if (Array.isArray(value)) value.forEach((one, i) => dump(one, `${path}[${i}]`));
  else if (value instanceof Map)
    [...value].sort(([a], [b]) => Buffer.compare(Buffer.from(a), Buffer.from(b))).forEach(([key, one], i) => {
      dump(key, `${path}[${i}].key`);
      dump(one, `${path}[${i}].value`);
    });
  else for (const [name, one] of Object.entries(value)) dump(one, path ? `${path}.${snake(name)}` : snake(name));
}

for (const name of readFileSync(0, 'utf8').split('\n').filter(Boolean)) {
  lines.push(`# ${name}`);
  try {
    dump(await parse(readFileSync(name), { format: name.split('.').at(-1) }), '');
  } catch (error) {
    if (!(error instanceof ImpawsError)) throw error;
    dump(error.status, 'status');
    dump(error.report, 'report');
  }
}
process.stdout.write(`${lines.join('\n')}\n`);
