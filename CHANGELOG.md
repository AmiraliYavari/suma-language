# Changelog

All notable changes to Suma are documented here.
The format follows [Keep a Changelog](https://keepachangelog.com/) and the project uses [Semantic Versioning](https://semver.org/).

## [0.2.0] - 2026-12-30

### Added
- Arrays: types like `[int]` and `[[string]]`, literals, indexing and element assignment.
- `for (x in array)` loops.
- Built-ins `push`, `pop`, `range`; `len` now works on arrays.
- Method-call syntax: `a.push(1)` is the same as `push(a, 1)`.

## [0.1.0] - 2026-12-30

### Added
- Lexer, parser, static type checker with type inference, bytecode compiler and stack VM, written in C11.
- Types `int`, `float`, `bool`, `string`, `void`.
- Variables, constants, functions, recursion, `if`, `while`, `for`, `break`, `continue`.
- Built-ins `print`, `str`, `int`, `float`, `len`, `clock`.
- Mark-and-sweep garbage collector.
- Test suite, CI on Linux, macOS and Windows, and automated releases.
