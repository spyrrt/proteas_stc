# Source files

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
- For a pragma with an unknown clause name it prints a warning. The
  clause is still saved, the other parts of the tool just don't use it.

It can't handle:

- No error message for a broken pragma such as a missing ).

### PragmaProteas helpers

- `knownClause`: Checks if a clause name is one of the clauses of the
  technique. `queue_size` is only known for `psdswp`, `buffer_size` only for
  `urts` and `throttling` only for `pipelite`. For an unknown technique it
  always returns true.
- `isStageClause`: Check is a stage name is valid for the technique.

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
- headers: the includes of the techniques used.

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
3. Checks the technique.
4. Analyzes the loop, which gives back a `ProteasLoop` with the stages, clauses
  and variables.
5. Checks for errors. Every name in shared/private must match a variable that the
  loop actually uses (even a variable declared in the function counts as not found
  if the loop doesn't use it). A name that wasn't found is stored as nullptr.
  No name can be in both shared and private.
  `num_threads` and `chunk_size` must be given, and the loop body must be a
  `{ }` block. The body must have no stage pragma inside an `if` or a loop
  (except for `static` and `pipelite`), no jump out of the loop, and no
  variable declared in one stage and used in another. Then come the checks of
  the technique: `queue_size` and at least one stage pragma for `psdswp`,
  `buffer_size` for `urts`, no local variable in `num_threads` for both, and
  `throttling` for `pipelite`. If anything is wrong, the errors are printed
  and no code is generated for this loop, because generating code
  with a nullptr, a missing clause or a body without braces would crash
  proteas_stc, produce invalid C or lose the body. The messages start with the
  file name and line, like `input.c:11: error: ...`.
6. Generates code and saves it:

- - the two structs and the functions of the technique in `codeBefore` of the
    function that contains the loop (`loop_N_func` and `loop_N_chunked_func`,
    or for `psdswp` and `urts` a plain and a chunked function for every stage)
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
  `proteas_rts.h` and the technique header only if the file doesn't
  include them already.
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

1. `clauseGiven`: Checks that a clause (`num_threads`, `chunk_size`,
  `queue_size`, `buffer_size` or `throttling`) was given. If its value is
  empty, it prints an error.
2. `allVarsFound`: Checks that every name in shared/private was matched to a
  real variable. For any name whose variable is `nullptr`, it prints an error.
3. `notBoth`: Checks that no name is in both shared and private. For every name
  that is, it prints an error.
4. `bodyChecked`: Prints an error for every stage pragma inside an `if` or a
  loop, every jump out of the loop and every variable used across stages that
  `analyzeLoop` found.
5. `noLocalThreads`: Checks that `num_threads` doesn't use a local variable of
  the function (only for `psdswp` and `urts`). For every local variable that
  `localVarsIn` finds, it prints an error.

## src/StageAnalysis.h

It describes everything the tool knows about one proteas loop after analyzing it.

- `StageType`: `Sequential` or `Parallel`. An enum is used instead of the
  strings so that a typo is a compile error.
- `Stage`: its type, and the statements that belong to it. The statements are stored
  as pointers to the AST nodes.
- `StagePragma`: one stage pragma of the loop body: its type, where it is and
  its argument (`dependent(stage)`, "" if there is none). Unlike a `Stage` it
  has no statements, because a pragma inside an `if` or a loop doesn't split
  the body into groups of statements.
- `ProteasLoop`: everything the tool knows about one proteas loop.
- - `stages`: all the stages in order (stages\[0\] is always the loop condition)
- - `numThreads`, `chunkSize`, `queueSize`, `bufferSize`, `throttling`:
    they're strings because the value can be a variable name
- - `sharedNames`, `privateNames`: they're needed for error messages
- - `sharedVars`, `privateVars`: the real variables (VarDecl *). They're in the
    same order as the names. If a name wasn't found, its entry is `nullptr`.
- - `loopBody`: the `{ }` block of the loop
- - `stagePragmas`: every stage pragma of the loop body, in file order, also
    the ones inside an `if` or a loop
- - `pragmaCode`, `startsWithBlock`: the code printed in place of every stage
    pragma, and if that code starts with a block. They're empty in
    `analyzeLoop`. A generator fills them in a copy of the `ProteasLoop`
    (only Static and Pipelite).
- - `nestedStagePragmas`, `jumps`, `crossStageVars`: what the body checks
    found. They're printed as errors in `ASTVisitor.cpp`.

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
5. Saves the loop body and every stage pragma in it (`stagePragmas`).
6. Finds the stage pragmas that are inside a statement of the body (an `if` or
  a loop). They are between the start and the end of that statement, so step 4
  didn't see them. Not for `static` and `pipelite`, which allow them.
7. Finds the jumps that leave the loop. A `goto` to a label inside the loop
  body doesn't leave it.
8. Finds the variables that are declared in one stage and used in another.

### localVarsIn

Returns the names in a piece of text (the `num_threads` clause) that are
variables declared in the function body.

1. Collects every variable declared in the body.
2. Reads the text one character at a time and builds a name from letters,
  digits and `_`. Any other character ends the name.
3. Keeps the name if it doesn't start with a digit (a number), is one of the
  collected variables, and is not in the result already.

### Helpers (StageAnalysis)

1. `VarUseCollector`: A second, tiny visitor that collects every variable a piece
  of code uses. For every mention of a name, it follows the pointer to the
  declaration and keeps it if it's a variable.
2. `findVar`: Searches the collected variables for one with the given name.
  It returns `nullptr` if there is no match.
3. `fileLoc`: Finds where a statement starts in the input file. If the statement
  comes from a macro it turns it into the position where the macro is used.
4. `stageBefore`: Searches for a stage pragma between two positions. It
  returns stage word of the technique, or "" (none). If there are several,
  it returns the last one.
5. `VarDeclCollector`: like `VarUseCollector`, but it collects the variables
  that a piece of code declares.
6. `JumpCollector`: collects every `break`, `continue`, `return` and `goto`
  that leaves the loop. It counts how deep it is inside loops and `switch`
  statements of the body: a `break` there leaves only that loop or `switch`,
  and a `continue` inside a loop of the body is fine too. It also collects the
  labels of the body, so `analyzeLoop` can keep only the `goto`s to labels
  outside the loop.
7. `contains`: Checks if a variable is in a list.

## src/CodeGen.cpp

It contains the code generation part of the tool that every technique uses.

### generateDataStructs

- policy: Clang's settings for how to write code as text. It matches the
  input file's language.

1. Writes the struct that all threads share. Each member is a pointer to the variable.
2. Writes the struct that every thread gets its own copy of. The members are
  copies of the actual variables.

The type of every member comes from `typeText`, so it is written as in the
source. If `typeText` can't do it, `declare` writes it the way Clang does.

### rewriteStmt

Returns the text of a statement on one line, with the shared and private
variables renamed and the spaces of the original compiler.

1. Finds every use of a name in the statement. For the shared and private
  variables it remembers the position in the file and the new text
  (`pd->chunk`, `(*sd->args)`). For a name inside a macro such as
  `assert(chunk)` it finds the position where it is written in the file.
2. Finds the positions of the binary operators, the unary operators and the
  `)` of the casts with `OperatorCollector`.
3. Reads the tokens of the statement from the file with Clang's lexer, without
  expanding macros and without comments. The lexer gets the whole file and
  starts at the statement, and the loop stops after its last token.
4. Prints every token, or its new text if it is renamed, with a space before
  it if `spaceBetween` says so.

The `;` at the end of a statement is not part of it, so it is not in the text.

### The statement printer

Four functions print the statements of the user in the original compiler's
style. The structure is written by the tool, the expressions inside are copied
with `rewriteStmt`, so the renaming still works and macros stay as written.

- `printStmt`: prints one statement.
- `printBlock`: prints the block of an `if`, `else`, `switch`, `case`, `while`,
  `for` or `do`: `{`, the statements one tab deeper, `}`. If there was no
  block in the file (`if (x) y = 1;`) it prints one around the single
  statement.
- `stmtLines`: prints a list of statements with `printStmt`, and puts a blank
  line between two statements if one of them is an `if`, `switch`, `case`, a
  loop or a block.
- `blockLines`: prints the statements of a `{ }` block like `stmtLines`, and
  also prints the code of a stage pragma (`pragmaCode`) where the pragma is,
  between two statements. A pragma inside a statement is printed when the
  block of that statement is printed, so every pragma is printed once, at its
  own depth. Without `pragmaCode` it is just `stmtLines`.

`printStmt` is declared above `stmtLines`, because they call each other.

### Helpers (CodeGen)

1. declare: Writes a variable declaration as text: a type plus a name. It asks
  Clang to write the type and then put the name where C needs it. Clang writes
  `*const`, the original compiler `* const`, so every `*const` is replaced.
  It is only used when `typeText` can't write the type.
2. `typeText`: Writes the type of a variable as in the source, without the
  name. It goes through the pointers of the type (with their `const`) and
  copies the base type from the file. For arrays, function pointers and
  types from a macro it returns "".
3. `RefCollector`: Keeps every use of a name (the `DeclRefExpr`), because
  `rewriteStmt` needs its position.
4. `OperatorCollector`: collects the positions of the binary operators (also
  the `?` and `:` of `a ? b : c`), the prefix and postfix unary operators and
  the `)` of every cast in a statement.
5. `offsets`: turns a list of locations into positions in the file. Locations
  in other files (the inside of a macro from a header) are left out.
6. `PrintedToken`: one token as it will be printed: its text, if it is a word,
  and what the AST says about it.
7. `spaceBetween`: decides if there is a space between two tokens. The first
  rule that matches decides, so `- -x` keeps its space (`--x` would be a
  decrement).
8. `indentLines`: puts the indentation in front of every line of a text that
  is not empty.
9. `pragmaLines`: prints the code of every stage pragma between two positions,
  with the blank line rule. The generated code counts like a statement: it
  starts with a block if `startsWithBlock` says so, and ends with one if its
  last line is `}`.
10. `renameNames`: renames the shared and private variables in a text that is
  not a statement.
11. `contains`: Checks if a variable is in a list (shared or private).
12. `loopName`: Returns `loop_N`, the start of every generated name.
13. `needsSemicolon`: Checks if a statement needs a `;` after it.
14. `isBlock`: Checks if a statement is an `if`, `switch`, `case`, `default`,
  a loop or a block, the statements that get a blank line before and after
  them.

## src/LBPPCodeGen.cpp

It contains the `lbpp` code generation part of the tool. How the technique
works is in [lbpp.md](lbpp.md).

- `generateLBPPFunc`: writes `loop_N_func`.
- `generateLBPPChunkedFunc`: writes `loop_N_chunked_func`.
- `generateLBPPSetupDecls`: the declarations that go right after the `{` of the
  function: the CPU affinity block, the LBPP state, the pointer to the shared
  data and the list of the two functions (`loop_N_executed_func`).
- `generateLBPPSetupCode`: the code that replaces the loop: initializes the
  runtime, calls `lbpp_initialize`, fills in the shared data struct with the
  addresses of the shared variables (`loop_N_sd->args = &args;`), starts the
  threads, waits for them and frees the memory. The number of tokens is counted
  here: one for every sequential stage.

## src/StaticCodeGen.cpp

It contains the `static` code generation part of the tool. How the technique
works is in [static.md](static.md).

- `generateStaticFunc`: writes `loop_N_func`. It makes the code of every stage
  pragma (`next_stage_id` + 1 or the argument, `staticsched_update_stage_id`,
  and `staticsched_proceed` for a dependent stage) and prints the whole loop
  body with `blockLines`.
- `generateStaticChunkedFunc`: writes `loop_N_chunked_func`. The `switch` has
  a `case` for the loop condition and one for every stage pragma. The code of
  a stage pragma saves where the iteration stopped, goes on with the next
  iteration of the chunk, and has the labels to jump back to. It starts with
  an `if`, so `startsWithBlock` is set.
- `generateStaticSetupDecls`: the same declarations as LBPP's, with the Static
  state (`loop_N_staticsched`) instead of the LBPP state.
- `generateStaticSetupCode`: the same as LBPP's, but it calls
  `staticsched_initialize` and `staticsched_release_memory`. There are no
  tokens, so instead of their number it passes the size of the private struct,
  because the runtime allocates the private data.

## src/PSDSWPCodeGen.cpp

It contains the `psdswp` code generation part of the tool. How the technique
works is in [psdswp.md](psdswp.md).

- `generatePSDSWPFuncs`: writes `loop_N_func0`, `loop_N_func1`, ..., one for
  every stage.
- `generatePSDSWPChunkedFuncs`: writes `loop_N_chunked_func0`, ..., one for
  every stage.
- - both call `generatePSDSWPStageFunc` for every stage. It writes one stage
    function, plain or chunked.
- `generatePSDSWPSetupDecls`: the same declarations as LBPP's, with the PSDSWP
  state (`loop_N_psdswp`), and the lists `pattern`, `local_threads` and
  `executed_func` with one entry for every stage. If two parallel stages come
  in a row, also the loop counter `loop_N_j` for the setup code.
- `generatePSDSWPSetupCode`: the same as LBPP's, but it calls
  `psdswp_initialize` with the total number of threads, the queue size, the
  number of stages and the lists, and `psdswp_release_memory`. For every
  parallel stage right after another parallel stage, it then creates the
  queues that `psdswp_initialize` leaves `NULL`: one pair (`[0]`, `[1]`) for
  every thread of the stage.

Helpers:

1. `isParallel`: Checks if a stage is parallel.
2. `parallelAfterParallel`: Checks if a stage is parallel and the stage before
  it is parallel too. Such a stage reads the output queue of the thread with
  the same number in the stage before.
3. `inputQueue`, `outputQueue`: the queue a stage reads from and writes to.
  They depend on whether the stage and the stage before or after it are
  parallel.
4. `enqueueLines`: the lines that pass a task on to the next stage.
5. `terminateOutput`: the lines that terminate the output queues at the end.

## src/URTSCodeGen.cpp

It contains the `urts` code generation part of the tool. How the technique
works is in [urts.md](urts.md).

- `generateURTSFuncs`, `generateURTSChunkedFuncs`: the same as PSDSWP's, with
  `generateURTSStageFunc`.
- `generateURTSSetupDecls`: the same as PSDSWP's, with the URTS state
  (`loop_N_urts`) and without `pattern`.
- `generateURTSSetupCode`: the same as PSDSWP's, but it calls
  `urts_initialize` with the buffer size instead of the queue size, and the
  size of the private struct, because the runtime allocates the private data.
  At the end it calls `urts_release_memory`.

Helpers:

1. `isParallel`: Checks if a stage is parallel.
2. `bufferAction`: the line that passes a task on: `urts_buffer_write` to the
  next stage, or `urts_buffer_release` in the last stage.

## src/PipelightCodeGen.cpp

It contains the `pipelight` code generation part of the tool. How the
technique works is in [pipelight.md](pipelight.md).

- `generatePipelightFuncs`, `generatePipelightChunkedFuncs`: one function for
  every group, with `generatePipelightFunc`.
- `generatePipelightSetupDecls`: the CPU affinity block, the Pipelight state
  (`loop_N_pipelight`), `decoupled_local_threads` and `executed_func` with one
  entry for every group.
- `generatePipelightSetupCode`: calls `pipelight_initialize` with the total
  number of threads, the chunk size, the number of sequential stages and the
  number of groups, fills in the shared data struct, starts and joins the
  threads and calls `pipelight_release_memory`.

Helpers:

1. `isParallel`: Checks if a stage is parallel.
2. `groupStarts`: the first stage of every group. A group starts at stage 0
  and at every sequential stage that comes after a parallel one.
3. `groupEnd`: the stage after the last stage of a group (the start of the
  next group, or the number of stages).
4. `threadsText`: `num_threads(...)`, in parentheses if it is not just a name or
  a number.
5. `groupThreads`: the threads of some stages as text: 1 for a sequential
  stage, `num_threads` for a parallel one (`1 + 1 + num_threads`).
6. `ticketNum`: the ticket of a sequential stage (the number of sequential
  stages before it).
7. `stagesCode`: the stages of a group, with the ticket lines around every
  sequential stage. In the chunked version every stage is in a `for` loop.
8. `taskEnd`: the end of a group: the task is put in the list of the next
  group, or freed in the last group.
9. `generatePipelightFunc`: one function of a group. The first group allocates
  the task, takes a ticket and evaluates the loop condition. The other groups
  take the tasks from the list of the group before. A group with only one
  thread doesn't need the tickets.

## src/PipeliteCodeGen.cpp

It contains the `pipelite` code generation part of the tool. How the technique
works is in [pipelite.md](pipelite.md).

- `generatePipeliteFunc`, `generatePipeliteChunkedFunc`: the same as Static's,
  but a dependent stage pragma suspends the iteration instead of waiting, and
  the end of the body is followed by `suspendBlock`.
- `generatePipeliteSetupDecls`: the same as Static's, with the Pipelite state
  (`loop_N_pipelite`).
- `generatePipeliteSetupCode`: the same as Static's, but it calls
  `pipelite_initialize` with the throttling value, and
  `pipelite_release_memory`.

Helpers:

1. `resumeSwitch`: the `switch` on `stage_sign` that jumps back to the stage
  pragma where an iteration stopped. It has a `case` for the loop condition
  and for every dependent stage pragma.
2. `suspendBlock`: the code after the loop body: complete the iteration, or
  suspend it and try once more with `resumeSwitch`.
