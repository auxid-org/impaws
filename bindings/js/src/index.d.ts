// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

import type { BakeLayout, Format, PixelFormat, ProcessStep, Scene, Severity, Status } from './records.js';

export type * from './records.js';

/** An error, a warning or a note of the importer. */
export interface ReportEntry {
  severity: Severity;
  status: Status;
  message: string;
  /** The file that it is about, or ''. */
  sourceFile: string;
  /** Where in the file, or 0. */
  byteOffset: number;
  /** The line of a text file, or 0. */
  line: number;
}

/** A model that could not be imported. */
export class ImpawsError extends Error {
  constructor(status: Status, report: ReportEntry[]);
  readonly status: Status;
  /** All messages of the importer. */
  readonly report: ReportEntry[];
}

export type Bytes = ArrayBuffer | ArrayBufferView;

/** What a model may use at most. 0 is the default of the library. */
export interface Limits {
  maxInputBytes?: number;
  maxArenaBytes?: number;
  maxVertices?: number;
  maxIndices?: number;
  maxNodeDepth?: number;
  maxTextureDimension?: number;
  maxExternalFiles?: number;
}

export interface ParseOptions {
  /** A file extension such as 'glb'. Without it, the bytes tell. */
  format?: string;
  /** The files that the model refers to, by their path relative to it, or a function that gives them. */
  files?: Record<string, Bytes> | ((path: string) => Bytes | null | undefined);
  /** `false` leaves other files out, without a warning. */
  externalFiles?: boolean;
  /** Moves a scene that is far away to the middle, and says how far in `scene.info.origin`. */
  rebaseLargeCoordinates?: boolean;
  /** Imports the meshes that a file has, also if it says that they are drawn smoother than that. */
  noSubdivision?: boolean;
  /** Which scene of a glTF file. Without it, its default. */
  sceneIndex?: number;
  /** How far animations may be off when their curves are converted. 0 is the default, 1e-4. */
  curveTolerance?: number;
  limits?: Limits;
  /** Changes the scene after it is imported. */
  process?: ProcessOptions;
}

/** How to change a scene. */
export interface ProcessOptions {
  /** What to do. The order does not matter. */
  steps: Iterable<ProcessStep>;
  /** 'generate-normals': edges that are sharper stay sharp. In radians, 60 degrees if it is left out or 0. */
  normalSmoothingAngle?: number;
  /** 'weld-vertices': how far the numbers of two vertices that become one can be apart. */
  weldEpsilon?: number;
  /** 'limit-weights': how many joints can move a vertex. 4 if it is left out. */
  maxWeights?: number;
  /** 'bake-animation': how many frames a second of `scene.bakedClips` has. 30 if it is left out. */
  bakeFrameRate?: number;
  /** 'bake-animation': 'local-trs' if it is left out. */
  bakeLayout?: BakeLayout;
}

/** How to write a scene. */
export interface ExportOptions {
  format: Exclude<Format, 'unknown' | 'fbx'>;
  /** STL and PLY as text. */
  ascii?: boolean;
  /** glTF has the images in it that are files of their own. `files` has to give them. */
  embedImages?: boolean;
}

/** A file that an export has made. */
export interface ExportedFile {
  /** Its name, relative to the main file. */
  name: string;
  bytes: Uint8Array;
}

/** How to decode images. */
export interface DecodeOptions {
  /** 'rgba8' if it is left out. */
  format?: PixelFormat;
  /** The width to give them. Without it, they keep their own. */
  width?: number;
  /** The height to give them. Without it, they keep their own. */
  height?: number;
}

/** The pixels of an image, row by row from the top left, each with red, green, blue and alpha. */
export interface DecodedImage {
  width: number;
  height: number;
  format: PixelFormat;
  data: Uint8Array | Uint16Array | Float32Array;
}

/**
 * Imports a model. The scene consists of plain objects and typed arrays of its own, so there is nothing to free.
 * Throws an ImpawsError if the model cannot be imported.
 */
export function parse(data: Bytes, options?: ParseOptions): Promise<Scene>;

/**
 * As above, and also decodes the images: PNG, JPEG, WebP, DDS and KTX2. `scene.pixels[i]` are those of `scene.images[i]`,
 * or null if it cannot be decoded. `scene.report` tells why.
 */
export function parse(data: Bytes, options: ParseOptions & { decodeImages: true | DecodeOptions }):
  Promise<Scene & { pixels: (DecodedImage | null)[] }>;

/**
 * As above, and also writes the scene in another format. `scene.files` has the files, the main one first, and
 * `scene.report` a warning for what the format cannot keep.
 */
export function parse(data: Bytes, options: ParseOptions & { export: ExportOptions }):
  Promise<Scene & { files: ExportedFile[] }>;

/** The version of the library, such as '1.2.3'. */
export function version(): Promise<string>;
