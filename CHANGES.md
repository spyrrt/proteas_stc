# Changes

What changed since the last version. The details are in README.md.

## Pragma arguments

- An argument can have parentheses and commas, like `num_threads(MIN(a, b))`.
  Before, it was cut at the first comma.
- Spaces inside an argument are kept: `chunk_size(N * M + X)` stays the same
  and doesn't become `N*M+X`.
- `num_threads` and `chunk_size` are only used in the `lbpp_initialize` call,
  where the loop was, so the variables in them don't need to be passed to any
  other function.

## New checks

- Warning for a pragma that is not directly above a `while` loop or inside one
  (`for` and `do` loops, a blank line or a comment between the pragmas and the
  `while`). The pragma is ignored.
- Warning for an unknown clause name in an `lbpp` pragma, like a misspelled
  `paralel`. The clause is ignored.
- Error for a variable that is in both `shared(...)` and `private(...)`. No code
  is generated for that loop.
- Warning for an unknown technique, like a misspelled `lpbb`. The loop is left
  unchanged.
- Error for a proteas loop that is not directly in the function body (for
  example inside an `if`). No code is generated for that loop.
- Warning for `#if`, `#ifdef` and `#ifndef` lines, because they are not copied
  to the output.

## Generated code

- The loops are numbered in the order the original compiler applies the
  transformations (pipelite, static, pipelight, lbpp, psdswp, urts), starting
  from 0. A loop that is not transformed still takes a number. Now the LBPP loop
  of `proteas-linear-pipeline.c` is `loop_3`, like in the expected output.
  Before, the loops were numbered in file order starting from 1.
- The types in the structs are written `* const`, like the original compiler,
  instead of `*const`.
- No blank line after the last stage in `loop_N_func` and
  `loop_N_chunked_func`.

## Output

- The whole input file is printed again in the style of the original compiler,
  not only the loops.
- Not in the example file, so the style is a guess: `else if`, and `while`,
  `for`, `do` in the user's code (copied as written for now).
