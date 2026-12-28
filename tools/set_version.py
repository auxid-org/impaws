"""Writes the version of Impaws into every file that has it.

    python3 tools/set_version.py 1.2.3
"""

import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent


def main() -> int:
    if len(sys.argv) != 2 or not re.fullmatch(r"\d+\.\d+\.\d+", sys.argv[1]):
        print(__doc__)
        return 2
    version = sys.argv[1]
    major, minor, patch = version.split(".")

    # The file, what to look for, and what to put there. Each has to be found exactly once.
    places = [
        ("include/impaws/impaws.h", rf"(#define IMPAWS_VERSION_{name}) \d+", rf"\g<1> {number}")
        for name, number in (("MAJOR", major), ("MINOR", minor), ("PATCH", patch))
    ]
    places += [
        ("src/modules/impaws-definitions.cppm", rf"(constexpr u32 VERSION_{name} =) \d+;", rf"\g<1> {number};")
        for name, number in (("MAJOR", major), ("MINOR", minor), ("PATCH", patch))
    ]
    places += [
        ("bindings/python/pyproject.toml", r'(?m)^version = ".*"$', f'version = "{version}"'),
        ("bindings/rust/Cargo.toml", r'(?m)^version = ".*"$', f'version = "{version}"'),
        ("bindings/js/package.json", r'(?m)^  "version": ".*",$', f'  "version": "{version}",'),
        ("README.md", r"find_package\(impaws [\d.]+ REQUIRED\)", f"find_package(impaws {major}.{minor} REQUIRED)"),
        ("tests/consumer/CMakeLists.txt", r"find_package\(impaws [\d.]+ REQUIRED\)",
         f"find_package(impaws {major}.{minor} REQUIRED)"),
    ]
    for name, pattern, new in places:
        path = ROOT / name
        text, count = re.subn(pattern, new, path.read_text(encoding="utf-8"))
        if count != 1:
            print(f"{name}: '{pattern}' was found {count} times instead of once")
            return 1
        path.write_text(text, encoding="utf-8")

    # The bindings take theirs from the C header.
    subprocess.run([sys.executable, str(ROOT / "tools" / "bindings.py")], check=True)
    print(f"Impaws is version {version} now")
    return 0


if __name__ == "__main__":
    sys.exit(main())
