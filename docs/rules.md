# Rules, checks and output

What the tool expects from the input, what it checks, and how it prints the
output. The pragmas themselves are described in the [README](../README.md).

## Assumptions about the pragmas

- Every pragma has the form `#pragma proteas <technique> <clause> <clause> ...`.
- The loop is a `while` loop. For any other loop with proteas pragmas it prints
  a warning that no while loop was found, and the loop is left unchanged.
- The loop pragmas (`num_threads`, `chunk_size`, `shared`, `private`) are on the
  lines directly above the `while`, in the same file. They can be on one line or
  on several lines.
- - there can't be a blank line or a comment between them and the loop, otherwise
    it prints the same warning and the loop is treated as an ordinary loop.
- The technique is taken from the first pragma above the loop.
- The loop body is a `{ }` block.
- Stage 0 runs the loop condition and the statements before the first stage
  pragma. It is always sequential/dependent.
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
- - if they are not given, `chunk_size` is 1 and `num_threads` gives as many
    threads as there are cores (`sysconf(_SC_NPROCESSORS_ONLN)`):
- - - `lbpp`, `static`, `pipelite`: every thread runs whole iterations, so it
      is the number of cores
- - - `psdswp`, `urts`, `pipelight`: every sequential stage has one thread, so
      every parallel stage gets what is left divided by the parallel stages,
      at least 1. Without parallel stages it is 1.
- `shared(...)` and `private(...)` contain only variable names. A variable can't
  be in both.
- Every local variable or parameter of the function that the loop uses is
  listed in `shared` or `private`. Global variables, macros and variables
  declared inside the loop don't need to be listed.
- Unknown clause names print a warning and are ignored. This also means that a
  misspelled stage keyword doesn't start a new stage.
- - a stage pragma with a misspelled technique (`#pragma proteas lbp
    sequential`) belongs to another technique, so it is an error
- Proteas loops are not nested inside each other, and a proteas loop is directly
  in the function body, not inside another statement such as an `if`.
- - a `while` inside a proteas loop is a normal loop, even when a stage pragma
    is right above it (a stage that starts with a loop)
- The stage pragmas are directly in the loop body, and every one of them has a
  statement after it.
- - for `static` and `pipelite` they can be anywhere in the loop body, also
    right before a statement without `{ }`, after `case` or after a label, and
    a stage pragma can have an argument, a private variable with the number of
    the stage.
- The loop body doesn't leave the loop with `break`, `continue`, `return` or
  `goto`. A `break` or `continue` inside a loop or `switch` of the body, and a
  `goto` to a label inside the loop body, are fine.
- A variable that is used in more than one stage is declared before the loop
  and listed in `private(...)`.
- `#define` lines are outside functions.
- The loops are numbered (`loop_N_...`) by technique, in this order: pipelite,
  static, pipelight, lbpp, psdswp, urts.
- - the loops of one technique are numbered in file order
- - every loop of a known technique takes a number, even if it is not
    transformed

## Checks

For every `#pragma proteas` line, the tool checks:

1. Every clause name of a technique is known. Otherwise it prints a warning
  and ignores the clause.
2. The pragma is directly above a `while` loop or inside one. Otherwise it
  prints a warning that no while loop was found and ignores the pragma.
3. Every `(` of a clause is closed with a `)`. Otherwise it prints a warning
  and the rest of the line is read as the argument of that clause.

For every `while` loop with proteas pragmas directly above it, the tool checks:

1. The technique is one of the six Proteas techniques. Otherwise it prints a
  warning that the technique is unknown and leaves the loop unchanged.

Then the checks below. Each one prints an error for every problem it finds.

The place of the loop:

1. The loop is directly in the function body.

The clauses:

1. The clause of the technique is given: `queue_size(...)` for `psdswp`,
  `buffer_size(...)` for `urts`, `throttling(...)` for `pipelite`.
2. `num_threads(...)` doesn't use a local variable of the function (only
  `psdswp` and `urts`).

The variables:

1. Every name in `shared(...)` and `private(...)` is a variable that the loop
  uses. Otherwise it prints a warning and ignores the name.
2. No variable is in both `shared(...)` and `private(...)`.
3. Every local variable or parameter that the loop uses is in `shared(...)` or
  `private(...)`.
4. No variable declared in one stage is used in another stage.

The loop body:

 1. The loop body is a `{ }` block. If not, the other checks of the body are
  skipped.
 2. No `break`, `continue`, `return` or `goto` leaves the loop.
 3. There is no pragma of another technique inside the loop.
 4. The loop has at least one stage pragma.
 5. No stage pragma is inside an `if` or a loop of the body (not for `static`
  and `pipelite`).
 6. Every stage pragma has a statement after it (not for `static` and
  `pipelite`).
 7. No stage pragma has an argument (not for `static` and `pipelite`).

If any of these checks fails, no code is generated for that loop and it is left
unchanged. All the errors of the loop are printed, group by group. The other
loops of the file are still transformed. The messages look like
`input.c:11: error: ...` and `input.c:24: warning: ...`.

For the preprocessor lines of the file, the tool checks:

1. There is no `#if`, `#ifdef` or `#ifndef`. Otherwise it prints a warning that
  they are not copied to the output.

## Output

The output is the whole input file printed again:

- at the top: the CPU affinity block and the headers that the generated code
  needs (`proteas_rts.h`, the technique header, ...) if the file doesn't
  include them already, then the file's own `#include` lines
- then every `#define`, declaration and function of the file, in file order.
  `#define` lines and declarations are copied as they are written, functions
  are printed again.
- the generated structs and functions of a loop go above its function
- the statements of the user are printed again in one style: every `if`,
  `else`, `switch`, `case`, `while`, `for` and `do` gets a `{ }` block, and
  expressions get a space around binary operators, after a comma and after a
  cast, and none right inside parentheses. Macros such as
  `assert(...)` stay as written.
- - a `do ... while` is printed as `do`, the block, `while (...);`
- comments, `#if`, `#ifdef` and `#ifndef` are not copied.
