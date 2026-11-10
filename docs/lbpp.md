# LBPP

- Load Balanced Pipeline Parallelism
- every thread runs whole iterations, given in round-robin order
- a sequential stage runs in iteration order: a thread waits for the token of
  the stage, which is passed from thread to thread
- stage pragmas: `sequential` and `parallel`
- no extra clauses

## What is generated for each loop

- `struct loop_N_private_data_t`: one per thread, holds a copy of every
  private variable. The code uses it through the pointer `pd`.
- `struct loop_N_shared_data_t`: one for all threads, holds a pointer to
  every shared variable. The code uses it through the pointer `sd`.
- `loop_N_func`: the function every thread runs when the chunk size is 1.
- `loop_N_chunked_func`: the same, but for a chunk of iterations at a time.
- In place of the original loop: `lbpp_initialize` with the number of
  threads, the chunk size, the number of tokens (sequential stages) and the
  two functions. Then the shared data struct is filled in, the threads are
  started and joined, and the memory is freed. The runtime runs
  `loop_N_func` if the chunk size is 1 and `loop_N_chunked_func` otherwise.
