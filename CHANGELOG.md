# Changelog

All notable changes to Suma are documented here.
The format follows [Keep a Changelog](https://keepachangelog.com/) and the project uses [Semantic Versioning](https://semver.org/).

## [0.4.0] - 2026-12-30

### Added
- Maps: `{string: int}` and `{int: T}` with literals, indexing, `has`, `keys`, `remove`, `for in`.
- `import "file.suma";` for splitting programs into files.
- Standard library: math, random numbers, strings, sorting, files, `input`, `args`, `exit`, `assert`.
- Runtime and compile errors name the imported file.

### Changed
- A user function may now have the same name as a built-in and takes priority over it.

## [0.3.0] - 2026-12-30

### Added
- Structs: `struct Name { field: type }`, struct literals, field access and assignment.
- Methods: `fn Name.method(self, ...)`, called as `value.method(...)`.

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
