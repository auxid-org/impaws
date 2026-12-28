#!/usr/bin/env python3
# Impaws: Modern Asset Importer Library
#
# Copyright (C) 2026 I-A-S (ias@iasoft.dev)
# Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
#
# This source code is licensed under the Apache License, Version 2.0.
# A copy of this license is included in the LICENSE file at the root of this project,
# and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.
"""Gives the same broken files to several importers, and counts what breaks. README.md tells how to use it.

The files depend only on the seeds, --count and this script, so everyone gets the same ones. Their hash is in the result.
"""

import argparse
import base64
import concurrent.futures
import hashlib
import json
import os
import random
import re
import shutil
import subprocess
import tempfile
import urllib.parse
from collections import Counter, defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FORMATS = {"gltf": (".gltf", ".glb"), "fbx": (".fbx",), "obj": (".obj",), "ply": (".ply",), "stl": (".stl",)}
MAX_SEED = 200_000  # Larger files only make the test slower.
SECONDS = 10
MEGABYTES = 2048
CHUNK = 250

NUMBERS = [0, 1, 0x7F, 0x80, 0xFF, 0x7FFF, 0x8000, 0xFFFF, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF, 0xFFFFFFFE, 0x10000]
WORDS = [b"-1", b"0", b"4294967295", b"4294967296", b"-2147483648", b"1e999", b"nan", b"99999999999999999999", b"", b"1.5"]


def find_seeds(assimp: Path) -> dict[str, list[bytes]]:
    """The models that come with both projects, so that neither is tested only with what it knows."""
    folders = [ROOT / "vendor/cgltf/fuzz/data", ROOT / "vendor/ufbx/data", assimp / "test/models"]
    seeds: dict[str, dict[str, bytes]] = {name: {} for name in FORMATS}
    for folder in folders:
        for path in sorted(folder.rglob("*")):
            for name, extensions in FORMATS.items():
                if path.suffix.lower() in extensions and path.is_file() and 0 < path.stat().st_size <= MAX_SEED:
                    # Impaws does not have glTF 1.0, which is another format.
                    if "glTF" in path.parts or "glTF1" in path.parts:
                        continue
                    # These have been broken already, to test ufbx, which is a part of Impaws.
                    if path.name.startswith("fuzz_"):
                        continue
                    data = embed(path)
                    seeds[name][hashlib.sha256(data).hexdigest()] = data
    # By content, because the folders differ from computer to computer.
    return {name: [found[key] for key in sorted(found)] for name, found in seeds.items()}


def embed(path: Path) -> bytes:
    """A .gltf file with the buffers that lie next to it inside, because the libraries get only one file."""
    data = path.read_bytes()
    if path.suffix.lower() != ".gltf":
        return data
    try:
        document = json.loads(data)
        for buffer in document["buffers"]:
            if not buffer["uri"].startswith("data:"):
                content = (path.parent / urllib.parse.unquote(buffer["uri"])).read_bytes()
                buffer["uri"] = "data:application/octet-stream;base64," + base64.b64encode(content).decode()
    except (ValueError, KeyError, TypeError, AttributeError, OSError):
        return data  # A broken seed is a seed too.
    embedded = json.dumps(document, indent=1).encode()
    return embedded if len(embedded) <= MAX_SEED else data


def break_file(data: bytes, dice: random.Random) -> bytes:
    """Makes one to eight changes. Only getrandbits() is used, because it is the same in every version of Python."""
    pick = lambda count: dice.getrandbits(32) % count
    out = bytearray(data)
    for _ in range(1 + pick(8)):
        if not out:
            break
        at = pick(len(out))
        kind = pick(8)
        if kind == 0:
            out[at] ^= 1 << pick(8)
        elif kind == 1:
            out[at] = pick(256)
        elif kind == 2:
            size = (1, 2, 4, 8)[pick(4)]
            out[at:at + size] = (NUMBERS[pick(len(NUMBERS))] & ((1 << 8 * size) - 1)).to_bytes(size, "little")
        elif kind == 3:
            del out[at:at + 1 + pick(64)]
        elif kind == 4:
            out[at:at] = out[at:at + 1 + pick(64)]
        elif kind == 5:
            other = pick(len(out))
            size = 1 + pick(64)
            out[at:at + size] = out[other:other + size]
        elif kind == 6 and pick(8) == 0:
            del out[at:]
        else:
            # A number of a text file.
            found = re.compile(rb"-?\d+(\.\d+)?").search(out, at)
            if found:
                out[found.start():found.end()] = WORDS[pick(len(WORDS))]
    return bytes(out)


def where(report: str, source: str) -> str:
    """The first line of the library's own code in a report."""
    for file, line in re.findall(r"^\s+#\d+ 0x[0-9a-f]+ in .*? (/[^\s:]+):(\d+)", report, re.M):
        if source in file and "/tests/security/" not in file:
            return f"{file.split(source, 1)[1].lstrip('/')}:{line}"
    return "?"


def judge(report: str, code: int, source: str) -> tuple[str, str]:
    """What ended the program, and where."""
    if code == 99:
        return "too slow", ""
    if re.search(r"allocation-size-too-big|out-of-memory|hard rss limit|requested allocation size", report):
        return "too much memory", where(report, source)
    found = re.search(r"ERROR: AddressSanitizer: ([\w-]+)", report)
    kind = found[1] if found else f"exit {code}"
    # Both libraries can stop the program when something is impossible. That is safe, but it still ends the program.
    if kind in ("ABRT", "ILL", "TRAP"):
        return "stopped by a check", where(report, source)
    if kind == "stack-overflow":
        return "endless recursion", where(report, source)
    access = re.search(r"^(READ|WRITE) of size", report, re.M) or re.search(r"caused by a (READ|WRITE) memory", report)
    return f"memory error: {kind}{' ' + access[1].lower() if access else ''}", where(report, source)


def run(runner: Path, name: str, format_: str, paths: list[Path], folder: Path, source: str):
    """Imports all files. Returns how many were accepted, [(file, kind, place)], and the places with undefined behavior."""
    listed = folder / f"{name}.txt"
    listed.write_text("".join(f"{path}\n" for path in paths))
    environment = os.environ | {
        "ASAN_OPTIONS": f"detect_leaks=0:handle_abort=1:handle_sigill=1:hard_rss_limit_mb={MEGABYTES}:max_allocation_size_mb={MEGABYTES}",
        "UBSAN_OPTIONS": "print_stacktrace=0",
    }
    accepted, ended, undefined, start = 0, [], set(), 0
    while start < len(paths):
        log = folder / f"{name}.log"
        with log.open("wb") as out:
            code = subprocess.run([runner, str(SECONDS), format_, listed, str(start)], stderr=out,
                                  stdout=subprocess.DEVNULL, env=environment).returncode
        text = log.read_text(errors="replace")
        accepted += len(re.findall(r"^@end \d+ 1$", text, re.M))
        for file, line, what in re.findall(r"^(/[^\s:]+):(\d+):\d+: runtime error: (.*)", text, re.M):
            if source in file:
                undefined.add(f"{file.split(source, 1)[1].lstrip('/')}:{line}")
        if code == 0:
            break
        begun = re.findall(r"^@begin (\d+)$", text, re.M)
        if not begun:
            raise RuntimeError(f"{runner} does not start: {text[-2000:]}")
        last = int(begun[-1])
        ended.append((last, *judge(text.rsplit("@begin", 1)[1], code, source)))
        start = last + 1
    return accepted, ended, undefined


def work(format_: str, first: int, count: int, seeds: list[bytes], libraries: dict, keep: Path | None):
    """One part of the files, for every library. first < 0: the seeds as they are."""
    folder = Path(tempfile.mkdtemp(prefix="impaws-security-", dir="/dev/shm" if Path("/dev/shm").is_dir() else None))
    try:
        paths, digest = [], hashlib.sha256()
        for i in range(count):
            data = seeds[(i if first < 0 else first + i) % len(seeds)]
            if first >= 0:
                data = break_file(data, random.Random((first + i) * 8 + list(FORMATS).index(format_)))
            path = folder / f"{i}.{format_}"
            path.write_bytes(data)
            digest.update(hashlib.sha256(data).digest())
            paths.append(path)
        results = {}
        for name, (runner, source) in libraries.items():
            results[name] = run(runner, name, format_, paths, folder, source)
            if keep:
                for index, kind, place in results[name][1]:
                    to = keep / name / re.sub(r"\W+", "-", f"{kind} {place}")
                    to.mkdir(parents=True, exist_ok=True)
                    shutil.copy(paths[index], to / f"{max(first, 0) + index}.{format_}")
        return format_, first, count, digest.hexdigest(), results
    finally:
        shutil.rmtree(folder)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("library", nargs="+", help="NAME=BUILD=SOURCE: a build of tests/security and the source of its library")
    parser.add_argument("--assimp", type=Path, required=True, help="the source of assimp, for its models")
    parser.add_argument("--count", type=int, default=20_000, help="broken files for each format")
    parser.add_argument("--jobs", type=int, default=os.cpu_count())
    parser.add_argument("--keep", type=Path, help="keep the files that break something here. Not for publishing")
    parser.add_argument("--json", type=Path, help="write the result here too")
    options = parser.parse_args()

    libraries = {}
    for text in options.library:
        name, build, source = text.split("=")
        libraries[name] = (Path(build).resolve() / "bin/Runner", str(Path(source).resolve()) + "/")
    seeds = find_seeds(options.assimp)
    parts = []
    for format_, found in seeds.items():
        parts.append((format_, -1, len(found), found))
        parts += [(format_, first, min(CHUNK, options.count - first), found) for first in range(0, options.count, CHUNK)]

    total = {name: {"seeds accepted": Counter(), "accepted": Counter(), "ended": defaultdict(Counter),
                    "places": defaultdict(set), "undefined": set(), "seeds ended": Counter()} for name in libraries}
    digests = {}
    with concurrent.futures.ThreadPoolExecutor(options.jobs) as pool:
        for format_, first, count, digest, results in pool.map(lambda part: work(*part, libraries, options.keep), parts):
            digests[format_, first] = digest
            for name, (accepted, ended, undefined) in results.items():
                into = total[name]
                into["seeds accepted" if first < 0 else "accepted"][format_] += accepted
                into["undefined"] |= undefined
                for _, kind, place in ended:
                    if first < 0:
                        into["seeds ended"][format_] += 1
                        continue
                    into["ended"][kind][format_] += 1
                    into["places"][kind].add(place)

    out = {
        "files": {"formats": {name: {"seeds": len(found), "broken": options.count} for name, found in seeds.items()},
                  "sha256": hashlib.sha256("".join(digests[key] for key in sorted(digests)).encode()).hexdigest()},
        "libraries": {name: {
            "seeds accepted": dict(into["seeds accepted"]), "seeds that end it": dict(into["seeds ended"]),
            "accepted": dict(into["accepted"]),
            "ended by": {kind: {"files": dict(formats), "places": len(into["places"][kind])}
                         for kind, formats in sorted(into["ended"].items())},
            "places with undefined behavior": len(into["undefined"]),
        } for name, into in total.items()},
    }
    print(json.dumps(out, indent=2))
    if options.json:
        options.json.write_text(json.dumps(out, indent=2) + "\n")
    if options.keep:
        places = {name: {"ended": {kind: sorted(found) for kind, found in into["places"].items()},
                         "undefined": sorted(into["undefined"])} for name, into in total.items()}
        (options.keep / "places.json").write_text(json.dumps(places, indent=2))


if __name__ == "__main__":
    main()
