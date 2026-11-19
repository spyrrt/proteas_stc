# Pipelite

- like Static, every thread runs whole iterations, and the stages can be
  decided while the loop runs
- a dependent stage that can't run yet doesn't wait: the iteration (tasklet)
  is suspended and the thread takes another one. The iteration goes on later
  from the same stage pragma.
- stage pragmas: `dependent` and `independent`, anywhere in the loop body and
  with an argument, as in Static
- extra clause: `throttling(...)`, given to `pipelite_initialize`

## What is generated for each loop

- The two data structs. The runtime allocates the private data, as in Static.
- `loop_N_func`: Static's function, with these changes:
- - a dependent stage pragma saves its number in `stage_sign` and checks
    `pipelite_proceed`. If the stage can't run yet, it jumps to
    `suspend_tasklet_N`.
- - a `switch` on `stage_sign` jumps back to `proceed_stage_S_N` of the stage
    pragma where the iteration stopped. It is at the start of the function and
    in the suspend part, and it has a `case` only for the loop condition and
    the dependent stage pragmas.
- - the loop goes on while there are suspended iterations
    (`pipelite_suspended_tasklets`)
- `loop_N_chunked_func`: Static's chunked function, with the same changes.
  The labels start with `chunked_`.
- In place of the original loop: the same as Static, with
  `pipelite_initialize` (the throttling value after the chunk size) and
  `pipelite_release_memory`.

## Checks

- `throttling(...)` must be given.

If it fails, no code is generated and the loop is left unchanged.
