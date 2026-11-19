# URTS

- Unified Runtime System
- like PSDSWP, every stage has its own threads and the iterations move from
  stage to stage, but through one shared buffer instead of queues
- a sequential stage has one thread, a parallel stage has `num_threads`
  threads
- stage pragmas: `sequential` and `parallel`
- extra clause: `buffer_size(...)`, the number of slots in the buffer

## What is generated for each loop

- The two data structs. The private data is not allocated in the generated
  functions: the runtime allocates it for every slot, so `urts_initialize`
  gets the size of the private struct.
- `loop_N_funcS`, one for every stage S: the function the threads of that
  stage run when the chunk size is 1. `func0` evaluates the loop condition.
  A parallel stage reads its tasks with `urts_buffer_read_atomic`, and the
  last stage releases the slot instead of passing the task on.
- `loop_N_chunked_funcS`: the same, but a task holds a chunk of iterations.
- In place of the original loop: the same as PSDSWP, but without `pattern`,
  with `urts_initialize` (the buffer size instead of the queue size, and also
  the size of the private struct) and `urts_release_memory`.

## Checks

- `buffer_size(...)` must be given.
- `num_threads(...)` can't use a local variable of the function. It is also
  copied into `local_threads`, which is declared at the start of the function,
  before the local variables, so the output would not compile.

If one of them fails, no code is generated and the loop is left unchanged.
