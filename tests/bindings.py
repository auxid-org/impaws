#!/usr/bin/env python3
# Impaws: Modern Asset Importer Library
#
# Copyright (C) 2026 I-A-S (ias@iasoft.dev)
# Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
#
# This source code is licensed under the Apache License, Version 2.0.
# A copy of this license is included in the LICENSE file at the root of this project,
# and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.
"""Imports all models with the bindings of Python, Rust and JavaScript, and fails if they do not give the same.

Python and Rust have to be equal to the last bit, and JavaScript but for rounding.

They have to be built, see bindings/README.md. For Python and Rust, IMPAWS_LIBRARY and IMPAWS_DIR can name the library.
"""

import concurrent.futures
import os
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BINDINGS = ROOT / "bindings"
JOBS = min(os.cpu_count() or 4, 8)
COMMANDS = {
    "Python": [sys.executable, BINDINGS / "python/tests/dump.py"],
    "Rust": [BINDINGS / "rust/target/debug/examples/dump"],
    "JavaScript": ["node", BINDINGS / "js/tests/dump.mjs"],
}


def is_near(one: str, other: str) -> bool:
    """Whether two lines are the same but for rounding. WebAssembly cannot multiply and add in one step."""
    a, b = one.split(" "), other.split(" ")
    if one == other:
        return True
    if len(a) != len(b) or a[0] != b[0] or len(a) not in (2, 5) or "nan" in a + b:
        return False
    try:
        if len(a) == 2:
            x, y = (struct.unpack(">d", bytes.fromhex(text))[0] for text in (a[1], b[1]))
            return abs(x - y) <= 1e-5 * max(1.0, abs(x))
        x, y, size = (struct.unpack(">d", bytes.fromhex(text))[0] for text in (a[3], b[3], a[4]))
        return a[1] == b[1] and abs(x - y) <= 1e-5 * max(1.0, size)
    except (ValueError, struct.error):
        return False


def main() -> None:
    folders = [ROOT / "vendor/cgltf/fuzz/data", ROOT / "vendor/ufbx/data", ROOT / "examples/models"]
    models = sorted(str(path) for folder in folders for path in folder.rglob("*")
                    if path.suffix.lower() in (".glb", ".gltf", ".fbx", ".obj", ".ply", ".stl")
                    and path.stat().st_size < 4_000_000 and not path.name.startswith("fuzz_"))
    subprocess.run(["cargo", "build", "--example", "dump", "--manifest-path", BINDINGS / "rust/Cargo.toml"], check=True)
    parts = [models[i::JOBS] for i in range(JOBS)]

    def dump(job):
        language, part = job
        done = subprocess.run(COMMANDS[language], input="\n".join(part), text=True, capture_output=True, encoding="utf-8")
        if done.returncode != 0:
            sys.exit(f"{language} fails with {done.returncode}: {done.stderr[-2000:]}")
        return done.stdout.split("\n")

    with concurrent.futures.ThreadPoolExecutor(JOBS) as pool:
        dumps = {language: list(pool.map(dump, [(language, part) for part in parts])) for language in COMMANDS}
    lines = sum(map(len, dumps["Python"]))
    different = 0
    for language in ("Rust", "JavaScript"):
        for ours, theirs in zip(dumps["Python"], dumps[language]):
            model = ""
            if len(ours) != len(theirs):
                different += 1
                print(f"Python has {len(ours)} lines, {language} {len(theirs)}")
            for one, other in zip(ours, theirs):
                model = one if one.startswith("# ") else model
                if one != other and not (language == "JavaScript" and is_near(one, other)):
                    different += 1
                    if different <= 20:
                        print(f"{model}\n  Python: {one}\n  {language}: {other}")
    accepted = sum(line.startswith("info.source_format") for part in dumps["Python"] for line in part)
    print(f"{len(models)} models, {accepted} of them imported, {lines} values, {different} differences")
    if different or accepted < 400:
        sys.exit(1)


if __name__ == "__main__":
    main()
