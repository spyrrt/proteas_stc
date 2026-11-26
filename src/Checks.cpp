#include "Checks.h"
#include "Messages.h"
#include "StageAnalysis.h"

#include <algorithm>
#include <string>

using namespace clang;

static bool clauseGiven(const std::vector<ProteasPragma> &loopPragmas,
                        const std::string &name) {
  for (const ProteasPragma &pragma : loopPragmas) {
    for (const ProteasClause &clause : pragma.clauses) {
      if (clause.name == name && !clause.args.empty())
        return true;
    }
  }
  return false;
}

static void warnUnusedVars(const std::vector<std::string> &names,
                           const std::string &clause, SourceLocation loc,
                           SourceManager &sm) {
  for (const std::string &name : names)
    printWarning(sm, loc,
                 "'" + name + "' is in " + clause +
                     "(...) but the loop doesn't use it, ignored");
}

static bool isNested(CompoundStmt *body, SourceLocation loc,
                     SourceManager &sm) {
  for (Stmt *stmt : body->body()) {
    SourceLocation begin = sm.getExpansionLoc(stmt->getBeginLoc());
    SourceLocation end = sm.getExpansionLoc(stmt->getEndLoc());
    if (sm.isBeforeInTranslationUnit(begin, loc) &&
        sm.isBeforeInTranslationUnit(loc, end))
      return true;
  }
  return false;
}

static bool emptyStage(CompoundStmt *body, SourceLocation from,
                       SourceLocation to, SourceManager &sm) {
  for (Stmt *stmt : body->body()) {
    SourceLocation begin = sm.getExpansionLoc(stmt->getBeginLoc());
    if (sm.isBeforeInTranslationUnit(from, begin) &&
        sm.isBeforeInTranslationUnit(begin, to))
      return false;
  }
  return true;
}

static bool loopPlacementOK(WhileStmt *loop, FunctionDecl *function,
                            SourceManager &sm) {
  auto *body = cast<CompoundStmt>(function->getBody());
  if (std::find(body->body_begin(), body->body_end(), loop) != body->body_end())
    return true;
  printError(sm, loop->getBeginLoc(),
             "the loop must be directly in the function body");
  return false;
}

static bool clausesOK(const std::vector<ProteasPragma> &loopPragmas,
                      const ProteasLoop &info, const Technique &technique,
                      FunctionDecl *function, SourceLocation loc,
                      SourceManager &sm) {
  bool ok = true;
  if (!technique.extraClause.empty() &&
      !clauseGiven(loopPragmas, technique.extraClause)) {
    printError(sm, loc, "missing " + technique.extraClause + "(...) clause");
    ok = false;
  }

  if (technique.localThreads) {
    for (const std::string &name :
         localVarsIn(info.numThreads, function->getBody())) {
      printError(sm, loc,
                 "'" + name + "' is a local variable, " + technique.name +
                     " can't use it in num_threads(...)");
      ok = false;
    }
  }
  return ok;
}

static bool variablesOK(const ProteasLoop &info, SourceLocation loc,
                        SourceManager &sm) {
  warnUnusedVars(info.unusedShared, "shared", loc, sm);
  warnUnusedVars(info.unusedPrivate, "private", loc, sm);
  bool ok = true;

  for (const std::string &name : info.sharedNames) {
    if (contains(info.privateNames, name)) {
      printError(sm, loc, "'" + name + "' is both shared and private");
      ok = false;
    }
  }

  for (VarDecl *var : info.unlistedVars) {
    printError(sm, loc,
               "'" + var->getName().str() +
                   "' is used in the loop but is not in shared(...) or "
                   "private(...)");
    ok = false;
  }

  for (VarDecl *var : info.crossStageVars) {
    printError(sm, var->getLocation(),
               "'" + var->getName().str() +
                   "' is declared in one stage and used in another, declare it "
                   "before the loop and add it to private(...)");
    ok = false;
  }
  return ok;
}

static bool bodyOK(const ProteasLoop &info, const Technique &technique,
                   SourceLocation loc, SourceManager &sm) {
  if (!info.loopBody) {
    printError(sm, loc, "the loop body must be a { } block");
    return false;
  }

  bool ok = true;
  for (Stmt *jump : info.jumps) {
    std::string kind = isa<BreakStmt>(jump)      ? "break"
                       : isa<ContinueStmt>(jump) ? "continue"
                       : isa<ReturnStmt>(jump)   ? "return"
                                                 : "goto";
    printError(sm, jump->getBeginLoc(),
               "'" + kind + "' can't leave the proteas loop");
    ok = false;
  }

  for (const ProteasPragma &pragma : info.otherPragmas) {
    printError(sm, pragma.loc,
               "the pragma is for " + pragma.technique +
                   ", but the loop uses " + technique.name);
    ok = false;
  }

  if (info.stagePragmas.empty()) {
    printError(sm, loc, "the loop needs at least one stage pragma");
    ok = false;
  }

  if (technique.dynamicStages)
    return ok;

  for (size_t i = 0; i < info.stagePragmas.size(); i++) {
    const StagePragma &pragma = info.stagePragmas[i];
    SourceLocation next = info.loopBody->getRBracLoc();
    if (i + 1 < info.stagePragmas.size())
      next = info.stagePragmas[i + 1].loc;

    if (isNested(info.loopBody, pragma.loc, sm)) {
      printError(sm, pragma.loc,
                 technique.name +
                     " stage pragmas can't be inside an if or a loop");
      ok = false;
    } else if (emptyStage(info.loopBody, pragma.loc, next, sm)) {
      printError(sm, pragma.loc, "the stage pragma has no statement after it");
      ok = false;
    }

    if (!pragma.argument.empty()) {
      printError(sm, pragma.loc,
                 technique.name + " stage pragmas can't have an argument");
      ok = false;
    }
  }
  return ok;
}

bool loopPassesChecks(WhileStmt *loop, FunctionDecl *function,
                      const std::vector<ProteasPragma> &loopPragmas,
                      const ProteasLoop &info, const Technique &technique,
                      SourceManager &sm) {
  SourceLocation loc = loop->getBeginLoc();
  bool ok = loopPlacementOK(loop, function, sm);
  ok = clausesOK(loopPragmas, info, technique, function, loc, sm) && ok;
  ok = variablesOK(info, loc, sm) && ok;
  ok = bodyOK(info, technique, loc, sm) && ok;
  return ok;
}
