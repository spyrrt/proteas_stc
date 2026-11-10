# PSDSWP

- Parallel-Stage Decoupled Software Pipelining
- every iteration of the loop goes through the same stages in the same order
- every stage has its own thread(s), and the iterations move from stage to
  stage. A thread always runs the same stage (LBPP and Static give whole
  iterations to threads instead).
- a sequential stage has one thread, a parallel stage has `num_threads`
  threads
- between two stages there are queues. An iteration is a task: its private data
  in a block of memory that is passed from queue to queue.
- - the stage before a parallel stage gives the tasks to the parallel threads in
    round-robin order
- - the stage after a parallel stage takes them back in the same round-robin
    order, so the iterations are in order again for the next sequential stage

In the runtime library:

- `psdswp_enqueue(queue, task)` puts a task in a queue. It waits while the
  queue is full (`queue_size(...)` is the size of the queues).
- `psdswp_dequeue(queue)` takes the next task from a queue. It waits while the
  queue is empty, and returns `NULL` when the queue is empty and terminated.
- `psdswp_queue_terminate(queue)` says that no more tasks will come to this
  queue. Every stage terminates its output queues when its input is finished,
  so the end of the loop goes through all the stages.
- `psdswp_initialize` starts one thread per sequential stage and `num_threads`
  threads per parallel stage, and gives every thread the function of its stage
  and its number inside the stage (`thread.local_id`).

The queues (`queue[i][j][0]` and `queue[i][j][1]`, created by
`psdswp_initialize` from `pattern`):

- `queue[i]` belongs to the input of stage i
- a sequential stage after a sequential stage: one queue, `queue[i][0][0]`
- a parallel stage after a sequential stage: one input queue
  (`queue[i][j][0]`) and one output queue (`queue[i][j][1]`) for every
  parallel thread j
- a sequential stage after a parallel stage: no queue of its own. It reads the
  output queues of the parallel stage.

In the loop condition: the first stage evaluates it. When it is false, it
terminates its output queue, and every other stage finishes when its input is
empty.

## Private and shared data (PSDSWP)

- `struct loop_N_private_data_t`
- `struct loop_N_shared_data_t`
- the private data travels with the task: the first stage allocates it
  (`task->pd`) for every iteration and the last stage frees it

## What is generated for each loop (PSDSWP)

- The two data structs.
- `loop_N_funcS`, one for every stage S: the function the threads of that
  stage run when the chunk size is 1.
- - `func0`, the loop condition: allocates a task, evaluates the loop
    condition and puts the task in the queue of stage 1. At the end it frees
    the last task, which was not used, and terminates the queue.
- - the other stages: take tasks from their input queue until it returns
    `NULL`, run the statements of the stage and put the task in the queue of
    the next stage. At the end they terminate their output queues.
- - the last stage frees the task instead of passing it on.
- `loop_N_chunked_funcS`: the same, but a task holds a chunk of iterations
  (`task->chunk_size`) and every stage runs its statements for all of them in
  `for (c = 0; c < task->chunk_size; c++)`.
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

## Checks (PSDSWP)

- `queue_size(...)` must be given, because `psdswp_initialize` needs the size
  of the queues.
- The loop must have at least one stage pragma. With only the loop condition,
  `func0` is also the last stage, but it would still pass every task to a
  queue that the runtime does not create, and the program would crash.
- There can't be two parallel stages in a row. The runtime creates no queue
  between them (`psdswp_initialize` leaves it `NULL`), so the second one could
  not get its tasks.

If one of them fails, no code is generated and the loop is left unchanged.

## Things to know (PSDSWP)

- Two sequential stages run in different threads at the same time. Each one
  runs its iterations in order, but the output of two different stages can be
  mixed: the first stage can print for iteration 5 before the second stage
  prints for iteration 4.
