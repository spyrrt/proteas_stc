# Static

- Static round-robin scheduler for dynamic linear pipelines
- like LBPP, every thread runs whole iterations, given in round-robin order
- a dependent stage waits until the previous iteration has finished it
- the stages can be decided while the loop runs, with stage pragmas inside an
  `if` or a loop of the body
- stage pragmas: `dependent` and `independent`. Stage 0, the loop condition, is
  always dependent.
- - a stage pragma can have an argument, a private variable with the number of
    the stage: `dependent(stage)`. Without it the number of the stage goes up
    by one.
- no extra clauses

## What is generated for each loop

- The two data structs. The private data is not allocated in the generated
  functions: the runtime allocates it, so `staticsched_initialize` gets the
  size of the private struct.
- `loop_N_func`: the function every thread runs when the chunk size is 1.
  The loop body is printed as it is, and every stage pragma is replaced by the
  code that starts the next stage, wherever it is.
- `loop_N_chunked_func`: the same, but for a chunk of iterations at a time.
  The iterations of a chunk can be at different stages, so the function is a
  state machine: a `switch` on the stage pragma the current iteration stopped
  at, and `goto` labels. Every stage pragma is a point the function can jump
  back to, also inside an `if` or a loop of the body.
- - the stage pragmas are numbered in file order, 1 is the loop condition
- - `chunked_stage_S_N` is right after pragma S, `chunked_proceed_stage_S_N`
    waits before it. Only dependent stages have a proceed label.
- In place of the original loop: the same as LBPP, but with
  `staticsched_initialize` (number of threads, chunk size, the two functions,
  the size of the private struct and of the shared struct) and
  `staticsched_release_memory`. There are no tokens, so the number of
  sequential stages is not passed.
