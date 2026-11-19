# proteas_stc

- `num_threads(...)`: how many threads run the loop
- `chunk_size(...)`: how many iterations a thread takes at a time
- `shared(...)`: variables that all threads use together
- `private(...)`: variables of which every thread needs its own copy

## Assumptions about the pragmas

- Every pragma has the form `#pragma proteas <technique> <clause> <clause> ...`.
- Only the `lbpp`, `static`, `psdswp`, `urts` and `pipelight` techniques are
  transformed.
- The loop is a `while` loop. For any other loop with proteas pragmas it prints
  a warning that no while loop was found, and the loop is left unchanged.
- The loop pragmas (`num_threads`, `chunk_size`, `shared`, `private`) are on the
  lines directly above the `while`, in the same file. They can be on one line or
  on several lines.
- - there can't be a blank line or a comment between them and the loop, otherwise
    it prints the same warning and the loop is treated as an ordinary loop.
- The technique is taken from the first pragma above the loop.
- The loop body is a `{ }` block.
- The statements before the first stage pragma belong to stage 0 together with
  the loop condition. Stage 0 is always sequential/dependent.
- `num_threads(...)` and `chunk_size(...)` are copied into the generated code as
  they are written, so they can be numbers, variables, macros or expressions,
  also with parentheses and commas like `MIN(a, b)`.
- - they are copied into the `..._initialize` call of the technique, which
    goes where the loop was, so every variable that can be used at the loop can
    be used in them
- - except for `psdswp` and `urts`: there `num_threads(...)` is also copied
    into `local_threads`, so it can't use a local variable of the function.
    Otherwise it prints an error.
- - they are evaluated once, before the loop starts
- `shared(...)` and `private(...)` contain only variable names. A variable can't
  be in both.
- Every local variable or parameter of the function that the loop uses is
  listed in `shared` or `private`. Global variables and macros don't need to be
  listed.
- Unknown clause names print a warning and are ignored. This also means that a
  misspelled stage keyword doesn't start a new stage.
- Proteas loops are not nested inside each other, and a proteas loop is directly
  in the function body, not inside another statement such as an `if`.
- The stage pragmas are directly in the loop body. For `static` they can be
  anywhere in the loop body.
- - for `static` a stage pragma can have an argument, a private variable with
    the number of the stage: `dependent(stage)`
- The loop body doesn't leave the loop with `break`, `continue`, `return` or
  `goto`. A `break` or `continue` inside a loop or `switch` of the body, and a
  `goto` to a label inside the loop body, are fine.
- - the original compiler copies this `break`, but then the generated code
    hangs or gives a wrong result.
- A variable that is used in more than one stage is declared before the loop
  and listed in `private(...)`.
- `#define` lines are outside functions.
- The loops are numbered (`loop_N_...`) in the order the original compiler
  applies the transformations: pipelite, static, pipelight, lbpp, psdswp, urts.
- - the loops of one technique are numbered in file order (the example files
    have only one loop per technique, so this can't be checked yet)
- - every loop of a known technique takes a number, even if it is not
    transformed (not supported yet, or it has an error)

## Checks

For every `#pragma proteas` line, the tool checks:

1. Every clause name of a technique is known. Otherwise it prints a warning
  and ignores the clause.
2. The pragma is directly above a `while` loop or inside one. Otherwise it
  prints a warning that no while loop was found and ignores the pragma.

For every `while` loop with proteas pragmas directly above it, the tool checks:

1. The technique is one of the six Proteas techniques. Otherwise it prints a
  warning that the technique is unknown and leaves the loop unchanged.
2. The loop is directly in the function body. Otherwise it prints an error.
3. The technique is `lbpp`, `static`, `psdswp`, `urts` or `pipelight`.
  Otherwise it prints a warning that it is not supported and leaves the loop
  unchanged.
4. Every name in `shared(...)` and `private(...)` is a variable that the loop
  uses. Otherwise it prints an error.
5. No variable is in both `shared(...)` and `private(...)`. Otherwise it prints
  an error.
6. `num_threads(...)` is given. Otherwise it prints an error.
7. `chunk_size(...)` is given. Otherwise it prints an error.
8. The loop body is a `{ }` block. Otherwise it prints an error.
9. There is no stage pragma inside an `if` or a loop of the body (not for
  `static`). Otherwise it prints an error.
10. There is no `break`, `continue`, `return` or `goto` that leaves the loop.
  Otherwise it prints an error.
11. No variable declared in one stage is used in another stage. Otherwise it
  prints an error.
12. `queue_size(...)` is given (only `psdswp`). Otherwise it prints an error.
13. `buffer_size(...)` is given (only `urts`). Otherwise it prints an error.
14. The loop has at least one stage pragma (only `psdswp`). Otherwise it prints
  an error.
15. `num_threads(...)` doesn't use a local variable of the function (only
  `psdswp` and `urts`). Otherwise it prints an error.

If 2 or any of 4-15 fails, no code is generated for that loop and it is left
unchanged. The other loops of the file are still transformed. The messages look
like `input.c:11: error: ...` and `input.c:24: warning: ...`.

For the preprocessor lines of the file, the tool checks:

1. There is no `#if`, `#ifdef` or `#ifndef`. Otherwise it prints a warning that
  they are not copied to the output.

## Output

The output is the whole input file printed again in the style of the original
compiler, so that `diff` with the expected output prints nothing:

- at the top: the CPU affinity block and the headers that the generated code
  needs (`proteas_rts.h`, the technique header, ...) if the file doesn't
  include them already, then the file's own `#include` lines
- then every `#define`, declaration and function of the file, in file order.
  `#define` lines and declarations are copied as they are written, functions
  are printed again.
- the generated structs and functions of a loop go above its function
- the statements of the user are printed in the style of the original
  compiler: every `if`, `else`, `switch`, `case`, `while`, `for` and `do` gets
  a `{ }` block, and expressions get the same spaces as in the original.
  Macros such as `assert(...)` stay as written.
- - the example files have no `do ... while` in the user's code, so it is
    printed like the ones the original compiler generates (`do`, the block,
    `while (...);`)
- comments, `#if`, `#ifdef` and `#ifndef` are not copied.

Known differences from the expected output:

- after the local declarations at the start of a function, the expected
  output sometimes has a line with only a tab where the tool prints an empty
  line or nothing. Only `diff` shows it.
- pbzip2 leaves the loop with `break` in stage 0. The tool prints an error
  and leaves these loops unchanged. The original compiler transforms them.

## Techniques

| Technique | Status | Details |
| --- | --- | --- |
| LBPP | done | [docs/lbpp.md](docs/lbpp.md) |
| Static | done | [docs/static.md](docs/static.md) |
| PSDSWP | done | [docs/psdswp.md](docs/psdswp.md) |
| URTS | done | [docs/urts.md](docs/urts.md) |
| Pipelight | done | [docs/pipelight.md](docs/pipelight.md) |
| Pipelite | not yet | |

## Source files

How the code works, file by file: [docs/code.md](docs/code.md)
