# Static

- Static round-robin scheduler for dynamic linear pipelines
- like LBPP, every thread runs whole iterations, given in round-robin order
- a dependent stage waits until the previous iteration has finished it
- the stages can be decided while the loop runs, with stage pragmas inside an
  `if` or a loop of the body. The tool doesn't support that yet.
- stage pragmas: `dependent` and `independent`. Stage 0, the loop condition, is
  always dependent.
- no extra clauses

## What is generated for each loop

- The two data structs. The private data is not allocated in the generated
  functions: the runtime allocates it, so `staticsched_initialize` gets the
  size of the private struct.
- `loop_N_func`: the function every thread runs when the chunk size is 1.
- `loop_N_chunked_func`: the same, but for a chunk of iterations at a time.
  The iterations of a chunk can be at different stages, so the function is a
  state machine: a `switch` on the stage of the current iteration and `goto`
  labels. `chunked_stage_S_N` starts stage S, `chunked_proceed_stage_S_N`
  waits before stage S. Only dependent stages have a proceed label.
- In place of the original loop: the same as LBPP, but with
  `staticsched_initialize` (number of threads, chunk size, the two functions,
  the size of the private struct and of the shared struct) and
  `staticsched_release_memory`. There are no tokens, so the number of
  sequential stages is not passed.
