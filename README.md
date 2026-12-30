<div align="center">

# Suma

**Simple to read. Strict where it matters.**

A small, statically typed programming language, written from scratch in C.

![Version](https://img.shields.io/badge/version-0.4.0-blue)
![Language](https://img.shields.io/badge/written%20in-C11-555555)
![Dependencies](https://img.shields.io/badge/dependencies-none-brightgreen)

[Quick Start](#quick-start) · [Language Tour](#language-tour) · [How It Works](#how-it-works) · [Roadmap](#roadmap)

</div>

---

```suma
fn fib(n: int): int {
    if (n < 2) { return n; }
    return fib(n - 1) + fib(n - 2);
}

let name = "World";
print("Hello, " + name + "!");
print("fib(20) =", fib(20));
```

```text
Hello, World!
fib(20) = 6765
```

## Why Suma?

| | |
|---|---|
| **Familiar** | C and JavaScript style syntax |
| **Safe** | Type errors are reported before your program runs |
| **Concise** | Variable types are inferred |
| **Automatic memory** | Built-in mark-and-sweep garbage collector |
| **Lightweight** | A few small C files, no external libraries |

## Quick Start

**Windows (64-bit release zip):** extract it, then double-click `run.bat`, or drag your `.suma` file onto it.

**Linux / macOS:**

```bash
make
./suma examples/hello.suma
```

**Windows, from source (MinGW-w64):**

```powershell
gcc -std=c11 -O2 -static (Get-ChildItem src/*.c).FullName -o suma.exe
./suma.exe examples/hello.suma
```

## Language Tour

### Variables

```suma
let count = 10;            // inferred as int
let ratio: float = 2.5;    // explicit type
const lang = "Suma";       // cannot be reassigned
```

### Types

`int` (64-bit) · `float` · `bool` · `string` · `void`

There are no implicit conversions. Use `int()`, `float()` or `str()`.

### Control Flow

```suma
for (let i = 1; i <= 5; i += 1) {
    if (i % 2 == 0) { print(i, "is even"); }
    else { print(i, "is odd"); }
}

let n = 3;
while (n > 0) { n -= 1; }
```

`break` and `continue` work as you would expect.

### Functions

```suma
fn greet(who: string): string {
    return "Hello, " + who;
}
print(greet("Suma"));
```

Parameters are typed. A function without a return type returns nothing (`void`). Functions are declared at the top level and can use globals declared above them.

### Built-ins

| Function | Description |
|---|---|
| `print(a, b, ...)` | Print values separated by spaces |
| `str(x)` | Convert to string |
| `int(x)` / `float(x)` | Convert a number or numeric string |
| `len(s)` | Number of Unicode code points |
| `clock()` | CPU time in seconds |

### Helpful Errors

```suma
let total = 1 + "2";
```

```text
[line 1] error: type mismatch: int and string (convert with int(), float() or str())
```

### Arrays

```suma
let nums = [3, 1, 2];
let names: [string] = [];
nums.push(10);
nums[0] += 5;

for (n in nums) { print(n); }
for (i in range(0, 3)) { print(i); }
```

Arrays are references: assigning one to another variable does not copy it. `const` prevents rebinding, not changing elements.

### Structs and Methods

```suma
struct Account { owner: string, balance: int }

fn Account.deposit(self, amount: int) { self.balance += amount; }

let acc = Account { owner: "Sara", balance: 100 };
acc.deposit(50);
print(acc);
```

All fields must be given when a struct is created. Structs are references, and `==` compares identity.

### Maps

```suma
let ages = {"Sara": 30};
ages["Ali"] = 25;
if (ages.has("Sara")) { print(ages["Sara"]); }
for (name in ages) { print(name, ages[name]); }
```

Keys are `int` or `string`. Entries keep their insertion order.

### Imports

```text
import "lib/geometry.suma";
```

Paths are relative to the importing file, and each file is loaded once.

### Standard Library

| Area | Functions |
|---|---|
| Math | `sqrt` `pow` `floor` `ceil` `abs` `min` `max` `random` |
| Strings | `substr` `find` `split` `join` `upper` `lower` `trim` `replace` `chr` `ord` |
| Collections | `push` `pop` `sort` `range` `has` `keys` `remove` `len` |
| System | `input` `args` `read_file` `write_file` `clock` `exit` `assert` |

`upper` and `lower` change ASCII letters only.

## How It Works

```text
source → Lexer → Parser → Type Checker → Bytecode Compiler → Virtual Machine
```

| File | Role |
|---|---|
| `src/lexer.c` | Splits source code into tokens |
| `src/parser.c` | Builds the syntax tree |
| `src/checker.c` | Resolves names and checks types |
| `src/compiler.c` | Generates bytecode |
| `src/vm.c` | Executes bytecode and manages memory |

## Roadmap

- [x] **0.1** Core language, type checker, VM, garbage collector
- [x] **0.2** Arrays, maps, `for in`
- [x] **0.3** Structs and methods
- [x] **0.4** Modules and standard library
- [ ] **0.5** Closures and generics
- [ ] **Later** REPL, optimizer, JIT

---

<div align="center">

Suma is in early development. Expect changes before 1.0.

</div>
