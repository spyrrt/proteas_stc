#include "ASTVisitor.h"
#include "CodeGen.h"
#include "LBPPCodeGen.h"
#include "PSDSWPCodeGen.h"
#include "PipelightCodeGen.h"
#include "PipeliteCodeGen.h"
#include "StageAnalysis.h"
#include "StaticCodeGen.h"
#include "URTSCodeGen.h"

#include "clang/AST/ASTContext.h"
#include "clang/AST/Decl.h"
#include "clang/AST/Stmt.h"
#include "clang/Basic/SourceLocation.h"
#include "clang/Basic/SourceManager.h"
#include "clang/Lex/Lexer.h"
#include "llvm/Support/raw_ostream.h"

#include <algorithm>
#include <string>

using namespace clang;

static bool clauseGiven(const std::string &value, const std::string &name,
                        const std::string &where) {
  if (!value.empty())
    return true;
  llvm::errs() << where << ": error: missing " << name << "(...) clause\n";
  return false;
}

static bool bodyChecked(const ProteasLoop &info, SourceManager &sm) {
  for (SourceLocation loc : info.nestedStagePragmas)
    llvm::errs() << sm.getFilename(loc) << ":" << sm.getSpellingLineNumber(loc)
                 << ": error: stage pragmas inside an if or a loop are not "
                    "supported\n";
  for (Stmt *stmt : info.jumps) {
    SourceLocation loc = sm.getExpansionLoc(stmt->getBeginLoc());
    std::string kind = isa<BreakStmt>(stmt)      ? "break"
                       : isa<ContinueStmt>(stmt) ? "continue"
                       : isa<ReturnStmt>(stmt)   ? "return"
                                                 : "goto";
    llvm::errs() << sm.getFilename(loc) << ":" << sm.getSpellingLineNumber(loc)
                 << ": error: '" << kind
                 << "' is not allowed in a proteas loop\n";
  }
  for (VarDecl *var : info.crossStageVars) {
    SourceLocation loc = sm.getExpansionLoc(var->getLocation());
    llvm::errs() << sm.getFilename(loc) << ":" << sm.getSpellingLineNumber(loc)
                 << ": error: '" << var->getName()
                 << "' is declared in one stage and used in another, declare "
                    "it before the loop and add it to private(...)\n";
  }
  return info.nestedStagePragmas.empty() && info.jumps.empty() &&
         info.crossStageVars.empty();
}

static bool noLocalThreads(const std::string &numThreads,
                           FunctionDecl *function, const std::string &technique,
                           const std::string &where) {
  std::vector<std::string> names = localVarsIn(numThreads, function->getBody());
  for (const std::string &name : names)
    llvm::errs() << where << ": error: '" << name << "' is a local variable, "
                 << technique << " can't use it in num_threads(...)\n";
  return names.empty();
}

static bool allVarsFound(const std::vector<std::string> &names,
                         const std::vector<VarDecl *> &vars,
                         const std::string &where) {
  bool found = true;
  for (size_t i = 0; i < names.size(); i++) {
    if (!vars[i]) {
      llvm::errs() << where << ": error: '" << names[i]
                   << "' is not used in the loop\n";
      found = false;
    }
  }
  return found;
}

static bool notBoth(const std::vector<std::string> &sharedNames,
                    const std::vector<std::string> &privateNames,
                    const std::string &where) {
  bool ok = true;
  for (const std::string &name : sharedNames) {
    if (std::find(privateNames.begin(), privateNames.end(), name) !=
        privateNames.end()) {
      llvm::errs() << where << ": error: '" << name
                   << "' is both shared and private\n";
      ok = false;
    }
  }
  return ok;
}

bool ProteasASTVisitor::VisitFunctionDecl(FunctionDecl *func) {
  currentFunction = func;
  return true;
}

bool ProteasASTVisitor::VisitWhileStmt(WhileStmt *loop) {
  std::vector<ProteasPragma> loopPragmas = pragmasAbove(loop->getBeginLoc());
  if (loopPragmas.empty())
    return true;

  SourceManager &sm = theRewriter.getSourceMgr();

  for (size_t i = 0; i < pragmas.size(); i++) {
    if (!sm.isBeforeInTranslationUnit(pragmas[i].loc, loopPragmas[0].loc) &&
        sm.isBeforeInTranslationUnit(pragmas[i].loc, loop->getEndLoc()))
      usedPragmas.insert(i);
  }

  foundLoops.push_back({loop, currentFunction, loopPragmas});
  return true;
}

void ProteasASTVisitor::transformLoops() {
  const std::vector<std::string> techniques = {
      "pipelite", "static", "pipelight", "lbpp", "psdswp", "urts"};

  SourceManager &sm = theRewriter.getSourceMgr();
  for (const FoundLoop &found : foundLoops) {
    const std::string &technique = found.loopPragmas[0].technique;
    if (std::find(techniques.begin(), techniques.end(), technique) ==
        techniques.end()) {
      SourceLocation loc = found.loop->getBeginLoc();
      llvm::errs() << sm.getFilename(loc) << ":"
                   << sm.getSpellingLineNumber(loc)
                   << ": warning: unknown technique '" << technique
                   << "', loop left unchanged\n";
    }
  }

  for (const std::string &technique : techniques) {
    for (const FoundLoop &found : foundLoops) {
      if (found.loopPragmas[0].technique == technique) {
        transformLoop(found);
        loopId++;
      }
    }
  }
}

void ProteasASTVisitor::transformLoop(const FoundLoop &found) {
  WhileStmt *loop = found.loop;
  const std::vector<ProteasPragma> &loopPragmas = found.loopPragmas;
  SourceManager &sm = theRewriter.getSourceMgr();

  SourceLocation loopStart = loop->getBeginLoc();
  std::string where = sm.getFilename(loopStart).str() + ":" +
                      std::to_string(sm.getSpellingLineNumber(loopStart));

  FunctionDecl *function = found.function;
  auto *functionBody = cast<CompoundStmt>(function->getBody());
  if (std::find(functionBody->body_begin(), functionBody->body_end(), loop) ==
      functionBody->body_end()) {
    llvm::errs() << where
                 << ": error: the loop must be directly in the function body\n";
    return;
  }

  CharSourceRange loopRange =
      CharSourceRange::getTokenRange(loopPragmas[0].loc, loop->getEndLoc());
  loopCode[loop] =
      "\t" +
      Lexer::getSourceText(loopRange, sm, theRewriter.getLangOpts()).str() +
      "\n";

  if (loopPragmas[0].technique != "lbpp" &&
      loopPragmas[0].technique != "static" &&
      loopPragmas[0].technique != "psdswp" &&
      loopPragmas[0].technique != "urts" &&
      loopPragmas[0].technique != "pipelight" &&
      loopPragmas[0].technique != "pipelite") {
    llvm::errs() << where << ": warning: technique '"
                 << loopPragmas[0].technique
                 << "' is not supported, loop left unchanged\n";
    return;
  }

  ProteasLoop info = analyzeLoop(loop, loopPragmas, pragmas, sm);

  bool loopBodyOK = bodyChecked(info, sm);
  bool sharedOK = allVarsFound(info.sharedNames, info.sharedVars, where);
  bool privateOK = allVarsFound(info.privateNames, info.privateVars, where);
  bool bothOK = notBoth(info.sharedNames, info.privateNames, where);
  bool threadsOK = clauseGiven(info.numThreads, "num_threads", where);
  bool chunkOK = clauseGiven(info.chunkSize, "chunk_size", where);
  bool bodyOK = isa<CompoundStmt>(loop->getBody());
  bool psdswpOK = true;
  bool urtsOK = true;
  bool pipeliteOK = true;
  bool localThreadsOK = true;

  if (loopPragmas[0].technique == "psdswp" ||
      loopPragmas[0].technique == "urts")
    localThreadsOK = noLocalThreads(info.numThreads, function,
                                    loopPragmas[0].technique, where);

  if (loopPragmas[0].technique == "psdswp") {
    bool queueOK = clauseGiven(info.queueSize, "queue_size", where);
    bool stageCountOK = info.stages.size() > 1;
    psdswpOK = queueOK && stageCountOK;
    if (!stageCountOK)
      llvm::errs() << where
                   << ": error: psdswp needs at least one stage pragma\n";
  }

  if (loopPragmas[0].technique == "urts") {
    bool bufferOK = clauseGiven(info.bufferSize, "buffer_size", where);
    urtsOK = bufferOK;
  }

  if (loopPragmas[0].technique == "pipelite") {
    bool throttlingOK = clauseGiven(info.throttling, "throttling", where);
    pipeliteOK = throttlingOK;
  }

  if (!bodyOK)
    llvm::errs() << where << ": error: the loop body must be a { } block\n";

  if (!loopBodyOK || !sharedOK || !privateOK || !bothOK || !threadsOK ||
      !chunkOK || !psdswpOK || !urtsOK || !pipeliteOK || !bodyOK ||
      !localThreadsOK)
    return;

  ASTContext &context = function->getASTContext();
  codeBefore[function] += generateDataStructs(info, loopId, context);
  if (loopPragmas[0].technique == "pipelite") {
    codeBefore[function] += generatePipeliteFunc(info, loopId, context);
    codeBefore[function] += generatePipeliteChunkedFunc(info, loopId, context);
    setupDecls[function] += generatePipeliteSetupDecls(info, loopId);
    loopCode[loop] = generatePipeliteSetupCode(info, loopId);
    headers.insert("#include <pipelite.h>");
    return;
  }
  if (loopPragmas[0].technique == "pipelight") {
    codeBefore[function] += generatePipelightFuncs(info, loopId, context);
    codeBefore[function] +=
        generatePipelightChunkedFuncs(info, loopId, context);
    setupDecls[function] += generatePipelightSetupDecls(info, loopId);
    loopCode[loop] = generatePipelightSetupCode(info, loopId);
    headers.insert("#include <pipelight.h>");
    return;
  }
  if (loopPragmas[0].technique == "urts") {
    codeBefore[function] += generateURTSFuncs(info, loopId, context);
    codeBefore[function] += generateURTSChunkedFuncs(info, loopId, context);
    setupDecls[function] += generateURTSSetupDecls(info, loopId);
    loopCode[loop] = generateURTSSetupCode(info, loopId);
    headers.insert("#include <urts.h>");
    return;
  }
  if (loopPragmas[0].technique == "psdswp") {
    codeBefore[function] += generatePSDSWPFuncs(info, loopId, context);
    codeBefore[function] += generatePSDSWPChunkedFuncs(info, loopId, context);
    setupDecls[function] += generatePSDSWPSetupDecls(info, loopId);
    loopCode[loop] = generatePSDSWPSetupCode(info, loopId);
    headers.insert("#include <psdswp.h>");
    return;
  }
  if (loopPragmas[0].technique == "static") {
    codeBefore[function] += generateStaticFunc(info, loopId, context);
    codeBefore[function] += generateStaticChunkedFunc(info, loopId, context);
    setupDecls[function] += generateStaticSetupDecls(info, loopId);
    loopCode[loop] = generateStaticSetupCode(info, loopId);
    headers.insert("#include <static.h>");
    return;
  }

  codeBefore[function] += generateLBPPFunc(info, loopId, context);
  codeBefore[function] += generateLBPPChunkedFunc(info, loopId, context);
  setupDecls[function] += generateLBPPSetupDecls(info, loopId);
  loopCode[loop] = generateLBPPSetupCode(info, loopId);
  headers.insert("#include <lbpp.h>");
}

std::string ProteasASTVisitor::printFunction(FunctionDecl *func,
                                             ASTContext &context) {
  SourceManager &sm = theRewriter.getSourceMgr();
  auto *body = cast<CompoundStmt>(func->getBody());

  CharSourceRange headerRange =
      CharSourceRange::getCharRange(func->getBeginLoc(), body->getLBracLoc());
  std::string code =
      Lexer::getSourceText(headerRange, sm, theRewriter.getLangOpts())
          .rtrim()
          .str() +
      "\n{\n";
  if (setupDecls.count(func))
    code += setupDecls[func] + "\n";

  ProteasLoop noRenames;
  std::vector<std::string> parts;
  std::vector<Stmt *> group;
  for (Stmt *stmt : body->body()) {
    auto *loop = dyn_cast<WhileStmt>(stmt);
    if (loop && loopCode.count(loop)) {
      if (!group.empty())
        parts.push_back(stmtLines(group, 0, "\t", noRenames, "", context));
      group.clear();
      parts.push_back(loopCode[loop]);
    } else {
      group.push_back(stmt);
    }
  }
  if (!group.empty())
    parts.push_back(stmtLines(group, 0, "\t", noRenames, "", context));

  for (size_t i = 0; i < parts.size(); i++) {
    if (i > 0)
      code += "\n";
    code += parts[i];
  }
  return code + "}\n";
}

std::string ProteasASTVisitor::printFile(ASTContext &context) {
  SourceManager &sm = theRewriter.getSourceMgr();
  const LangOptions &langOpts = theRewriter.getLangOpts();
  std::string code;

  if (!codeBefore.empty()) {
    code += "#ifdef PROTEAS_CPU_AFFINITIES\n"
            "#ifndef __cplusplus\n"
            "#define _GNU_SOURCE\n"
            "#include <sched.h>\n"
            "#endif\n"
            "#endif\n\n"
            "#include <time.h>\n"
            "#include <sys/time.h>\n"
            "#include <stdio.h>\n"
            "#include <stdlib.h>\n"
            "#include <unistd.h>\n";
    if (std::find(includes.begin(), includes.end(),
                  "#include <proteas_rts.h>") == includes.end())
      code += "#include <proteas_rts.h>\n";
    for (const std::string &header : headers) {
      if (std::find(includes.begin(), includes.end(), header) == includes.end())
        code += header + "\n";
    }
  }
  for (const std::string &include : includes)
    code += include + "\n";

  std::vector<std::string> parts;
  bool lastWasDecl = false;
  SourceLocation lastBegin, lastEnd;
  size_t nextDefine = 0;
  for (Decl *decl : context.getTranslationUnitDecl()->decls()) {
    SourceLocation begin = sm.getExpansionLoc(decl->getBeginLoc());
    if (decl->isImplicit() || !sm.isWrittenInMainFile(begin))
      continue;

    while (nextDefine < defines.size() &&
           sm.isBeforeInTranslationUnit(defines[nextDefine].loc, begin)) {
      parts.push_back(defines[nextDefine].text + "\n");
      nextDefine++;
      lastWasDecl = false;
    }

    auto *func = dyn_cast<FunctionDecl>(decl);
    if (func && func->doesThisDeclarationHaveABody()) {
      parts.push_back(codeBefore[func] + printFunction(func, context));
      lastWasDecl = false;
      continue;
    }

    SourceLocation end = sm.getExpansionLoc(decl->getEndLoc());
    bool overlaps =
        lastWasDecl && !sm.isBeforeInTranslationUnit(lastEnd, begin);
    if (overlaps) {
      if (sm.isBeforeInTranslationUnit(lastBegin, begin))
        begin = lastBegin;
      if (sm.isBeforeInTranslationUnit(end, lastEnd))
        end = lastEnd;
    }
    CharSourceRange range = CharSourceRange::getTokenRange(begin, end);
    std::string text = Lexer::getSourceText(range, sm, langOpts).str() + ";\n";
    if (overlaps)
      parts.back() = text;
    else
      parts.push_back(text);
    lastWasDecl = true;
    lastBegin = begin;
    lastEnd = end;
  }
  for (; nextDefine < defines.size(); nextDefine++)
    parts.push_back(defines[nextDefine].text + "\n");

  for (size_t i = 0; i < parts.size(); i++)
    code += "\n" + parts[i];
  return code;
}

std::vector<ProteasPragma> ProteasASTVisitor::pragmasAbove(SourceLocation loc) {
  SourceManager &sm = theRewriter.getSourceMgr();
  FileID file = sm.getFileID(loc);
  unsigned line = sm.getSpellingLineNumber(loc);

  std::vector<ProteasPragma> result;
  bool found = true;
  while (found && line > 1) {
    line--;
    found = false;
    for (const ProteasPragma &pragma : pragmas) {
      if (sm.getFileID(pragma.loc) == file &&
          sm.getSpellingLineNumber(pragma.loc) == line) {
        result.insert(result.begin(), pragma);
        found = true;
      }
    }
  }
  return result;
}

void ProteasASTVisitor::warnUnusedPragmas() {
  SourceManager &sm = theRewriter.getSourceMgr();
  for (size_t i = 0; i < pragmas.size(); i++) {
    if (usedPragmas.count(i))
      continue;
    SourceLocation loc = pragmas[i].loc;
    llvm::errs() << sm.getFilename(loc) << ":" << sm.getSpellingLineNumber(loc)
                 << ": warning: no while loop found after the pragma, "
                    "pragma ignored\n";
  }
}
