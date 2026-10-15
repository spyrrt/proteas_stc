#include "ASTVisitor.h"
#include "LBPPCodeGen.h"
#include "StageAnalysis.h"

#include "clang/AST/ASTContext.h"
#include "clang/Basic/SourceLocation.h"
#include "clang/Basic/SourceManager.h"
#include "llvm/Support/raw_ostream.h"

#include <string>

using namespace clang;

static bool clauseGiven(const std::string &value, const std::string &name,
                        const std::string &where) {
  if (!value.empty())
    return true;
  llvm::errs() << where << ": error: missing " << name << "(...) clause\n";
  return false;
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

bool ProteasASTVisitor::VisitFunctionDecl(FunctionDecl *func) {
  currentFunction = func;
  return true;
}

bool ProteasASTVisitor::VisitWhileStmt(WhileStmt *loop) {
  std::vector<ProteasPragma> loopPragmas = pragmasAbove(loop->getBeginLoc());
  if (loopPragmas.empty())
    return true;

  SourceManager &sm = theRewriter.getSourceMgr();
  SourceLocation loopStart = loop->getBeginLoc();
  std::string where = sm.getFilename(loopStart).str() + ":" +
                      std::to_string(sm.getSpellingLineNumber(loopStart));

  if (loopPragmas[0].technique != "lbpp") {
    llvm::errs() << where << ": warning: technique '"
                 << loopPragmas[0].technique
                 << "' is not supported, loop left unchanged\n";
    return true;
  }

  ProteasLoop info = analyzeLoop(loop, loopPragmas, pragmas, sm);

  bool sharedOK = allVarsFound(info.sharedNames, info.sharedVars, where);
  bool privateOK = allVarsFound(info.privateNames, info.privateVars, where);
  bool threadsOK = clauseGiven(info.numThreads, "num_threads", where);
  bool chunkOK = clauseGiven(info.chunkSize, "chunk_size", where);
  bool bodyOK = isa<CompoundStmt>(loop->getBody());
  if (!bodyOK)
    llvm::errs() << where << ": error: the loop body must be a { } block\n";
  if (!sharedOK || !privateOK || !threadsOK || !chunkOK || !bodyOK)
    return true;

  loopCount++;
  if (loopCount == 1) {
    SourceLocation fileStart = sm.getLocForStartOfFile(sm.getMainFileID());
    theRewriter.InsertText(
        fileStart,
        "#ifdef PROTEAS_CPU_AFFINITIES\n"
        "#ifndef __cplusplus\n"
        "#define _GNU_SOURCE\n"
        "#include <sched.h>\n"
        "#endif\n"
        "#endif\n\n"
        "#include <stdlib.h>\n#include <proteas_rts.h>\n#include <lbpp.h>\n\n",
        true, true);
  }

  ASTContext &context = currentFunction->getASTContext();
  std::string code = generateDataStructs(info, loopCount, context) +
                     generateFunc(info, loopCount, context) +
                     generateChunkedFunc(info, loopCount, context);
  theRewriter.InsertText(currentFunction->getBeginLoc(), code, true, true);

  auto *body = cast<CompoundStmt>(currentFunction->getBody());
  SourceLocation afterBrace = body->getLBracLoc().getLocWithOffset(1);
  theRewriter.InsertText(afterBrace, generateSetupDecls(info, loopCount), true,
                         false);
  SourceRange loopRange(loopPragmas[0].loc, loop->getEndLoc());
  theRewriter.ReplaceText(loopRange, generateSetupCode(info, loopCount));

  return true;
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
