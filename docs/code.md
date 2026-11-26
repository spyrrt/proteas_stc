# Source files

`main.cpp` starts everything, the pragma handler and the directive collector
run while the file is read, the visitor runs once a function has been parsed,
and for every loop the visitor calls the stage analysis, the checks and then
the code generator. At the end the visitor prints the whole file.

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
2. When reading starts (CreateASTConsumer): it creates the consumer, which
  will receive the code once it's parsed and pass it to the visitor. It gives
  it the SourceManager and the language options of the file.

It also owns the things that have to last for the whole file:

- pragmas: the list where the handler saves every `#pragma proteas` it finds.
- includes, defines: the lists where the directive collector saves the
  `#include` and `#define` lines of the file.

### DirectiveCollector

The Preprocessor calls its methods for the preprocessor lines it reads.

1. `InclusionDirective`: saves every `#include` line as text, with `<>` or `""`.
2. `MacroDefined`: saves every `#define` line as it is written, from the start
  of the line to the end of the definition, with its position.
3. `If`, `Ifdef`, `Ifndef`: print a warning that these lines are not copied.

### ProteasASTConsumer

It receives the parsed code from Clang and passes it on to the visitor.

1. The constructor creates the visitor and gives it the SourceManager, the
  language options and the three lists from ProteasFrontendAction. The
  consumer owns the visitor.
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

One whole pragma line: the technique, the list of clauses and its location.

### ProteasPragmaHandler

The object that catches the `#pragma proteas` lines while Clang reads the file.

1. The constructor informs Clang of the name `proteas` so the Preprocessor sends
  only the `#pragma proteas` lines to the handler.
2. It saves a reference to the pragmas list owned by ProteasFrontendAction.

## src/PragmaProteas.cpp

It reads the rest of a `#pragma proteas` line one word at a time, fills in a
ProteasPragma with what it finds, and saves it in the pragmas list.

- The introducer is the information Clang passes about the pragma.
- The words are read without expanding macros.
- `depth` counts the open parentheses inside the clause.
- A space is put back between two words if there was one in the file.
- For a pragma with an unknown clause name it prints a warning. The clause is
  still saved, the other parts of the tool just don't use it.
- A broken pragma with a missing `)` gives a warning.
- - it can't be an error: the pragma is read before the loops exist, so at
    that point there is no loop to leave unchanged
- - the rest of the line is read as the argument of that clause, so a later
    check fails (for example a missing clause) and that error leaves the loop
    unchanged. If the clause was the last one on the line, nothing is lost and
    the loop is transformed.

## src/Techniques.cpp

What the tool needs to know about the six techniques, in one table.

- `Technique`: one row of the table:
- - `name`
- - `sequential`, `parallel`: the stage pragmas of the technique
    (`sequential`/`parallel`, or `dependent`/`independent`)
- - `extraClause`: the clause only this technique has (`queue_size`,
    `buffer_size`, `throttling`), "" if none
- - `dynamicStages`: stage pragmas can be anywhere in the loop and have an
    argument (`static`, `pipelite`)
- - `localThreads`: `num_threads` is also copied into `local_threads`, so it
    can't use a local variable (`psdswp`, `urts`)
- - `stageThreads`: every parallel stage gets `num_threads` threads of its own
    (`psdswp`, `urts`, `pipelight`). Otherwise `num_threads` is the number of
    threads of the whole loop.
- `techniques`: the table, in the order the loops are transformed and
  numbered: pipelite, static, pipelight, lbpp, psdswp, urts.
- `findTechnique`: the row of a technique name, `nullptr` if there is none.
- `knownClause`: Checks if a clause name belongs to the technique: the loop
  clauses, the technique's own clause and its stage pragmas. For an unknown
  technique it always returns true, the loop gets its own warning.
- `isStageClause`: Checks if a name is a stage pragma of the technique.

## src/Messages.cpp

Every error and warning of the tool is printed here, so they all look the
same: `input.c:11: error: ...`, `input.c:24: warning: ...`.

- `printError`, `printWarning`: print the message with the file name and the
  line of a position. A position inside a macro is turned into the place where
  the macro is used.

## src/ASTVisitor.h

The visitor uses Clang's tree walker to go through the parsed code.

The class passes its own name to `RecursiveASTVisitor`. The compiler then
builds a walker that calls this class's Visit methods directly.

The constructor receives references to the SourceManager (`sm`), the language
options (`langOpts`) and the pragma, include and define lists.

- `currentFunction`: the function it's currently inside.
- `loopId`: the number the next proteas loop gets. It starts at 0.
- `usedPragmas`: the positions in the pragma list of the pragmas that belong to
  a while loop. The rest get a warning at the end.
- `foundLoops`: every while loop with proteas pragmas, in file order. They are
  transformed at the end.
- `loopStructsAndFuncs`: for every function, the generated structs and functions
  that are printed above it.
- `loopSetupDecls`: for every function, the setup declarations that are printed
  right after its `{`.
- `loopCode`: for every proteas loop, what is printed in its place: the setup code,
  or the loop as it was written if it is not transformed.
- `headers`: the includes of the techniques used.

`FoundLoop` is what is saved for every loop: the loop, the function it is in and
the pragmas above it. The function is saved because when the loops are
transformed at the end, currentFunction is the last function of the file.

`DefineLine` is one `#define` line: its text and its position, so it can be
printed in its place among the declarations.

## src/ASTVisitor.cpp

This is where proteas loops are found, numbered, and for each one it analyzes
it, checks it and generates the parallel code. At the end it prints the whole
file.

The loops are first only collected while the walker goes through the file. They
are transformed after the whole file is parsed, because the numbers depend on the
techniques of all the loops in the file.

The input file is not edited. The transformed loops only save their code in
`loopStructsAndFuncs`, `loopSetupDecls` and `loopCode`, and `printFile` uses
them while it prints the file again.

### VisitFunctionDecl

Called by the walker for every function. It just remembers it.

### VisitWhileStmt

Called by the walker for every while loop. Step by step:

1. Looks for pragmas directly above the current while loop. If there are none,
  it is an ordinary loop and it is skipped.
2. Skips the loop if it is inside a proteas loop that was already found. The
  pragma above it is then a stage pragma of that loop.
3. Marks as used every pragma from the first one above the loop to the end of
  the loop, so the stage pragmas inside the loop count too. This happens here,
  because a loop with an error still used its pragmas.
4. Saves the loop in `foundLoops`.

### transformLoop

Transforms one loop, with the number in `loopId`. Step by step:

1. Saves the loop as it is written, with its pragmas, in `loopCode`, so a loop
  that is not transformed is printed as it was.
2. Analyzes the loop (`analyzeLoop`), which gives back a `ProteasLoop` with the
  clauses, the variables and the stages.
3. Checks it (`loopPassesChecks` in `Checks.cpp`). If a check fails, the errors
  are printed and nothing is generated.
4. Generates code with the generators of the technique and saves it:

- - the two structs and the functions of the technique in `loopStructsAndFuncs`
    of the function that contains the loop (`loop_N_func` and
    `loop_N_chunked_func`,
    or a plain and a chunked function for every stage or group)
- - the setup declarations in `loopSetupDecls` of that function
- - the setup code in `loopCode` of the loop, in place of the original text

The generators of every technique are in one table (`generatorsList`): the
plain functions, the chunked functions, the setup declarations and the setup
code. `findGenerators` gives the row of a technique. All generators of a kind
take the same parameters, so they fit in the same column, which is why the
setup declarations of LBPP, Static and Pipelite get `info` without using it.
The header of a technique is always `<name>.h`.

### printFunction

Prints one function of the input file:

1. The header (everything before the `{`) is copied as it is written, then `{`
  on its own line.
2. The setup declarations of the function, if it has any.
3. The statements of the body, with `printStmts` and one tab of indentation. A
  proteas loop is replaced by its `loopCode`. The statements between two loops
  are printed together, so the blank lines between them follow the same rule
  as everywhere else, and there is a blank line before and after every loop.

`printStmts` renames the shared and private variables of the `ProteasLoop` it
gets. Outside a loop nothing must be renamed, so `printFunction` gives
it an empty `ProteasLoop` (`noRenames`), with no shared or private variables.

### printFile

Prints the whole output:

1. If at least one loop was transformed (a technique header was added): the
  CPU affinity block, the five headers (`time.h`, `sys/time.h`, `stdio.h`,
  `stdlib.h`, `unistd.h`), and `proteas_rts.h` and the technique header
  only if the file doesn't include them already.
2. The `#include` lines of the file, from the directive collector.
3. Every top level declaration of the input file, in file order, with one blank
  line before each one:

- - a function with a body: its `loopStructsAndFuncs`, then `printFunction`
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

### pragmaLinesAbove

Finds the pragmas written directly above a loop. It starts at the line above
the while and moves up one line at a time. It stores the pragmas in file order.

The pragmas must be directly above the loop, with no blank lines in between.

## src/Checks.cpp

It contains `loopPassesChecks`, which checks everything the code generation
needs before a loop is transformed.

The checks are the ones in the README, in four groups. Every group is one
function that prints an error for every problem it finds and returns true if
there was none.

1. `loopPlacementOK`: the loop is directly in the function body.
  `printFunction` only replaces the statements of the function body.
2. `clausesOK`: the technique's own clause is given (`num_threads` and
  `chunk_size` have default values). For a technique with `localThreads`,
  `num_threads` has no local variable (`localVarsIn`).
3. `variablesOK`: warns about the names in shared and private that the loop
  doesn't use, and checks that no name is in both, every local variable the
  loop uses is in one of them (`unlistedVars`), and no variable is declared
  in one stage and used in another (`crossStageVars`).
4. `bodyOK`: the body is a `{ }` block (if not, it stops here), nothing jumps
  out of the loop, there are no pragmas of another technique and at least one
  stage pragma. Without dynamic stages the body is split into stages at its
  statements, so every stage pragma must be between two statements, have a
  statement after it and have no argument.

Helpers:

1. `clauseGiven`: Checks if a clause of the pragmas above the loop has a value.
2. `warnUnusedVars`: prints a warning for every name of one clause (`shared` or
  `private`) that the loop doesn't use. `findVariables` has already removed
  these names, so the loop can still be transformed.
3. `isNested`: Checks if a position is inside a statement of the loop body (an
  `if`, a loop, ...), not between two statements.
4. `emptyStage`: Checks if a stage pragma has no statement after it. It gets
  the position of the pragma and of the next stage pragma (or the `}` of the
  body for the last one), and looks for a statement of the body that starts
  between them.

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
- - `condition`: the loop condition
- - `stages`: all the stages in order. stages\[0\] is stage 0: the statements
    before the first stage pragma, maybe none.
- - `numThreads`, `chunkSize`, `queueSize`, `bufferSize`, `throttling`:
    they're strings because the value can be a variable name
- - `sharedNames`, `privateNames`: they're needed for error messages
- - `sharedVars`, `privateVars`: the real variables (VarDecl *). They're in the
    same order as the names.
- - `unusedShared`, `unusedPrivate`: the names of shared and private that the
    loop doesn't use. They're removed from the lists above, and `Checks.cpp`
    warns about them.
- - `loopBody`: the `{ }` block of the loop
- - `stagePragmas`: every stage pragma of the loop body, in file order, also
    the ones inside an `if` or a loop
- - `pragmaCode`, `startsWithBlock`: the code printed in place of every stage
    pragma, and if that code starts with a block. They're empty in
    `analyzeLoop`. A generator fills them in a copy of the `ProteasLoop`
    (only Static and Pipelite).
- - `jumps`, `crossStageVars`, `unlistedVars`, `otherPragmas`: what the
    analysis found. `Checks.cpp` prints them as errors.

## src/StageAnalysis.cpp

It contains analyzeLoop, which takes one proteas loop and fills in the
ProteasLoop results, plus the small helpers it uses.

### analyzeLoop

It saves the condition and adds stage 0, and calls one small function for
every step. Steps 3-7 need the `{ }` block of the body, so without it they are
skipped.

1. `readClauses`: sorts every clause above the loop into its field by its
  name. Unknown clause names are ignored (the pragma handler has already warned
  about them).
2. `findVariables`: collects every variable the loop uses. For each name in
  shared and private it looks for a variable with that name, and moves the
  names it doesn't find to `unusedShared` and `unusedPrivate`
  (`keepOnlyUsedVarNames`). The local variables and parameters that the loop
  uses, that are not declared in it and are in neither list go to `unlistedVars`.
3. `findStagePragmas`: every stage pragma inside the loop body, in file order,
  with its type and argument, also the ones inside an `if` or a loop. The
  pragmas of another technique go to `otherPragmas`.
4. `splitStages`: goes through the statements of the body. If a stage pragma
  comes after the start of the statement before, the statement starts a new
  stage; the last such pragma gives the type. The statements before the first
  stage pragma belong to stage 0.
5. `findJumps`: the `break`, `continue`, `return` and `goto` that leave the
  loop. A `goto` to a label inside the loop body doesn't leave it.
6. `findCrossStageVars`: the variables that are declared in one stage and used
  in another.
7. `setDefaults`: the default values of the clauses that are not given.
  `chunk_size` is 1. `num_threads` is text the generated code computes when it
  runs, from the number of cores (`sysconf(_SC_NPROCESSORS_ONLN)`): the cores
  for a technique without `stageThreads`, otherwise (cores - sequential
  stages) / parallel stages, at least 1, so the threads of all the stages fit
  in the cores. It counts the stages, so it runs after `splitStages`.

### localVarsIn

Returns the names in a piece of text (the `num_threads` clause) that are
variables declared in the function body. `Checks.cpp` uses it.

1. Collects every variable declared in the body.
2. Reads the text one character at a time and builds a name from letters,
  digits and `_`. Any other character ends the name.
3. Keeps the name if it doesn't start with a digit (a number), is one of the
  collected variables, and is not in the result already.

It works on the text, because the arguments of a pragma are saved as text and
Clang never parses them.

It can't handle:

- A name that is a global variable and also a local variable somewhere in the
  function: it is reported as local.
- A struct member: `cfg.n` gives the names `cfg` and `n`, so `n` is reported if
  there is a local variable `n`.
- - both only give a wrong error, never wrong code

### Helpers (StageAnalysis)

1. `VarUseCollector`: A second, tiny visitor that collects every variable a piece
  of code uses. For every mention of a name, it follows the pointer to the
  declaration and keeps it if it's a variable.
2. `findVar`: Searches the collected variables for one with the given name.
  It returns `nullptr` if there is no match.
3. `VarDeclCollector`: like `VarUseCollector`, but it collects the variables
  that a piece of code declares.
4. `JumpCollector`: collects every `break`, `continue`, `return` and `goto`
  that leaves the loop. It counts how deep it is inside loops and `switch`
  statements of the body: a `break` there leaves only that loop or `switch`,
  and a `continue` inside a loop of the body is fine too. It also collects the
  labels of the body, so `findJumps` can keep only the `goto`s to labels
  outside the loop.
5. `contains`: Checks if a variable, or a name, is in a list. It is declared in
  `StageAnalysis.h`, because `Checks.cpp`, `StmtPrinter.cpp` and `ASTVisitor.cpp`
  use it too.
6. `keepOnlyUsedVarNames`: keeps the names of one clause whose variable the loop
  uses, with their variables in the same order, and moves the others to a list
  of unused names.

## src/StmtPrinter.cpp

It prints the code of the user again, in one style: one statement as text
(`stmtText`), and whole statements and blocks (the statement printer). The
generators and `printFunction` use it.

### stmtText

Returns the text of a statement on one line, with the shared and private
variables renamed and the spaces put back by fixed rules (`spaceBetween`).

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

These functions print the statements in one fixed style. The structure
(`if`, `{ }`, blank lines) is written by the tool, the expressions inside are
copied with `stmtText`, so the renaming still works and macros stay as
written. Every function returns the text with its indentation,
one line per line of output.

- `printStmt`: prints one statement.
- - a simple statement (an assignment, a call, `return`, ...) is one line, with
    a `;` if it needs one: `up = i++;` becomes `pd->up = (*sd->i)++;`
- - a statement with a body (`if`, `else`, `while`, `for`, `do`, `switch`,
    `case`, `default`) prints its own line (`if (pd->up % 2)`) and then its
    body with `printBody`. An `else if` is printed on one line.
- - a label prints `name:` on its own line and then its statement with
    `printStmtWithPragmas`.
- `printBody`: prints the body of such a statement: `{`, the inside one tab
  deeper, `}`.
- - if the body is a `{ }` block in the file, the inside comes from
    `printBlockStmts`
- - if not (`if (x) y = 1;`), the body is one statement. It prints `{ }`
    around it, and the statement with `printStmtWithPragmas`. It also gets the
    position where the header of the statement ends (the `)` of an `if`, the
    `else`, the `:` of a `case`, ...), so the stage pragmas between there and
    the statement are found.
- `printStmtWithPragmas`: prints one statement with the code of the stage
  pragmas right before it (with `printPragmaCode`), then a blank line if the
  rule asks for one, then the statement with `printStmt`. Used where the file
  has no `{ }` around the statement, and after a label.
- `printStmts`: prints a list of statements with `printStmt`, one after the
  other, with a blank line between two statements if one of them is an `if`,
  `switch`, `case`, a loop or a block. No stage pragmas. Used for the stages of
  LBPP, PSDSWP, URTS and Pipelight (a stage is a list of statements) and for
  the code of a function outside the loops.
- `printBlockStmts`: prints the statements of a `{ }` block like
  `printStmts`, and also the code of every stage pragma (`pragmaCode`) that is
  between two of its statements, with `printPragmaCode`. Static and Pipelite
  print the loop body with it. Without `pragmaCode` it is just `printStmts`.
- - a pragma inside a statement of the block (an `if`, a loop) is not between
    two statements of this block, so it is printed when the body of that
    statement is printed. Every pragma is printed once, at its own depth.
- `printPragmaCode` (in the helpers): the code of the stage pragmas between
  two positions, with the same blank line rule as the statements.

How they call each other:

```text
printBlockStmts (a { } block)
 |- printPragmaCode                 a stage pragma between two statements
 |- printStmt                       every statement of the block
     |- printBody                   the body of an if, loop, case, ...
         |- printBlockStmts         the body is a { } block: one level deeper
         |- printStmtWithPragmas    the body is one statement
             |- printPragmaCode     a stage pragma right before it
             |- printStmt
printStmts (a list of statements)
 |- printStmt
```

`printStmt` is declared above `printStmts`, because they call each other.

Example, the body of a Static loop. Input:

```c
 {
  up = i++;
  if (up % 2)
#pragma proteas static dependent
   h += up;
  else
  {
   h -= up;
#pragma proteas static dependent
   h++;
  }
 }
```

Output in `loop_N_func` (`<pragma code>` stands for the lines of a dependent
stage pragma):

```c
    pd->up = (*sd->i)++;

    if (pd->up % 2)
    {
     <pragma code>
     (*sd->h) += pd->up;
    }
    else
    {
     (*sd->h) -= pd->up;
     <pragma code>
     (*sd->h)++;
    }
```

- - `printBlockStmts` prints the loop body: `up = i++;` and the `if`, with a
    blank line between them because the `if` is a block
- - `printStmt` prints the `if` line and `printBody` its body. The body has no
    `{ }` in the file, so `printBody` adds them and `printStmtWithPragmas`
    prints the pragma code and `h += up;`
- - the `else` has a `{ }`, so its inside comes from `printBlockStmts`: there
    the pragma is between `h -= up;` and `h++;`, so its code goes there

### Helpers (StmtPrinter)

1. `RefCollector`: Keeps every use of a name (the `DeclRefExpr`), because
  `stmtText` needs its position.
2. `OperatorCollector`: collects the positions of the binary operators (also
  the `?` and `:` of `a ? b : c`), the prefix and postfix unary operators and
  the `)` of every cast in a statement.
3. `offsets`: turns a list of locations into positions in the file. Locations
  in other files (the inside of a macro from a header) are left out.
4. `PrintedToken`: one token as it will be printed: its text, if it is a word,
  and what the AST says about it.
5. `spaceBetween`: decides if there is a space between two tokens. The first
  rule that matches decides, so `- -x` keeps its space (`--x` would be a
  decrement).
6. `needsSemicolon`: Checks if a statement needs a `;` after it.
7. `indentLines`: puts the indentation in front of every line of a text that
  is not empty.
8. `printPragmaCode`: prints the code of every stage pragma between two positions,
  with the blank line rule. The generated code counts like a statement: it
  starts with a block if `startsWithBlock` says so, and ends with one if its
  last line is `}`.
9. `renameNames`: renames the shared and private variables in a text that is
  not a statement.
10. `isBlock`: Checks if a statement is an `if`, `switch`, `case`, `default`,
  a loop or a block, the statements that get a blank line before and after
  them.

## src/CodeGen.cpp

It contains the parts of the generated code that more than one technique
uses: the two data structs, small helpers about the stages, and the parts of
the setup code that all techniques share.

### generateDataStructs

- policy: Clang's settings for how to write code as text. It matches the
  input file's language.

1. Writes the struct that all threads share. Each member is a pointer to the variable.
2. Writes the struct that every thread gets its own copy of. The members are
  copies of the actual variables.

The type of every member comes from `typeAsWritten`, so it is written as in the
source. If `typeAsWritten` can't do it, `declare` writes it the way Clang does.

### Helpers (CodeGen)

1. `declare`: Writes a variable declaration as text: a type plus a name. It asks
  Clang to write the type and then put the name where C needs it. Clang writes
  `*const`, the tool writes `* const`, so every `*const` is replaced.
  It is only used when `typeAsWritten` can't write the type.
2. `typeAsWritten`: Writes the type of a variable as in the source, without the
  name. It goes through the pointers of the type (with their `const`) and
  copies the base type from the file. For arrays, function pointers and
  types from a macro it returns "".
3. `loopName`: Returns `loop_N`, the start of every generated name.
4. `isParallel`: Checks if a stage is parallel.
5. `countSequentialStages`: the number of sequential stages before a stage:
  the tokens of LBPP, the ticket of a sequential stage in Pipelight.
6. `bodyEndsWithBlock`: Checks if the last statement of the loop body is a
  block and no stage pragma comes after it (Static and Pipelite chunked).
7. `threadsText`: `num_threads(...)`, in parentheses if it is not just a name
  or a number, so an expression stays one value inside a sum.

### Setup code

The parts of the setup declarations and the setup code that all the techniques
share. `runtime` is the prefix of the runtime: `lbpp`, `staticsched`,
`psdswp`, `urts`, `pipelight`, `pipelite`.

- `setupDeclsStart`: the CPU affinity block, the state of the runtime
  (`loop_N_lbpp`, ...) and the pointer to the shared data.
- `arrayCode`: a C array with its values: `declaration = {a, b, c};`.
- `executedFuncCode`: `executed_func[2]`, the plain and the chunked function,
  for the techniques with one function.
- `executedFuncArrayCode`: `executed_func[count][2]`, a plain and a chunked
  function for every stage or group.
- `setupCodeStart`: the `proteas_rts_initialization` block.
- `setupCodeEnd`: fills in the shared data struct with the addresses of the
  shared variables (`loop_N_sd->args = &args;`), starts the threads, waits for
  them and frees the memory (`<runtime>_release_memory`).

## src/LBPPCodeGen.cpp

It contains the `lbpp` code generation part of the tool. How the technique
works is in [techniques.md](techniques.md#lbpp).

- `generateLBPPFunc`: writes `loop_N_func`.
- `generateLBPPChunkedFunc`: writes `loop_N_chunked_func`.
- `generateLBPPSetupDecls`: the declarations that go right after the `{` of the
  function: `setupDeclsStart` and the list of the two functions
  (`executedFuncCode`).
- `generateLBPPSetupCode`: the code that replaces the loop: `setupCodeStart`,
  `lbpp_initialize` and `setupCodeEnd`. The number of tokens is the number of
  sequential stages (`countSequentialStages`).

## src/StaticCodeGen.cpp

It contains the `static` code generation part of the tool. How the technique
works is in [techniques.md](techniques.md#static).

- `generateStaticFunc`: writes `loop_N_func`. It makes the code of every stage
  pragma (`next_stage_id` + 1 or the argument, `staticsched_update_stage_id`,
  and `staticsched_proceed` for a dependent stage) and prints the whole loop
  body with `printBlockStmts`.
- `generateStaticChunkedFunc`: writes `loop_N_chunked_func`. The `switch` has
  a `case` for the loop condition and one for every stage pragma. The code of
  a stage pragma saves where the iteration stopped, goes on with the next
  iteration of the chunk, and has the labels to jump back to. It starts with
  an `if`, so `startsWithBlock` is set. `bodyEndsWithBlock` decides the blank
  line after the body.
- `generateStaticSetupDecls`: the same declarations as LBPP's, with the Static
  state (`loop_N_staticsched`) instead of the LBPP state.
- `generateStaticSetupCode`: the same as LBPP's, but it calls
  `staticsched_initialize` and `staticsched_release_memory`. There are no
  tokens, so instead of their number it passes the size of the private struct,
  because the runtime allocates the private data.

## src/PSDSWPCodeGen.cpp

It contains the `psdswp` code generation part of the tool. How the technique
works is in [techniques.md](techniques.md#psdswp).

- `generatePSDSWPFuncs`: writes `loop_N_func0`, `loop_N_func1`, ..., one for
  every stage.
- `generatePSDSWPChunkedFuncs`: writes `loop_N_chunked_func0`, ..., one for
  every stage.
- - both call `generatePSDSWPStageFunc` for every stage. It writes one stage
    function, plain or chunked.
- `generatePSDSWPSetupDecls`: `setupDeclsStart`, and the lists `pattern`,
  `local_threads` (`arrayCode`) and `executed_func` (`executedFuncArrayCode`)
  with one entry for every stage. If two parallel stages come
  in a row, also the loop counter `loop_N_j` for the setup code.
- `generatePSDSWPSetupCode`: the same as LBPP's, but it calls
  `psdswp_initialize` with the total number of threads (with `threadsText`),
  the queue size, the number of stages and the lists. For every
  parallel stage right after another parallel stage, it then creates the
  queues that `psdswp_initialize` leaves `NULL`: one pair (`[0]`, `[1]`) for
  every thread of the stage.

Helpers:

1. `parallelAfterParallel`: Checks if a stage is parallel and the stage before
  it is parallel too. Such a stage reads the output queue of the thread with
  the same number in the stage before.
2. `inputQueue`, `outputQueue`: the queue a stage reads from and writes to.
  They depend on whether the stage and the stage before or after it are
  parallel.
3. `enqueueLines`: the lines that pass a task on to the next stage.
4. `terminateOutput`: the lines that terminate the output queues at the end.

## src/URTSCodeGen.cpp

It contains the `urts` code generation part of the tool. How the technique
works is in [techniques.md](techniques.md#urts).

- `generateURTSFuncs`, `generateURTSChunkedFuncs`: the same as PSDSWP's, with
  `generateURTSStageFunc`.
- `generateURTSSetupDecls`: the same as PSDSWP's, with the URTS state
  (`loop_N_urts`) and without `pattern`.
- `generateURTSSetupCode`: the same as PSDSWP's, but it calls
  `urts_initialize` with the buffer size instead of the queue size, and the
  size of the private struct, because the runtime allocates the private data.

Helpers:

1. `bufferAction`: the line that passes a task on: `urts_buffer_write` to the
  next stage, or `urts_buffer_release` in the last stage.

## src/PipelightCodeGen.cpp

It contains the `pipelight` code generation part of the tool. How the
technique works is in [techniques.md](techniques.md#pipelight).

- `generatePipelightFuncs`, `generatePipelightChunkedFuncs`: one function for
  every group, with `generatePipelightFunc`.
- `generatePipelightSetupDecls`: `setupDeclsStart`,
  `decoupled_local_threads` (`arrayCode`) and `executed_func`
  (`executedFuncArrayCode`) with one entry for every group.
- `generatePipelightSetupCode`: `setupCodeStart`, `pipelight_initialize` with
  the total number of threads, the chunk size, the number of sequential stages
  and the number of groups, and `setupCodeEnd`.

Helpers:

1. `groupStarts`: the first stage of every group. A group starts at stage 0
  and at every sequential stage that comes after a parallel one.
2. `groupEnd`: the stage after the last stage of a group (the start of the
  next group, or the number of stages).
3. `groupThreads`: the threads of some stages as text: 1 for a sequential
  stage, `num_threads` for a parallel one (`1 + 1 + num_threads`).
4. `stagesCode`: the stages of a group, with the ticket lines around every
  sequential stage. The ticket of a sequential stage is the number of
  sequential stages before it (`countSequentialStages`). In the chunked
  version every stage is in a `for` loop.
5. `taskEnd`: the end of a group: the task is put in the list of the next
  group, or freed in the last group.
6. `generatePipelightFunc`: one function of a group. The first group allocates
  the task, takes a ticket and evaluates the loop condition. The other groups
  take the tasks from the list of the group before. A group with only one
  thread doesn't need the tickets.

## src/PipeliteCodeGen.cpp

It contains the `pipelite` code generation part of the tool. How the technique
works is in [techniques.md](techniques.md#pipelite).

- `generatePipeliteFunc`, `generatePipeliteChunkedFunc`: the same as Static's,
  but a dependent stage pragma suspends the iteration instead of waiting, and
  the end of the body is followed by `suspendBlock`.
- `generatePipeliteSetupDecls`: the same as Static's, with the Pipelite state
  (`loop_N_pipelite`).
- `generatePipeliteSetupCode`: the same as Static's, but it calls
  `pipelite_initialize` with the throttling value.

Helpers:

1. `proceedOrSuspend`: the proceed of a dependent stage: if the stage can't run
  yet, the tasklet is suspended (`goto suspend_tasklet_N`).
2. `resumeSwitch`: the `switch` on `stage_sign` that jumps back to the stage
  pragma where an iteration stopped. It has a `case` for the loop condition
  and for every dependent stage pragma.
3. `suspendBlock`: the code after the loop body: complete the iteration, or
  suspend it and try once more with `resumeSwitch`.
