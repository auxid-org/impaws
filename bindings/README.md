# Bindings

| Language | Where | How the data gets there |
| --- | --- | --- |
| C and C++17 | [`include/impaws`](../include/impaws) | Pointers into the scene |
| [Python](python/README.md) 3.10 and newer | `bindings/python` | Read-only `memoryview`s of the scene, without a copy |
| [Rust](rust/README.md) 1.85 and newer | `bindings/rust` | Slices that borrow the scene, without a copy |
| [JavaScript and TypeScript](js/README.md), in browsers and Node 20 and newer | `bindings/js` | Plain objects and typed arrays, copied out of WebAssembly |

Python, Rust and JavaScript have the same records with the same fields, only named as is usual in each. You cannot reach freed memory from any of them: Python keeps the scene alive as long as something of it is used, Rust checks that at compile time, and JavaScript has a copy.

They import models and read them. Processing, exporting and decoding images come when the library can do that.

None of them is on PyPI, crates.io or npm yet. Their READMEs show how to install them from this repository.

## Changing them

[`tools/bindings.py`](../tools/bindings.py) writes the records, enums and function declarations of all three from [`impaws.h`](../include/impaws/impaws.h). After a change of the header, run it:

```bash
python3 tools/bindings.py
```

[`tests/bindings.py`](../tests/bindings.py) imports about 900 models with all three and compares every value. Python and Rust have to be equal to the last bit, and JavaScript but for rounding.
