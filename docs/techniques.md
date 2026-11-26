# Techniques

How each technique runs a loop, and what the tool generates for it. The
pragmas and clauses are in the [README](../README.md), the checks in
[rules.md](rules.md).

## What every technique generates

- `struct loop_N_shared_data_t`: one for all threads, with a pointer to every
  shared variable. The code uses it through the pointer `sd`.
- `struct loop_N_private_data_t`: a copy of every private variable for the
  iteration that a thread runs. The code uses it through the pointer `pd`.
  Where it is allocated depends on the technique.
- The functions the threads run: a plain one for a chunk size of 1, and a
  chunked one (`..._chunked_func`) for a chunk of iterations at a time. The
  runtime picks one of them when the loop starts.
- In place of the loop: the setup code. It calls `<runtime>_initialize` with
  the number of threads, the chunk size and the functions, fills in the shared
  data struct with the addresses of the shared variables, starts the threads,
  waits for them and frees the memory with `<runtime>_release_memory`.
- `N` is the number of the loop in the file, `S` the number of a stage and `G`
  the number of a group.

## LBPP

- Load Balanced Pipeline Parallelism
- every thread runs whole iterations, given in round-robin order
- a sequential stage runs in iteration order: a thread waits for the token of
  the stage, which is passed from thread to thread
- stage pragmas: `sequential` and `parallel`

Generated:

- `loop_N_func` and `loop_N_chunked_func`, which every thread runs. A thread
  allocates its private data once and uses it for all its iterations (one for
  every iteration of the chunk in the chunked function).
- In the setup code, `lbpp_initialize` also gets the number of tokens, one for
  every sequential stage.

## Static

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

Generated:

- The private data is allocated by the runtime, so `staticsched_initialize`
  gets the size of the private struct. There are no tokens.
- `loop_N_func`: the loop body is printed as it is, and every stage pragma is
  replaced by the code that starts the next stage, wherever it is.
- `loop_N_chunked_func`: the iterations of a chunk can be at different stages,
  so the function is a state machine: a `switch` on the stage pragma the
  current iteration stopped at, and `goto` labels. Every stage pragma is a
  point the function can jump back to, also inside an `if` or a loop of the
  body.
- - the stage pragmas are numbered in file order, 1 is the loop condition
- - `chunked_stage_S_N` is right after pragma S, `chunked_proceed_stage_S_N`
    waits before it. Only dependent stages have a proceed label.

## PSDSWP

- Parallel-Stage Decoupled Software Pipelining
- every stage has its own threads, and the iterations move from stage to stage
  through queues. A thread always runs the same stage.
- a sequential stage has one thread, a parallel stage has `num_threads`
  threads
- stage pragmas: `sequential` and `parallel`
- extra clause: `queue_size(...)`, the size of the queues

Generated:

- The first stage allocates the private data of every iteration (`task->pd`)
  and the last stage frees it.
- `loop_N_funcS` and `loop_N_chunked_funcS`, one pair for every stage S.
  `func0` evaluates the loop condition.
- In the setup code: `pattern` (1 for a sequential stage, 0 for a parallel
  one), `local_threads` (the number of threads of every stage) and the list of
  all the functions (`executed_func[stages][2]`). `psdswp_initialize` gets the
  total number of threads (`1 + 1 + num_threads + 1` for S S P S), the queue
  size and these lists.
- - in the total, `num_threads(...)` is put in parentheses if it is not just a
    name or a number, otherwise an expression such as `n > 2 ? 2 : n` would be
    read wrongly (`1 + n > 2 ? ...`)
- - `local_threads` is declared at the start of the function, before its local
    variables, so `num_threads(...)` can't use one of them
- Two parallel stages in a row: thread 0 of the first stage passes its tasks
  only to thread 0 of the second stage, thread 1 only to thread 1, ...
  The runtime doesn't create queues for the second stage, so the setup code
  creates them.

## URTS

- Unified Runtime System
- like PSDSWP, every stage has its own threads and the iterations move from
  stage to stage, but through one shared buffer instead of queues
- a sequential stage has one thread, a parallel stage has `num_threads`
  threads
- stage pragmas: `sequential` and `parallel`
- extra clause: `buffer_size(...)`, the number of slots in the buffer

Generated:

- The private data is allocated by the runtime for every slot, so
  `urts_initialize` gets the size of the private struct.
- `loop_N_funcS` and `loop_N_chunked_funcS`, one pair for every stage S.
  `func0` evaluates the loop condition. A parallel stage reads its tasks with
  `urts_buffer_read_atomic`, and the last stage releases the slot instead of
  passing the task on.
- The setup code is the same as PSDSWP's, without `pattern`, and with the
  buffer size instead of the queue size.

## Pipelight

- like LBPP, the threads run whole iterations, but the stages are split into
  groups, and every group has its own threads (a hybrid of LBPP and PSDSWP)
- a new group starts at a sequential stage that comes after a parallel stage.
  A parallel stage at the end doesn't start a new group.
- - S S P S: `S S P` | `S`, S P S: `S P` | `S`
- - S P S S P S S: `S P` | `S S P` | `S S`
- a group has one thread for every sequential stage and `num_threads` threads
  for every parallel stage
- every iteration gets a ticket (its number). A sequential stage runs the
  iterations in the order of their tickets.
- between two groups there is a list that gives the iterations to the next
  group in the order of their tickets
- stage pragmas: `sequential` and `parallel`

Generated:

- The first group allocates the private data of every iteration (`task->pd`)
  and the last group frees it.
- `loop_N_funcG` and `loop_N_chunked_funcG`, one pair for every group G.
- - `func0` evaluates the loop condition and runs the stages of the first
    group, like LBPP, with a ticket instead of a token. At the end it puts
    the task in the list of the next group.
- - the other groups take the tasks from the list of the group before, run
    their stages and put the task in their own list, or free it in the last
    group
- - in the chunked functions a task holds a chunk of iterations, and every
    stage runs for all of them in a `for` loop
- In the setup code: `decoupled_local_threads` (the number of threads of every
  group) and the list of all the functions (`executed_func[groups][2]`).
  `pipelight_initialize` gets the total number of threads, the number of
  sequential stages and the number of groups.

## Pipelite

- like Static, every thread runs whole iterations, and the stages can be
  decided while the loop runs
- a dependent stage that can't run yet doesn't wait: the iteration (tasklet)
  is suspended and the thread takes another one. The iteration goes on later
  from the same stage pragma.
- stage pragmas: `dependent` and `independent`, anywhere in the loop body and
  with an argument, as in Static
- extra clause: `throttling(...)`, given to `pipelite_initialize`

Generated:

- The runtime allocates the private data, as in Static.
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
- In the setup code, `pipelite_initialize` gets the throttling value after the
  chunk size, and the size of the private struct.
