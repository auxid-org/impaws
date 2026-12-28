#!/usr/bin/env python3
# Impaws: Modern Asset Importer Library
#
# Copyright (C) 2026 I-A-S (ias@iasoft.dev)
# Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
#
# This source code is licensed under the Apache License, Version 2.0.
# A copy of this license is included in the LICENSE file at the root of this project,
# and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.
"""Fuzzes several importers for the same time each, from the same models, and counts what breaks. README.md tells how to
use it. libFuzzer looks for its own files, so unlike compare.py this does not find the same every time.
"""

import argparse
import base64
import concurrent.futures
import json
import os
import re
import subprocess
import tempfile
import time
import urllib.parse
from pathlib import Path

from compare import FORMATS, MAX_SEED, MEGABYTES, SECONDS, find_seeds, run


def more_seeds(folder: Path) -> list[bytes]:
    """The glTF files of a folder, with what lies next to them inside, and its images, each in a glTF file of its own."""
    kinds = {".png": "image/png", ".jpg": "image/jpeg", ".jpeg": "image/jpeg", ".webp": "image/webp",
             ".dds": "image/vnd-ms.dds", ".ktx2": "image/ktx2"}

    def inside(path: Path) -> str:
        return f"data:{kinds.get(path.suffix.lower(), 'application/octet-stream')};base64," + \
            base64.b64encode(path.read_bytes()).decode()

    seeds = {}
    for path in sorted(folder.rglob("*")):
        suffix = path.suffix.lower()
        if not path.is_file() or path.stat().st_size > MAX_SEED:
            continue
        if suffix == ".glb":
            data = path.read_bytes()
        elif suffix in kinds:
            data = json.dumps({"asset": {"version": "2.0"}, "images": [{"uri": inside(path)}]}).encode()
        elif suffix == ".gltf":
            document = json.loads(path.read_bytes())
            for one in document.get("buffers", []) + document.get("images", []):
                other = path.parent / urllib.parse.unquote(one.get("uri", "data:"))
                if not one.get("uri", "data:").startswith("data:") and other.is_file():
                    one["uri"] = inside(other)
            data = json.dumps(document).encode()
        else:
            continue
        if len(data) <= MAX_SEED:
            seeds[data] = None
    return list(seeds)


def fuzz(name: str, build: Path, source: str, format_: str, seeds: list[bytes], seconds: int, folder: Path):
    place = folder / f"{name}-{format_}"
    for part in ("corpus", "found"):
        (place / part).mkdir(parents=True)
    for i, data in enumerate(seeds):
        (place / "corpus" / f"seed-{i}").write_bytes(data)
    environment = os.environ | {"FORMAT": format_, "ASAN_OPTIONS": "detect_leaks=0:handle_sigill=1"}
    # libFuzzer ends with the first file that breaks something, so it starts again until the time is over. Its -fork mode
    # should do that, but its main process crashes with Clang 23.
    start = time.monotonic()
    tries = runs = 0
    with (place / "log.txt").open("w") as log:
        while (left := round(seconds - (time.monotonic() - start))) > 0:
            runs += 1
            options = [f"-max_total_time={left}", f"-timeout={SECONDS}", f"-rss_limit_mb={MEGABYTES}",
                       f"-max_len={MAX_SEED}", f"-seed={runs}", "-print_final_stats=1", f"-artifact_prefix={place}/found/"]
            done = subprocess.run([build / "bin/Fuzzer", *options, place / "corpus"], env=environment, cwd=place,
                                  text=True, errors="replace", stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            log.write(done.stdout)
            count = re.search(r"^stat::number_of_executed_units: (\d+)", done.stdout, re.M)
            if count is None:
                raise RuntimeError(f"the fuzzer of {name} for {format_} does not work, see {place}/log.txt")
            tries += int(count[1])
    # Once more one by one, to judge all of them as compare.py does.
    found = sorted((place / "found").iterdir())
    paths = found + sorted((place / "corpus").iterdir())
    _, ended, undefined = run(build / "bin/Runner", name, format_, paths, place, source)
    kinds: dict[str, set] = {}
    for _, kind, where in ended:
        kinds.setdefault(kind, set()).add(where)
    return name, format_, tries, runs, kinds, undefined


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("library", nargs="+", help="NAME=BUILD=SOURCE, as for compare.py")
    parser.add_argument("--assimp", type=Path, required=True, help="the source of assimp, for its models")
    parser.add_argument("--models", type=Path, help="a folder with more glTF files and images to start from")
    parser.add_argument("--seconds", type=int, default=3600, help="for each library and format")
    parser.add_argument("--jobs", type=int, default=os.cpu_count())
    parser.add_argument("--folder", type=Path, help="keep the files here. Not for publishing")
    parser.add_argument("--json", type=Path, help="write the result here too")
    options = parser.parse_args()
    folder = (options.folder or Path(tempfile.mkdtemp(prefix="impaws-fuzz-"))).resolve()
    seeds = find_seeds(options.assimp)
    if options.models:
        seeds["gltf"] += more_seeds(options.models)
    result: dict = {}
    with concurrent.futures.ThreadPoolExecutor(options.jobs) as pool:
        jobs = []
        for text in options.library:
            name, build, source = text.split("=")
            result[name] = {"files tried": {}, "times it ended early": {}, "places": {}, "places with undefined behavior": 0}
            for format_ in FORMATS:
                jobs.append(pool.submit(fuzz, name, Path(build).resolve(), str(Path(source).resolve()) + "/", format_,
                                        seeds[format_], options.seconds, folder))
        details: dict = {}
        for job in jobs:
            name, format_, tries, runs, kinds, undefined = job.result()
            result[name]["files tried"][format_] = tries
            result[name]["times it ended early"][format_] = runs - 1
            for kind, places in kinds.items():
                result[name]["places"].setdefault(kind, {})[format_] = len(places)
                details.setdefault(name, {}).setdefault(kind, []).extend(sorted(places))
            details.setdefault(name, {}).setdefault("undefined", []).extend(sorted(undefined))
    for name in result:
        result[name]["places with undefined behavior"] = len(set(details.get(name, {}).get("undefined", [])))
    out = {"seconds for each library and format": options.seconds, "libraries": result}
    print(json.dumps(out, indent=2))
    if options.json:
        options.json.write_text(json.dumps(out, indent=2) + "\n")
    if options.folder:
        (folder / "places.json").write_text(json.dumps(details, indent=2))


if __name__ == "__main__":
    main()
