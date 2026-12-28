# Impaws: Modern Asset Importer Library
#
# Copyright (C) 2026 I-A-S (ias@iasoft.dev)
# Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
#
# This source code is licensed under the Apache License, Version 2.0.
# A copy of this license is included in the LICENSE file at the root of this project,
# and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.
"""Writes everything in some models as text, the same as the bindings of the other languages. tests/bindings.py compares
them. Each line has a place and a number, a word, or the length and the CRC-32 of a text or an array."""

import dataclasses
import re
import struct
import sys
import zlib
from enum import IntEnum

import impaws


def number(value):
    return struct.pack(">d", value).hex() if value == value else "nan"


def dump(value, path, out):
    if value is None:
        out(path, "none")
    elif isinstance(value, IntEnum):
        out(path, value.name.lower())
    elif isinstance(value, (bool, int, float)):
        out(path, number(value))
    elif isinstance(value, (str, bytes)):
        data = value.encode() if isinstance(value, str) else value
        out(path, f"{len(data)} {zlib.crc32(data)}")
    elif isinstance(value, memoryview):
        text = f"{value.nbytes // value.itemsize} {zlib.crc32(value.tobytes())}"
        if value.format == "f":
            # For a comparison that allows other rounding: a sum that depends on the order, and the size of all.
            total = size = 0.0
            for i, one in enumerate(value.cast("B").cast("f") if value.nbytes else ()):
                total += one * (i % 7 + 1)
                size += abs(one)
            text += f" {number(total)} {number(size)}"
        out(path, text)
    elif isinstance(value, dict):
        for i, key in enumerate(sorted(value, key=str.encode)):
            dump(key, f"{path}[{i}].key", out)
            dump(value[key], f"{path}[{i}].value", out)
    elif isinstance(value, (list, tuple)):
        for i, one in enumerate(value):
            dump(one, f"{path}[{i}]", out)
    else:
        for field in dataclasses.fields(value):
            dump(getattr(value, field.name), f"{path}.{field.name}", out)


for name in sys.stdin.read().splitlines():
    print(f"# {name}")
    write = lambda path, text: print(path, text)
    with open(name, "rb") as file:
        data = file.read()
    try:
        scene = impaws.parse(data, re.sub(r".*\.", "", name))
    except impaws.ImpawsError as error:
        dump(error.status, "status", write)
        dump(error.report, "report", write)
        continue
    dump(scene.info, "info", write)
    for table in ("nodes", "meshes", "materials", "textures", "images", "skeletons", "clips", "baked_clips", "cameras", "lights", "report"):
        dump(getattr(scene, table), table, write)
