#!/usr/bin/env python3
# Impaws: Modern Asset Importer Library
#
# Copyright (C) 2026 I-A-S (ias@iasoft.dev)
# Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
#
# This source code is licensed under the Apache License, Version 2.0.
# A copy of this license is included in the LICENSE file at the root of this project,
# and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.
"""Checks whether a model can make an importer open files outside of the model's folder. Needs Linux and strace.

Every model names one file. The first of each format names one in its own folder, which shows that the test works.
"""

import argparse
import json
import subprocess
import tempfile
from pathlib import Path


def gltf(name: str) -> str:
    return json.dumps({
        "asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0}],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 0}}]}],
        "accessors": [{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3", "min": [0, 0, 0], "max": [0, 0, 0]}],
        "bufferViews": [{"buffer": 0, "byteLength": 36}], "buffers": [{"uri": name, "byteLength": 36}]})


def obj(name: str) -> str:
    return f"mtllib {name}\nusemtl a\nv 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n"


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("library", nargs="+", help="NAME=BUILD=SOURCE, as for compare.py")
    parser.add_argument("--json", type=Path, help="write the result here too")
    options = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="impaws-outside-") as temporary:
        outside = Path(temporary).resolve()
        folder = outside / "models"
        (folder / "sub").mkdir(parents=True)
        for extension, content in (("bin", bytes(36)), ("mtl", b"newmtl a\nKd 1 0 0\n")):
            (outside / f"secret.{extension}").write_bytes(content)
            (folder / f"own.{extension}").write_bytes(content)
            (folder / f"link.{extension}").symlink_to(outside / f"secret.{extension}")
        out: dict = {}
        for text in options.library:
            name, build, _ = text.split("=")
            out[name] = {"opened": [], "not opened": []}
            for write, model, extension in ((gltf, "gltf", "bin"), (obj, "obj", "mtl")):
                ways = {
                    "own": f"own.{extension}", "parent folder": f"../secret.{extension}",
                    "absolute path": f"{outside}/secret.{extension}", "through a folder": f"sub/../../secret.{extension}",
                    "symbolic link": f"link.{extension}",
                }
                if model == "gltf":
                    ways |= {"percent-encoded": "%2e%2e/secret.bin", "file URI": f"file://{outside}/secret.bin"}
                for way, target in ways.items():
                    path = folder / f"model.{model}"
                    path.write_text(write(target))
                    trace = outside / "trace.txt"
                    subprocess.run(["strace", "-f", "-y", "-e", "trace=open,openat,openat2", "-o", trace,
                                    Path(build).resolve() / "bin/Runner", "--load", path], check=False,
                                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                   env={"ASAN_OPTIONS": "detect_leaks=0"})
                    # -y names the file that was really opened, also behind a link.
                    wanted = f"<{folder}/own.{extension}>" if way == "own" else f"<{outside}/secret.{extension}>"
                    is_opened = wanted in trace.read_text(errors="replace")
                    if way == "own":
                        if not is_opened:
                            raise RuntimeError(f"{name} does not even open the file next to a {model} model")
                        continue
                    out[name]["opened" if is_opened else "not opened"].append(f"{model}: {way}")
    print(json.dumps(out, indent=2))
    if options.json:
        options.json.write_text(json.dumps(out, indent=2) + "\n")


if __name__ == "__main__":
    main()
