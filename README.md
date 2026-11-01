# proteas_stc

- `num_threads(...)`: how many threads run the loop
- `chunk_size(...)`: how many iterations a thread takes at a time
- `shared(...)`: variables that all threads use together
- `private(...)`: variables of which every thread needs its own copy

## Assumptions about the pragmas

- Every pragma has the form `#pragma proteas <technique> <clause> <clause> ...`.
- Only the `lbpp` technique is transformed.
- The loop is a `while` loop. For any other loop with proteas pragmas it prints
  a warning that no while loop was found, and the loop is left unchanged.
- The loop pragmas (`num_threads`, `chunk_size`, `shared`, `private`) are on the
  lines directly above the `while`, in the same file. They can be on one line or
  on several lines.
- - there can't be a blank line or a comment between them and the loop, otherwise
    it prints the same warning and the loop is treated as an ordinary loop.
- The technique is taken from the first pragma above the loop.
- The loop body is a `{ }` block.
- The statements before the first stage pragma belong to stage 0 together with
  the loop condition. Stage 0 is always sequential.
- `num_threads(...)` and `chunk_size(...)` are copied into the generated code as
  they are written, so they can be numbers, variables, macros or expressions,
  also with parentheses and commas like `MIN(a, b)`.
- - they are copied only into the `lbpp_initialize` call, which goes where the
    loop was, so every variable that can be used at the loop can be used in
    them
- - they are evaluated once, before the loop starts
- `shared(...)` and `private(...)` contain only variable names. A variable can't
  be in both.
- Every local variable or parameter of the function that the loop uses is
  listed in `shared` or `private`. Global variables and macros don't need to be
  listed.
- Unknown clause names print a warning and are ignored. This also means that a
  misspelled `sequential` or `parallel` doesn't start a new stage.
- Proteas loops are not nested inside each other, and a proteas loop is directly
  in the function body, not inside another statement such as an `if`.
- `#define` lines are outside functions.
- The loops are numbered (`loop_N_...`) in the order the original compiler
  applies the transformations: pipelite, static, pipelight, lbpp, psdswp, urts.
- - the loops of one technique are numbered in file order (the example files
    have only one loop per technique, so this can't be checked yet)
- - every loop of a known technique takes a number, even if it is not
    transformed (not supported yet, or it has an error)

## Checks

For every `#pragma proteas` line, the tool checks:

1. Every clause name of an `lbpp` pragma is known (`num_threads`, `chunk_size`,
  `shared`, `private`, `sequential`, `parallel`). Otherwise it prints a warning
  and ignores the clause.
2. The pragma is directly above a `while` loop or inside one. Otherwise it
  prints a warning that no while loop was found and ignores the pragma.

For every `while` loop with proteas pragmas directly above it, the tool checks:

1. The technique is one of the six Proteas techniques. Otherwise it prints a
  warning that the technique is unknown and leaves the loop unchanged.
2. The loop is directly in the function body. Otherwise it prints an error.
3. The technique is `lbpp`. Otherwise it prints a warning that it is not
  supported and leaves the loop unchanged.
4. Every name in `shared(...)` and `private(...)` is a variable that the loop
  uses. Otherwise it prints an error.
5. No variable is in both `shared(...)` and `private(...)`. Otherwise it prints
  an error.
6. `num_threads(...)` is given. Otherwise it prints an error.
7. `chunk_size(...)` is given. Otherwise it prints an error.
8. The loop body is a `{ }` block. Otherwise it prints an error.

If 2 or any of 4-8 fails, no code is generated for that loop and it is left
unchanged. The other loops of the file are still transformed. The messages look
like `input.c:11: error: ...` and `input.c:24: warning: ...`.

For the preprocessor lines of the file, the tool checks:

1. There is no `#if`, `#ifdef` or `#ifndef`. Otherwise it prints a warning that
  they are not copied to the output.

## Output

The output is the whole input file printed again in the style of the original
compiler, so that `diff` with the expected output prints nothing:

- at the top: the CPU affinity block, `time.h`, `sys/time.h`, `stdio.h`,
  `stdlib.h`, `unistd.h`, `proteas_rts.h` and `lbpp.h` if the file doesn't
  include them already, then the file's own `#include` lines, without blank
  lines
- then every `#define`, declaration and function of the file, in file order,
  with one blank line between them
- - `#define` lines and declarations (global variables, `struct`, `typedef`,
    prototypes) are copied as they are written
- - functions are printed again: `{` on its own line, tabs, and the statements
    in the original compiler's style
- - the generated structs and functions of a loop go above its function
- comments are not copied
- `#if`, `#ifdef` and `#ifndef` are not copied. Clang only keeps the code that
  is compiled, so only that code is in the output.

The statements of the user are printed like this:

- the lines `if (...)`, `else`, `switch (...)`, `case ...:` and `default:` end
  with a space, and their block is on the next lines: `{`, the statements one
  tab deeper, `}`
- the block is always printed. The statement after a `case` is also put in
  a block.
- there is a blank line between two statements if one of them is an `if`,
  `switch`, `case` or a block
- expressions are copied as they are written, with the shared and private
  variables renamed. Macros such as `assert(...)` and `NULL` stay as written.

The example files don't have these, so they are guesses for now:

- `else if` is printed as an `if` inside the block of the `else`
- `while`, `for` and `do` in the user's code are copied as they are written
- types in the generated structs are written the way Clang writes them
  (`unsigned long`).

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

`main.cpp` starts everything, the pragma handler and the directive collector
run while the file is read, the visitor runs once a function has been parsed,
and the visitor calls the stage analysis and then the code generator. At the
end the visitor prints the whole file.

## src/main.cpp

Runs Clang on the input files and connects the other classes to it.

### main()

In the command line everything before `--` are the files to process and everything
after are the compiler flags for clang.

It points clang to the `ProteasFrontendAction`.

### ProteasFrontendAction

Clang creates a new `FrontendAction` for every input file and calls its methods
at two moments:

1. Before reading the file (BeginSourceFileAction): it sets up the pragma
  handler, so the `#pragma proteas` lines get saved, and the directive
  collector, so the `#include` and `#define` lines get saved.
2. When reading starts (CreateASTConsumer): it connects the Rewriter to the
  file and creates the consumer, which will receive the code once it's parsed
  and pass it to the visitor.

It also owns the things that have to last for the whole file:

- pragmas: the list where the handler saves every `#pragma proteas` it finds.
- includes, defines: the lists where the directive collector saves the
  `#include` and `#define` lines of the file.
- theRewriter: connected to the input file. The visitor uses it to read the
  file (the SourceManager).

### DirectiveCollector

The Preprocessor calls its methods for the preprocessor lines it reads.

1. `InclusionDirective`: saves every `#include` line as text, with `<>` or `""`.
2. `MacroDefined`: saves every `#define` line as it is written, from the start
  of the line to the end of the definition, with its position.
3. `If`, `Ifdef`, `Ifndef`: print a warning that these lines are not copied.

### ProteasASTConsumer

It receives the parsed code from Clang and passes it on to the visitor.

1. The constructor creates the visitor and gives it the Rewriter and the three
  lists from ProteasFrontendAction. The consumer owns the visitor.
2. `HandleTopLevelDecl`: every time Clang finishes a top level declaration it
  tells the visitor to walk through it. The visitor looks for while loops with
  proteas pragmas.
3. `HandleTranslationUnit`: Clang calls it once, after the whole file is parsed.
  It tells the visitor to transform the loops it found, to warn about the
  pragmas that no while loop used, and then prints the file the visitor gives
  back (`printFile`).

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
- `depth` counts the open parentheses inside the clause, so a `,` or `)` only
  ends an argument when it isn't inside other parentheses
  (`num_threads(MIN(a, b))` has one argument, `MIN(a, b)`).
- A space is put back between two words if there was one in the file
  (`N * M + X` stays the same and doesn't become `N*M+X`).
- For an `lbpp` pragma with an unknown clause name it prints a warning. The
  clause is still saved, the other parts of the tool just don't use it.

It can't handle:

- No error message for a broken pragma such as a missing ).

### knownClause

Checks if a clause name is one of the `lbpp` clauses. For other techniques it
always says yes, because their loops are not transformed yet.

## src/ASTVisitor.h

The visitor uses Clang's tree walker to go through the parsed code.

The class passes its own name to `RecursiveASTVisitor`. The compiler then
builds a walker that calls this class's Visit methods directly.

The constructor receives references to the rewriter and to the pragma, include
and define lists.

- the three lists are saved as const: the visitor only reads them
- currentFunction: the function it's currently inside.
- loopId: the number the next proteas loop gets. It starts at 0.
- usedPragmas: the positions in the pragma list of the pragmas that belong to
  a while loop. The rest get a warning at the end.
- foundLoops: every while loop with proteas pragmas, in file order. They are
  transformed at the end.
- codeBefore: for every function, the generated structs and functions that are
  printed above it.
- setupDecls: for every function, the setup declarations that are printed right
  after its `{`.
- loopCode: for every proteas loop, what is printed in its place: the setup code,
  or the loop as it was written if it is not transformed.

`FoundLoop` is what is saved for every loop: the loop, the function it is in and
the pragmas above it. The function is saved because when the loops are
transformed at the end, currentFunction is the last function of the file.

`DefineLine` is one `#define` line: its text and its position, so it can be
printed in its place among the declarations.

## src/ASTVisitor.cpp

This is where proteas loops are found, numbered, and for each one it checks for
errors, analyzes it and generates the parallel code. At the end it prints the
whole file.

The loops are first only collected while the walker goes through the file. They
are transformed after the whole file is parsed, because the numbers depend on the
techniques of all the loops in the file.

The input file is not edited. The transformed loops only save their code in
`codeBefore`, `setupDecls` and `loopCode`, and `printFile` uses them while it
prints the file again.

### VisitFunctionDecl

Called by the walker for every function. It just remembers it.
It is needed to know which function a loop is in.

### VisitWhileStmt

Called by the walker for every while loop. Step by step:

1. Looks for pragmas directly above the current while loop. If there are none,
  it is an ordinary loop and it is skipped.
2. Marks as used every pragma from the first one above the loop to the end of
  the loop, so the stage pragmas inside the loop count too. This happens here,
  because a loop with an error still used its pragmas.
3. Saves the loop in `foundLoops`.

### transformLoops

Called once at the end of the file, before `warnUnusedPragmas`.

1. For every found loop whose technique is not one of the six, it prints a
  warning that the technique is unknown. These loops get no number.
2. Goes through the techniques in the original compiler's order (pipelite,
  static, pipelight, lbpp, psdswp, urts), and for each one through its loops in
  file order. Every loop is passed to `transformLoop`, and then `loopId` is
  increased, so every loop of a known technique takes a number, even if it is
  not transformed.

### transformLoop

Transforms one loop, with the number in `loopId`. Step by step:

1. Checks that the loop is directly in the body of its function, otherwise it
  prints an error. `printFunction` only replaces the statements of the function
  body, so a loop inside an `if` would be generated but never called.
2. Saves the loop as it is written, with its pragmas, in `loopCode`. This
  happens before the other checks, so a loop that is not transformed (other
  technique, or an error) is printed as it was.
3. Checks the technique. Only `lbpp` is supported: for any other technique it
  prints a warning and leaves the loop unchanged.
4. Analyzes the loop, which gives back a `ProteasLoop` with the stages, clauses
  and variables.
5. Checks for errors. Every name in shared/private must match a variable that the
  loop actually uses (even a variable declared in the function counts as not found
  if the loop doesn't use it). A name that wasn't found is stored as nullptr.
  No name can be in both shared and private.
  `num_threads` and `chunk_size` must be given, and the loop body must be a
  `{ }` block. If anything is wrong, the errors are printed and no code is
  generated for this loop, because generating code with a nullptr, a missing
  clause or a body without braces would crash proteas_stc, produce invalid C or
  lose the body. The messages start with the file name and line, like
  `input.c:11: error: ...`.
6. Generates code and saves it:

- - the two structs, `loop_N_func` and `loop_N_chunked_func` in `codeBefore` of
    the function that contains the loop
- - the setup declarations in `setupDecls` of that function
- - the setup code in `loopCode` of the loop, in place of the original text

### printFunction

Prints one function of the input file:

1. The header (everything before the `{`) is copied as it is written, then `{`
  on its own line.
2. The setup declarations of the function, if it has any.
3. The statements of the body, with `stmtLines` and one tab of indentation. A
  proteas loop is replaced by its `loopCode`. The statements between two loops
  are printed together, so the blank lines between them follow the same rule
  as everywhere else, and there is a blank line before and after every loop.

`stmtLines` renames the shared and private variables of the `ProteasLoop` it
gets. Outside a loop nothing must be renamed, so `printFunction` gives
it an empty `ProteasLoop` (`noRenames`), with no shared or private variables.

### printFile

Prints the whole output:

1. If at least one loop was transformed: the CPU affinity block, the five
  headers (`time.h`, `sys/time.h`, `stdio.h`, `stdlib.h`, `unistd.h`), and
  `proteas_rts.h` and `lbpp.h` only if the file doesn't include them already.
2. The `#include` lines of the file, from the directive collector.
3. Every top level declaration of the input file, in file order, with one blank
  line before each one:

- - a function with a body: its `codeBefore`, then `printFunction`
- - any other declaration: copied as it is written, with a `;`
- - before each declaration, the `#define` lines that come before it in the
    file

Declarations from the headers and the ones Clang adds itself are skipped.

Clang splits some declarations of the file in two: `int a, b;` becomes `a`
and `b`, `typedef struct s {...} t;` becomes the `struct` and the `typedef`.
Their ranges overlap, so when a declaration overlaps the previous one, the two
are joined and copied once. Otherwise the `struct` would be printed twice.

### warnUnusedPragmas

Called once at the end of the file. For every pragma that is not in
`usedPragmas` it prints a warning that no while loop was found. This catches
pragmas above a `for` or `do` loop, pragmas with a blank line or a comment
before the `while`, and pragmas that are not near any loop.

### pragmasAbove

Finds the pragmas written directly above a loop. It starts at the line above
the while and moves up one line at a time. It stores the pragmas in file order.

The pragmas must be directly above the loop, with no blank lines in between.

### Helpers (ASTVisitor)

1. `clauseGiven`: Checks that a clause (`num_threads` or `chunk_size`) was
  given. If its value is empty, it prints an error.
2. `allVarsFound`: Checks that every name in shared/private was matched to a
  real variable. For any name whose variable is `nullptr`, it prints an error.
3. `notBoth`: Checks that no name is in both shared and private. For every name
  that is, it prints an error.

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
  each one into the right field by its name. Unknown clause names are ignored
  (the pragma handler has already warned about them).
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
- `stmtLines`: prints a list of statements.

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

### printStmt

Prints one statement in the original compiler's style:

The structure is written by the tool, the expressions inside are copied
with `rewriteStmt`, so the renaming still works and macros stay as written.

### printBlock

Prints the block of an `if`, `else`, `switch` or `case`: `{`, the statements one
tab deeper, `}`. If there was no block in the file (`if (x) y = 1;`) it prints
one around the single statement.

### stmtLines

Prints a list of statements with `printStmt`, and puts a blank line between two
statements if one of them is an `if`, `switch`, `case` or block.

`printStmt` is declared above `stmtLines`, because they call each other.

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
  Clang to write the type and then put the name where C needs it. Clang writes
  `*const`, the original compiler `* const`, so every `*const` is replaced.
2. `RefCollector`: like `VarUseCollector`, but it keeps every use of a name
  (the `DeclRefExpr`), because rewriteStmt needs its position.
3. `contains`: Checks if a variable is in a list (shared or private).
4. `loopName`: Returns `loop_N`, the start of every generated name.
5. `needsSemicolon`: Checks if a statement needs a `;` after it.
6. `isBlock`: Checks if a statement is an `if`, `switch`, `case`, `default` or
  block, the statements that get a blank line before and after them.
