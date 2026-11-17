# PSDSWP

- Parallel-Stage Decoupled Software Pipelining
- every stage has its own threads, and the iterations move from stage to stage
  through queues. A thread always runs the same stage.
- a sequential stage has one thread, a parallel stage has `num_threads`
  threads
- stage pragmas: `sequential` and `parallel`
- extra clause: `queue_size(...)`, the size of the queues

## What is generated for each loop

- The two data structs. The first stage allocates the private data of every
  iteration (`task->pd`) and the last stage frees it.
- `loop_N_funcS`, one for every stage S: the function the threads of that
  stage run when the chunk size is 1. `func0` evaluates the loop condition.
- `loop_N_chunked_funcS`: the same, but a task holds a chunk of iterations.
- In place of the original loop: `pattern` (1 for a sequential stage, 0 for a
  parallel one), `local_threads` (the number of threads of every stage), the
  list of all the functions (`executed_func[stages][2]`), and
  `psdswp_initialize` with the total number of threads
  (`1 + 1 + num_threads + 1` for dedup), the chunk size, the queue size and
  these lists. Then the shared data struct is filled in, the threads are
  started and joined, and `psdswp_release_memory` frees the memory.
- - in the total number of threads, `num_threads(...)` is put in parentheses if
    it is not just a name or a number, otherwise an expression such as
    `n > 2 ? 2 : n` would be read wrongly (`1 + n > 2 ? ...`)
- Two parallel stages in a row: thread 0 of the first stage passes its tasks
  only to thread 0 of the second stage, thread 1 only to thread 1, ...
  The runtime doesn't create queues for the second stage, so the setup code
  creates them. The example files don't have this case, so this code is our
  own.

## Checks

- `queue_size(...)` must be given.
- The loop must have at least one stage pragma. With only the loop condition,
  `func0` would pass every task to a queue that the runtime does not create,
  and the program would crash.
- `num_threads(...)` can't use a local variable of the function. It is also
  copied into `local_threads`, which is declared at the start of the function,
  before the local variables, so the output would not compile.

If one of them fails, no code is generated and the loop is left unchanged.

## Things to know

- Two sequential stages run in different threads at the same time, so the
  output of two different stages can be mixed: the first stage can print for
  iteration 5 before the second stage prints for iteration 4.
