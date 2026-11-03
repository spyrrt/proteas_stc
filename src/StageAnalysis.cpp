#include "StageAnalysis.h"
#include "PragmaProteas.h"

#include "clang/AST/Expr.h"
#include "clang/AST/RecursiveASTVisitor.h"

using namespace clang;

static SourceLocation fileLoc(Stmt *stmt, SourceManager &sm) {
  SourceLocation loc = stmt->getBeginLoc();
  if (loc.isMacroID())
    loc = sm.getExpansionLoc(loc);
  return loc;
}

namespace {

class VarUseCollector : public RecursiveASTVisitor<VarUseCollector> {
public:
  std::vector<VarDecl *> vars;

  bool VisitDeclRefExpr(DeclRefExpr *ref) {
    if (auto *var = dyn_cast<VarDecl>(ref->getDecl()))
      vars.push_back(var);
    return true;
  }
};
} // namespace

static VarDecl *findVar(const std::vector<VarDecl *> &vars,
                        const std::string &name) {
  for (VarDecl *var : vars) {
    if (var->getName() == name)
      return var;
  }
  return nullptr;
}

static std::string stageBefore(SourceLocation from, SourceLocation to,
                               const std::vector<ProteasPragma> &pragmas,
                               SourceManager &sm) {
  std::string stage;

  for (const ProteasPragma &pragma : pragmas) {
    if (!sm.isBeforeInTranslationUnit(from, pragma.loc) ||
        !sm.isBeforeInTranslationUnit(pragma.loc, to))
      continue;

    for (const ProteasClause &clause : pragma.clauses) {
      if (isStageClause(pragma.technique, clause.name))
        stage = clause.name;
    }
  }
  return stage;
}

ProteasLoop analyzeLoop(WhileStmt *loop,
                        const std::vector<ProteasPragma> &loopPragmas,
                        const std::vector<ProteasPragma> &pragmas,
                        SourceManager &sm) {
  ProteasLoop result;

  for (const ProteasPragma &pragma : loopPragmas) {
    for (const ProteasClause &clause : pragma.clauses) {
      if (clause.name == "num_threads" && !clause.args.empty()) {
        result.numThreads = clause.args[0];
      } else if (clause.name == "chunk_size" && !clause.args.empty()) {
        result.chunkSize = clause.args[0];
      } else if (clause.name == "shared") {
        for (const std::string &name : clause.args)
          result.sharedNames.push_back(name);
      } else if (clause.name == "private") {
        for (const std::string &name : clause.args)
          result.privateNames.push_back(name);
      }
    }
  }

  VarUseCollector collector;
  collector.TraverseStmt(loop);
  for (const std::string &name : result.sharedNames)
    result.sharedVars.push_back(findVar(collector.vars, name));
  for (const std::string &name : result.privateNames)
    result.privateVars.push_back(findVar(collector.vars, name));

  Stage condition;
  condition.type = StageType::Sequential;
  condition.stmts.push_back(loop->getCond());
  result.stages.push_back(condition);

  auto *compound = dyn_cast<CompoundStmt>(loop->getBody());
  if (!compound)
    return result;

  SourceLocation prev = compound->getLBracLoc();
  for (Stmt *stmt : compound->body()) {
    SourceLocation loc = fileLoc(stmt, sm);
    std::string type = stageBefore(prev, loc, pragmas, sm);

    if (!type.empty()) {
      Stage stage;
      stage.type = (type == "parallel" || type == "independent")
                       ? StageType::Parallel
                       : StageType::Sequential;
      result.stages.push_back(stage);
    }
    result.stages.back().stmts.push_back(stmt);
    prev = loc;
  }
  return result;
}
