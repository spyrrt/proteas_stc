# proteas_stc

- `num_threads(...)`: how many threads run the loop
- `chunk_size(...)`: how many iterations a thread takes at a time
- `shared(...)`: variables that all threads use together
- `private(...)`: variables of which every thread needs its own copy

## Assumptions about the pragmas

- Every pragma has the form `#pragma proteas <technique> <clause> <clause> ...`.
- Only the `lbpp` technique is transformed.
- The loop is a `while` loop. Other loops are ignored, even
  if they have proteas pragmas.
- The loop pragmas (`num_threads`, `chunk_size`, `shared`, `private`) are on the
  lines directly above the `while`, in the same file. They can be on one line or
  on several lines.
- - there can't be a blank line or a comment between them and the loop, otherwise
    the loop is treated as an ordinary loop.
- The technique is taken from the first pragma above the loop.
- The loop body is a `{ }` block.
- The statements before the first stage pragma belong to stage 0 together with
  the loop condition. Stage 0 is always sequential.
- `num_threads(...)` and `chunk_size(...)` are copied into the generated code as
  they are written, so they can be numbers, variables, macros or expressions.
- `shared(...)` and `private(...)` contain only variable names.
- Every local variable or parameter of the function that the loop uses is
  listed in `shared` or `private`. Global variables and macros don't need to be
  listed.
- Unknown clause names are ignored. This also means that a misspelled
  `sequential` or `parallel` doesn't start a new stage.
- Proteas loops are not nested inside each other.

## Checks

For every `while` loop with proteas pragmas directly above it, the tool checks:

1. The technique is `lbpp`. Otherwise it prints a warning and leaves the loop
  unchanged.
2. Every name in `shared(...)` and `private(...)` is a variable that the loop
  uses. Otherwise it prints an error.
3. `num_threads(...)` is given. Otherwise it prints an error.
4. `chunk_size(...)` is given. Otherwise it prints an error.
5. The loop body is a `{ }` block. Otherwise it prints an error.

If any of 2-5 fails, no code is generated for that loop and it is left
unchanged. The other loops of the file are still transformed. The messages look
like `input.c:11: error: ...` and `input.c:24: warning: ...`.

## LBPP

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

### Private and shared data

- `struct loop_N_private_data_t`: one per thread, holds a copy of every
  private variable. The code uses it through the pointer `pd`.
- `struct loop_N_shared_data_t`: one for all threads, holds a pointer to
  every shared variable. The code uses it through the pointer `sd`.

### What is generated for each loop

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

## Source files

`main.cpp` starts everything, the pragma handler runs while the file is read,
the visitor runs once a function has been parsed, and the visitor calls the
stage analysis and then the code generator.

## src/main.cpp

Runs Clang on the input files and connects the other classes to it.

### main()

In the command line everything before `--` are the files to process and everything
after are the compiler flags for clang.

It points clang to the `ProteasFrontendAction`.

### ProteasFrontendAction

Clang creates a new `FrontendAction` for every input file and calls its methods
at three moments:

1. Before reading the file (BeginSourceFileAction): it sets up the pragma
  handler, so the `#pragma proteas` lines get saved.
2. When reading starts (CreateASTConsumer): it connects the Rewriter to the
  file and creates the consumer, which will receive the code once it's parsed
  and pass it to the visitor.
3. After the file is done (EndSourceFileAction): it prints the file, with
  all the changes the visitor made.

It also owns the two things that have to last for the whole file:

- pragmas: the list where the handler saves every `#pragma proteas` it finds.
- theRewriter: where all the changes to the file are collected until they're
  printed at the end

### ProteasASTConsumer

It receives the parsed code from Clang and passes it on to the visitor.

1. The constructor creates the visitor and gives it the Rewriter and the pragma
  list from ProteasFrontendAction. The consumer owns the visitor.
2. `HandleTopLevelDecl`: every time Clang finishes a top level declaration it
  tells the visitor to walk through it. The visitor looks for while loops with
  proteas pragmas.

## src/PragmaProteas.h

Describes how a `#pragma proteas` line is stored.

### ProteasClause

One piece of a pragma line: the name and what is in its parentheses.

### ProteasPragma

One whole pragma line: the technique, the list of clauses and its location (it
is stored as a `SourceLocation` so it can be compared with the positions of
statements and loops).

### ProteasPragmaHandler

The object that catches the `#pragma proteas` lines while Clang reads the file.

1. The constructor informs Clang of the name `proteas` so the Preprocessor sends
  only the `#pragma proteas` lines to the handler.
2. It saves a reference to the pragmas list owned by ProteasFrontendAction.

## src/PragmaProteas.cpp

It reads the rest of a `#pragma proteas` line one word at a time, fills in a
ProteasPragma with what it finds, and saves it in the pragmas list.

- The introducer is the information Clang passes about the pragma.
- The words are read without expanding macros, so an argument such as
  `NUM_THREADS` is not replaced by its value.

It can't handle:

- Parentheses inside an argument.
- Spaces inside an argument are lost.
- No error message for a broken pragma such as a missing ).

## src/ASTVisitor.h

The visitor uses Clang's tree walker to go through the parsed code.

The class passes its own name to `RecursiveASTVisitor`. The compiler then
builds a walker that calls this class's Visit methods directly.

The constructor receives references to the pragma list and the rewriter.

- pragmas list is saved as a const: the visitor only reads it
- currentFunction: the function it's currently inside.
- loopCount: how many proteas loops it has transformed so far.

## src/ASTVisitor.cpp

This is where proteas loops are found, and for each one it checks for errors,
analyzes it, generates the parallel code and replaces the original loop.

### VisitFunctionDecl

Called by the walker for every function. It just remembers it.
It is needed to know where to put the generated code.

### VisitWhileStmt

Called by the walker for every while loop. Step by step:

1. Looks for pragmas directly above the current while loop. If there are none,
  it is an ordinary loop and it is skipped.
2. Checks the technique. Only `lbpp` is supported: for any other technique it
  prints a warning and leaves the loop unchanged.
3. Analyzes the loop, which gives back a `ProteasLoop` with the stages, clauses
  and variables.
4. Checks for errors. Every name in shared/private must match a variable that the
  loop actually uses (even a variable declared in the function counts as not found
  if the loop doesn't use it). A name that wasn't found is stored as nullptr.
  `num_threads` and `chunk_size` must be given, and the loop body must be a
  `{ }` block. If anything is wrong, the errors are printed and no code is
  generated for this loop, because generating code with a nullptr, a missing
  clause or a body without braces would crash proteas_stc, produce invalid C or
  lose the body. The messages start with the file name and line, like
  `input.c:11: error: ...`.
5. Generates code. Gives the loop its number and:

- - for the first transformed loop of the file, adds the includes at the top
    (the CPU affinity block, `stdlib.h`, `proteas_rts.h` and `lbpp.h`)
- - inserts the two structs, `loop_N_func` and `loop_N_chunked_func` above the
    function that contains the loop
- - inserts the setup declarations right after the `{` of that function
- - replaces the pragmas above the loop and the loop itself with the setup code

### pragmasAbove

Finds the pragmas written directly above a loop. It starts at the line above
the while and moves up one line at a time. It stores the pragmas in file order.

The pragmas must be directly above the loop, with no blank lines in between.

### Helpers (ASTVisitor)

1. `clauseGiven`: Checks that a clause (`num_threads` or `chunk_size`) was
  given. If its value is empty, it prints an error.
2. `allVarsFound`: Checks that every name in shared/private was matched to a
  real variable. For any name whose variable is `nullptr`, it prints an error.

## src/StageAnalysis.h

It describes everything the tool knows about one proteas loop after analyzing it.

- `StageType`: `Sequential` or `Parallel`. An enum is used instead of the
  strings so that a typo is a compile error.
- `Stage`: its type, and the statements that belong to it. The statements are stored
  as pointers to the AST nodes.
- `ProteasLoop`: everything the tool knows about one proteas loop.
- - `stages`: all the stages in order (stages\[0\] is always the loop condition)
- - `numThreads`, `chunkSize`: they're strings because the value can be a
    variable name
- - `sharedNames`, `privateNames`: they're needed for error messages
- - `sharedVars`, `privateVars`: the real variables (VarDecl *). They're in the
    same order as the names. If a name wasn't found, its entry is `nullptr`.

## src/StageAnalysis.cpp

It contains analyzeLoop, which takes one proteas loop and fills in the
ProteasLoop "result sheet", plus the small helpers it uses.

### analyzeLoop

1. Reads the loop clauses. It goes through every clause above the loop and sorts
  each one into the right field by its name. Unknown clause names are ignored.
2. Finds the shared and private variables. Collects every variable the loop uses.
  For each name, it looks for a variable with that name among the collected ones.
  If the variable is not found it adds nullptr in its place.
3. Adds the hidden first stage, the loop condition.
4. Splits the loop body into stages. Goes through the body's statements one by
  one and looks for a stage pragma between the previous statement and the
  current one. If there is one then the statement starts a new stage of that type.
  If not then it belongs to the current stage. The statements before the first
  stage pragma belong to stage 0, together with the loop condition.

### Helpers (StageAnalysis)

1. `VarUseCollector`: A second, tiny visitor that collects every variable a piece
  of code uses. For every mention of a name, it follows the pointer to the
  declaration and keeps it if it's a variable.
2. `findVar`: Searches the collected variables for one with the given name.
  It returns `nullptr` if there is no match.
3. `fileLoc`: Finds where a statement starts in the input file. If the statement
  comes from a macro it turns it into the position where the macro is used.
4. `stageBefore`: Searches for a stage pragma between two positions. It
  returns "sequential", "parallel", or "" (none). If there are several,
  it returns the last one.

## src/LBPPCodeGen.h

Declares the code generator.
It includes StageAnalysis.h because the code generator's input is the
analyzed ProteasLoop.

- `generateDataStructs`: the two structs.
- `generateFunc`: `loop_N_func`.
- `generateChunkedFunc`: `loop_N_chunked_func`.
- `generateSetupDecls`: the declarations at the start of the function.
- `generateSetupCode`: the code that replaces the loop.

Every function only returns the code as text. The visitor decides where it goes.

## src/LBPPCodeGen.cpp

It contains the code generation part of the tool.

### generateDataStructs

- policy: Clang's settings for how to write code as text. It matches the
  input file's language.

1. Writes the struct that all threads share. Each member is a pointer to the variable.
2. Writes the struct that every thread gets its own copy of. The members are
  copies of the actual variables.

### rewriteStmt

Returns the text of a statement with the shared and private variables renamed:
private `chunk` becomes `pd->chunk` (or `pd[c].chunk` in the chunked function)
and shared `args` becomes `(*sd->args)`.

1. Uses its own temporary Rewriter, so the original file is not changed.
2. Finds every use of a name in the statement and replaces the ones that are
  shared or private variables.
3. For a name inside a macro such as `assert(chunk)`, it replaces the name where
  it is written in the file. The macro uses its argument twice, so every
  position is replaced only once.
4. The range of the statement ends right after its last word. Otherwise a
  renamed variable at the end of a statement would be cut to its old length
  (`x = x + up` would become `... + pd`).

The `;` at the end of a statement is not part of it, so it is not in the text.

### generateFunc

Writes `loop_N_func`:

1. Gets the LBPP state, `pd` (this thread's private data) and `sd` (the shared
  data).
2. Stage 0 under token 0: evaluates the loop condition and, if it is true, runs
  the statements before the first stage pragma. The local `loop_condition`
  remembers if this thread got an iteration, because `lbpp->loop_condition`
  is shared and changed by the other threads.
3. Runs the stages of the body. Sequential stages are put between acquire and
  release of the next token (1, 2, ...), parallel stages have no token.

### generateChunkedFunc

Writes `loop_N_chunked_func`. The same as `generateFunc`, but:

- `pd` is an array with one private struct for every iteration of the chunk,
  so the private variables become `pd[c].chunk`.
- Under token 0 the loop condition is evaluated up to chunk_size times. `c`
  counts the iterations this thread got.
- Every stage runs inside `for (c = 0; c < chunk_size; c++)`, so the token is
  taken once for the whole chunk.

### generateSetupDecls

The declarations that go right after the `{` of the function: the CPU
affinity block, the LBPP state, the pointer to the shared data and the list of
the two functions (`loop_N_executed_func`).

### generateSetupCode

The code that replaces the loop: initializes the runtime, calls
`lbpp_initialize`, fills in the shared data struct with the addresses of the
shared variables (`loop_N_sd->args = &args;`), starts the threads, waits for
them and frees the memory. The number of tokens is counted here: one for every
sequential stage.

### Helpers (LBPPCodeGen)

1. declare: Writes a variable declaration as text: a type plus a name. It asks
  Clang to write the type and then put the name where C needs it.
2. `RefCollector`: like `VarUseCollector`, but it keeps every use of a name
  (the `DeclRefExpr`), because rewriteStmt needs its position.
3. `contains`: Checks if a variable is in a list (shared or private).
4. `loopName`: Returns `loop_N`, the start of every generated name.
5. `needsSemicolon`: Checks if a statement needs a `;` after it.
6. `stmtLines`: Writes the statements of a stage, each on its own line, renamed
  with rewriteStmt and with a `;` where needed.
