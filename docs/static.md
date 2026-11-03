# Static

- Static round-robin scheduler for dynamic linear pipelines
- The stages can be decided while the loop runs.
- - dependent: needs data from the same stage of the previous iteration
- - independent
- - the first stage, the loop condition, is always dependent
- Gives whole iterations to threads in round-robin order
- Every thread has one tasklet: the iteration it is running, its private data
  and its ticket (the number of the iteration)
- Before a dependent stage, a thread waits until the iteration before it
  has finished that stage

In the runtime library:

- `staticsched_get_tasklet(..., thread)` gives the thread its next iteration
  (ticket + num_threads) and sets its stage id back to 0
- `staticsched_proceed(..., stage, thread)` waits until the iteration before
  has finished that stage
- `staticsched_update_stage_id(..., stage, thread)` says that this iteration
  has finished that stage
- `staticsched_complete_tasklet(..., thread)` says that this iteration has
  finished all its stages
- `staticsched_terminate(..., thread)` is called when the loop condition is
  false. It saves the ticket where the loop ended, so the threads with later
  iterations stop waiting.

In the loop condition: a shared flag (`staticsched->loop_condition`) is set to
0 and all threads stop.

## Private and shared data (Static)

- `struct loop_N_private_data_t`
- `struct loop_N_shared_data_t`
- the private data is not allocated in the generated functions. The runtime
  allocates it for every tasklet (`tasklet->pd`), so `staticsched_initialize`
  gets the size of the private struct.

## What is generated for each loop (Static)

- The two data structs.
- `loop_N_func`: the function every thread runs when the chunk size is 1.
  It repeats until the loop condition is false (`do { ... } while`): get the
  tasklet, wait for stage 1 of the previous iteration, evaluate the loop
  condition, then run the stages of the body. Before every dependent stage it
  calls `staticsched_proceed`, after every stage it increases
  `next_stage_id` and calls `staticsched_update_stage_id`. At the end it calls
  `staticsched_complete_tasklet`. If the loop condition is false it calls
  `staticsched_terminate`.
- `loop_N_chunked_func`: the same, but a tasklet holds a chunk of iterations.
  Every stage runs for all the iterations of the chunk before the next stage.
  The iterations of a chunk can be at different stages, so the function is a
  state machine: a `switch` on the stage of the current iteration, and `goto`
  labels for every stage. `chunked_stage_S_N` starts stage S,
  `chunked_proceed_stage_S_N` waits before stage S. Only dependent stages
  have a proceed label.
- In place of the original loop: the same as LBPP, but with
  `staticsched_initialize` (number of threads, chunk size, the two functions,
  the size of the private struct and of the shared struct) and
  `staticsched_release_memory`. There are no tokens, so the number of
  sequential stages is not passed.
