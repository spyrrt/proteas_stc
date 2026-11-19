# Pipelight

- like LBPP, the threads run whole iterations, but the stages are split into
  groups, and every group has its own threads (a hybrid of LBPP and PSDSWP)
- a new group starts at a sequential stage that comes after a parallel stage.
  A parallel stage at the end doesn't start a new group.
- - dedup (S S P S): `S S P` | `S`, ferret (S P S): `S P` | `S`
- - S P S S P S S: `S P` | `S S P` | `S S`
- a group has one thread for every sequential stage and `num_threads` threads
  for every parallel stage
- every iteration gets a ticket (its number). A sequential stage runs the
  iterations in the order of their tickets.
- between two groups there is a list that gives the iterations to the next
  group in the order of their tickets
- stage pragmas: `sequential` and `parallel`
- no extra clauses

## What is generated for each loop

- The two data structs. The first group allocates the private data of every
  iteration (`task->pd`) and the last group frees it.
- `loop_N_funcG`, one for every group G: the function the threads of that
  group run when the chunk size is 1.
- - `func0` evaluates the loop condition and runs the stages of the first
    group, like LBPP, with a ticket instead of a token. At the end it puts
    the task in the list of the next group.
- - the other groups take the tasks from the list of the group before, run
    their stages and put the task in their own list, or free it in the last
    group
- `loop_N_chunked_funcG`: the same, but a task holds a chunk of iterations
  and every stage runs for all of them in a `for` loop.
- In place of the original loop: `decoupled_local_threads` (the number of
  threads of every group), the list of all the functions
  (`executed_func[groups][2]`) and `pipelight_initialize` with the total number
  of threads, the chunk size, the number of sequential stages and the number
  of groups. Then the shared data struct is filled in, the threads are started
  and joined, and `pipelight_release_memory` frees the memory.
