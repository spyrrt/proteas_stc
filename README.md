# proteas_stc

A source-to-source compiler for C that turns sequential `while` loops
into parallel pipelines for the Proteas runtime system. It is written
in C++ with Clang LibTooling (Clang 17).

The programmer marks a loop with `#pragma proteas` lines: the technique, the
number of threads, the shared and private variables, and the stages of the
loop body. The tool generates the code that the threads run, replaces the
loop with the code that starts them, and prints the whole file again.

## Example

```c
int main(void)
{
    int item, size, total = 0;

#pragma proteas lbpp num_threads(4) chunk_size(8)
#pragma proteas lbpp shared(total) private(item, size)
    while ((item = read_item()) >= 0)
    {
#pragma proteas lbpp parallel
        size = compress(item);
#pragma proteas lbpp sequential
        total += size;
    }

    printf("%d\n", total);
    return 0;
}
```

The loop has three stages: the condition, `compress` (parallel, any thread can
run it at any time) and the sum (sequential, it runs in the order of the
iterations). In the output the loop is replaced by:

```c
    lbpp_initialize(&loop_0_lbpp, 4, 8, 2, loop_0_executed_func, sizeof(struct loop_0_shared_data_t));

    loop_0_sd = (struct loop_0_shared_data_t *) loop_0_lbpp.sd;

    loop_0_sd->total = &total;

    proteas_rts_run_threads();
    proteas_rts_join_threads();

    lbpp_release_memory(&loop_0_lbpp);
```

Above `main` it writes the two structs of the loop (the shared and the private
data) and the two functions that the threads run, `loop_0_func` for one
iteration at a time and `loop_0_chunked_func` for a chunk of iterations.

## Pragmas

The loop pragmas are on the lines directly above the `while`:

| Clause | Meaning |
| --- | --- |
| `num_threads(...)` | how many threads run the loop (default: system cores) |
| `chunk_size(...)` | how many iterations a thread takes at a time (default 1) |
| `shared(...)` | variables that all threads use together |
| `private(...)` | variables that every iteration gets its own copy of |
| `queue_size(...)` | the size of the queues between stages (only `psdswp`) |
| `buffer_size(...)` | the number of slots in the buffer (only `urts`) |
| `throttling(...)` | the throttling limit of the runtime (only `pipelite`) |

`num_threads` and `chunk_size` can be numbers, variables, macros or
expressions.

The stage pragmas are inside the loop body. Each one starts a new stage:

- **`sequential` / `parallel`** (`lbpp`, `psdswp`, `urts`, `pipelight`): a
  sequential stage runs one iteration at a time, in order, a parallel stage
  runs many at once. They are directly in the loop body.
- **`dependent` / `independent`** (`static`, `pipelite`): the same idea, but a
  stage pragma can be anywhere in the loop body, also inside an `if` or a loop,
  so the stages can be decided while the loop runs. A stage pragma can have an
  argument, a private variable with the number of the stage:
  `dependent(stage)`.

The condition of the loop and the statements before the first stage pragma
are stage 0, which is always sequential.

## Techniques

- **`lbpp`**: Load Balanced Pipeline Parallelism. Every thread runs whole
  iterations; a sequential stage passes a token from thread to thread.
- **`static`**: Like LBPP, with a round-robin scheduler for dynamic pipelines. A
  dependent stage waits for the previous iteration.
- **`psdswp`**: Parallel-Stage Decoupled Software Pipelining. Every stage has
  its own threads, and the iterations move between them through queues.
- **`urts`**: Like PSDSWP, but through one shared buffer instead of queues.
- **`pipelight`**: The stages are split into groups, and every group has its own
  threads (a hybrid of LBPP and PSDSWP).
- **`pipelite`**: Like Static, but a dependent stage that can't run yet suspends
  the iteration and the thread takes another one.

How each technique runs a loop and what is generated for it:
[docs/techniques.md](docs/techniques.md)

## Requirements

- LLVM and Clang 17, with their headers and libraries
- a C++17 compiler
- the Proteas runtime system (`proteas_rts`), to compile and run the generated
  code

## Build

```bash
make
```

- `make` builds `build/proteas_stc`. It uses the `llvm-config` in the PATH.
  For another LLVM 17 installation: `make LLVM_CONFIG=/path/to/llvm/bin/llvm-config`.
- Local settings, such as `CXXFLAGS`, can go in a `config.mk` next to the
  `Makefile`.

## Usage

```bash
./build/proteas_stc input.c -- -I <proteas_rts>/include > output.c
gcc -O2 output.c -I <proteas_rts>/include -L <proteas_rts> \
    -lproteas_rts -lpthread -o program
```

- Everything before `--` are the files to transform, everything after it are
  the Clang flags for them, such as the include paths of the program.
- If Clang can't find its own headers (`stddef.h`), add
  `-resource-dir=<llvm>/lib/clang/17`.
- The output is printed to stdout. Errors and warnings go to stderr, like
  `input.c:11: error: ...`. A loop with an error is left unchanged, and the
  other loops of the file are still transformed.

## How It Works

1. **Reading the pragmas:** while Clang reads the file, a pragma handler saves
  every `#pragma proteas` line. Unknown clauses get a warning.
2. **Finding the loops:** a visitor walks the parsed code and finds every
  `while` loop with proteas pragmas directly above it.
3. **Analysis:** for every loop it reads the clauses, finds the shared and
  private variables and splits the body into stages.
4. **Checks:** a loop with a problem (a missing clause, a variable that is not
  listed, a jump out of the loop, ...) gets an error and is left unchanged.
  All the rules and checks are in [docs/rules.md](docs/rules.md).
5. **Code generation:** the generator of the technique writes the structs, the
  functions of the threads and the setup code.
6. **Printing:** the whole file is printed again: the generated code, and the
  user's statements in one fixed style.

## Source Files

| File | Role |
| --- | --- |
| `main.cpp` | Entry point: runs Clang on the input files |
| `PragmaProteas.cpp` | Reads the `#pragma proteas` lines |
| `Techniques.cpp` | What differs between the six techniques |
| `ASTVisitor.cpp` | Finds the loops, transforms them and prints the file |
| `StageAnalysis.cpp` | Analyzes a loop: clauses, variables, stages |
| `Checks.cpp` | The checks before a loop is transformed |
| `StmtPrinter.cpp` | Prints the user's statements |
| `CodeGen.cpp` | Code that the generators share |
| `LBPPCodeGen.cpp`, `StaticCodeGen.cpp`, ... | One generator per technique |
| `Messages.cpp` | Prints errors and warnings |

How the code works, file by file: [docs/code.md](docs/code.md)

## Limitations

- Only `while` loops are transformed, and a proteas loop is directly in the
  body of its function, not inside an `if` or another loop.
- The loop body can't leave the loop with `break`, `continue`, `return` or a
  `goto`. Inside a loop or `switch` of the body they are fine.
- Comments, `#if`, `#ifdef` and `#ifndef` are not copied to the output.

## License

Apache License 2.0, see [LICENSE](LICENSE).
