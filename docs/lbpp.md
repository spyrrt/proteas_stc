# LBPP

- Load Balanced Pipeline Parallelism
- every iteration of the loop goes through the same stages in the same order
- gives whole iterations to threads in round-robin order
- one token per sequential stage
- - only the thread that holds the token of a stage may run that stage
- - when it has finished, it passes the token to the next thread which holds
    the next iteration

In the runtime library:

- `lbpp_token_synchronization_acquire(..., stage, thread)` waits until the
  token of that stage belongs to this thread
- `lbpp_token_synchronization_release(..., stage)` passes the token on to
  the next thread: `owner = (owner + 1) % num_threads`

In the loop condition: when a thread finds that the condition is
false, it sets a shared flag (`lbpp->loop_condition`) to 0 and all threads stop.

## Private and shared data

- `struct loop_N_private_data_t`: one per thread, holds a copy of every
  private variable. The code uses it through the pointer `pd`.
- `struct loop_N_shared_data_t`: one for all threads, holds a pointer to
  every shared variable. The code uses it through the pointer `sd`.

## What is generated for each loop

- The two data structs.
- `loop_N_func`: the function every thread runs when the chunk size is 1.
  It repeats: take token 0, evaluate the loop condition and run the statements
  written before the first stage pragma, release token 0, then run the stages
  of the body, taking and releasing the token of each sequential stage.
- `loop_N_chunked_func`: the same, but for a chunk of iterations at a time.
- In place of the original loop: initialize the runtime, call
  `lbpp_initialize` with the number of threads, the chunk size, the number
  of tokens (sequential stages) and the two functions, fill in the shared
  data struct, start the threads, wait for them to finish and free the
  memory. `lbpp_initialize` chooses `loop_N_func` if the chunk size is 1
  and `loop_N_chunked_func` otherwise.
