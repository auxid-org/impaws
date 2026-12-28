# How Impaws and assimp take broken files

A model from the internet can be broken by accident or on purpose. An importer should then refuse it, and neither read memory that is not its own, nor crash, nor use up the memory or the time of the program. This folder measures how well [Impaws](../../README.md) and [assimp](https://github.com/assimp/assimp) do that, in a way that everybody can repeat.

## Results

From 28 December 2026, on Linux x64 with Clang 23. assimp 6.0.6 is its newest release (commit `a79ff6b`), and master is commit `443680b` of 25 December 2026.

**100,000 broken files**, 20,000 of each format. The SHA-256 over all of them is `19979ea76f42d423a4537d9afb41bce80bec6f321c6d9f9c83b3320b59732945`.

| | Impaws | assimp 6.0.6 | assimp master |
| --- | ---: | ---: | ---: |
| Files with a memory error | 0 | 3 | 3 |
| Files that need too much memory | 0 | 305 | 279 |
| Files that are too slow | 0 | 67 | 67 |
| Places with undefined behavior | 0 | 11 | 11 |
| *Broken files that it still imports* | 7,773 | 13,030 | 13,029 |

**One hour of fuzzing** for each library and format, with one core each. Only for the release of assimp.

| | Impaws | assimp 6.0.6 |
| --- | ---: | ---: |
| Places with a memory error | 0 | 1 |
| Places that need too much memory | 0 | 7 |
| Places with endless recursion | 0 | 1 |
| Places that are too slow | 0 | 1 |
| Places with undefined behavior | 0 | 17 |
| *Files tried* | 24,114,877 | 11,108,561 |

The fuzzer has to start again each time a file ends the program, which is a part of why it tried fewer files with assimp. A file only counts when it also goes wrong outside of the fuzzer, for both libraries. One FBX file reached the 10 seconds with Impaws inside the fuzzer, and takes 2.9 seconds outside of it.

**One more hour of fuzzing for each format, only for Impaws**: this time it also decoded the images, processed the scene and exported it in every format. In 15,383,121 files it found no memory error, no endless recursion and no undefined behavior. It found that baking a very long animation took more than 2 GB, which is fixed in 1.0.1. Small FBX files that ask for a finely subdivided mesh can take longer than 10 seconds for all of this together: the slowest we have seen becomes a mesh with 3 million corners and takes 21 seconds with the checks. Importing it takes 6.5 seconds with them, and 1.6 seconds in a normal build.

**Files outside of the model's folder**: 10 ways to name one, 6 in glTF and 4 in OBJ.

| | Impaws | assimp 6.0.6 | assimp master |
| --- | ---: | ---: | ---: |
| Ways that make it open the file | 0 | 6 | 6 |

## How it is measured

**Both get the same treatment.** The same compiler, flags and checks (`-fsanitize=address,undefined`), the same limits, and only the five formats that both can read. Both have to import the whole model from memory. assimp also makes triangles and runs its `ValidateDataStructure` step, because Impaws always does these two things.

**Broken files** ([compare.py](compare.py)): it takes the test models of cgltf, ufbx and assimp, and breaks each in one or more ways, such as other bytes, missing or doubled parts, or huge numbers. The random numbers are fixed, so the same 100,000 files come out on every computer: their SHA-256 has to be the one above. Every file has 10 seconds and 2 GB. Files that were made to break one of the libraries are not among the models.

**Fuzzing** ([fuzz.py](fuzz.py)): libFuzzer looks for files that reach new code, for the same time with each library and format, starting from the same models. This finds other files each time, so the numbers differ a little.

**Files outside** ([outside.py](outside.py)): models that name a file outside of their folder, for example `../secret.bin` or through a symbolic link. `strace` shows what the importer opens. Both libraries load the models from disk with their default settings.

What counts as what:

| Result | Meaning |
| --- | --- |
| Memory error | AddressSanitizer stops the program: it reads or writes memory that it must not |
| Too much memory | It needs more than 2 GB for a file of at most 200 KB |
| Too slow | It needs more than 10 seconds |
| Undefined behavior | UndefinedBehaviorSanitizer finds a place in the library's code where C++ does not say what happens. Counted by place, not by file |

## What the numbers do not say

- They are about broken files, not about which library is better. assimp reads many more formats, and does more with a model.
- Impaws refuses more of the broken files. A file that is refused early has less chance to break something later. That is on purpose, but it is a part of the difference.
- Under these checks Impaws gives every object its own block of memory, so that AddressSanitizer sees when one runs into the next. Without that, the comparison would be too kind to Impaws.
- Earlier runs of this found problems in Impaws too: a crash, five places with undefined behavior, small FBX files that made it ask for up to 2.9 GB, and FBX files that took too long or never came to an end. They are fixed, and the numbers are from after that.
- Not finding an error does not prove that there is none. After 1.0.0 we found one more memory error by reading the code, in the import of some FBX files, which neither the broken files nor the fuzzing had found. It is fixed in 1.0.1.
- We made this comparison, and Impaws is our library. That is why everything needed to check it is here.

We publish only counts for assimp, not the files or the places.

## Doing it again

On Linux, with Clang 21 or newer, CMake, Ninja, Python 3.10 or newer and strace. From the folder of Impaws:

```bash
git clone --branch v6.0.6 https://github.com/assimp/assimp.git out/assimp
cmake -S tests/security -B out/sec-impaws -G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
cmake -S tests/security -B out/sec-assimp -G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DLIBRARY=assimp -DASSIMP_DIR=$PWD/out/assimp
cmake --build out/sec-impaws
cmake --build out/sec-assimp
LIBRARIES="impaws=out/sec-impaws=. assimp=out/sec-assimp=out/assimp"
python3 tests/security/compare.py $LIBRARIES --assimp out/assimp
python3 tests/security/outside.py $LIBRARIES
python3 tests/security/fuzz.py $LIBRARIES --assimp out/assimp --seconds 3600
EVERYTHING=1 python3 tests/security/fuzz.py impaws=out/sec-impaws=. --assimp out/assimp --seconds 3600
```

The first takes a few minutes, the second a few seconds, the third an hour with ten cores, and the fourth an hour with five. We gave the fourth a folder with compressed glTF files and images to start from too, with `--models`: small ones from the [glTF sample assets](https://github.com/KhronosGroup/glTF-Sample-Assets), Wuffs and Basis Universal. `llvm-symbolizer` has to be in the path, or errors have no places.
