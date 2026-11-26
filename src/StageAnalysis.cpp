#include "StageAnalysis.h"
#include "PragmaProteas.h"
#include "Techniques.h"

#include "clang/AST/Decl.h"
#include "clang/AST/Expr.h"
#include "clang/AST/RecursiveASTVisitor.h"

#include "clang/AST/Stmt.h"
#include "llvm/Support/SaveAndRestore.h"

#include <algorithm>
#include <cctype>

using namespace clang;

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

class VarDeclCollector : public RecursiveASTVisitor<VarDeclCollector> {
public:
  std::vector<VarDecl *> vars;

  bool VisitVarDecl(VarDecl *var) {
    vars.push_back(var);
    return true;
  }
};

class JumpCollector : public RecursiveASTVisitor<JumpCollector> {
  using BaseType = RecursiveASTVisitor<JumpCollector>;
  int loops = 0;
  int switches = 0;

public:
  std::vector<Stmt *> jumps;
  std::vector<GotoStmt *> gotos;
  std::vector<LabelDecl *> labels;

  bool TraverseStmt(Stmt *stmt) { return BaseType::TraverseStmt(stmt); }

  bool TraverseWhileStmt(WhileStmt *stmt) {
    llvm::SaveAndRestore<int> inLoop(loops, loops + 1);
    return BaseType::TraverseWhileStmt(stmt);
  }
  bool TraverseForStmt(ForStmt *stmt) {
    llvm::SaveAndRestore<int> inLoop(loops, loops + 1);
    return BaseType::TraverseForStmt(stmt);
  }
  bool TraverseDoStmt(DoStmt *stmt) {
    llvm::SaveAndRestore<int> inLoop(loops, loops + 1);
    return BaseType::TraverseDoStmt(stmt);
  }
  bool TraverseSwitchStmt(SwitchStmt *stmt) {
    llvm::SaveAndRestore<int> inSwitch(switches, switches + 1);
    return BaseType::TraverseSwitchStmt(stmt);
  }

  bool VisitBreakStmt(BreakStmt *stmt) {
    if (loops == 0 && switches == 0)
      jumps.push_back(stmt);
    return true;
  }
  bool VisitContinueStmt(ContinueStmt *stmt) {
    if (loops == 0)
      jumps.push_back(stmt);
    return true;
  }
  bool VisitReturnStmt(ReturnStmt *stmt) {
    jumps.push_back(stmt);
    return true;
  }
  bool VisitGotoStmt(GotoStmt *stmt) {
    gotos.push_back(stmt);
    return true;
  }
  bool VisitLabelStmt(LabelStmt *stmt) {
    labels.push_back(stmt->getDecl());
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

bool contains(const std::vector<VarDecl *> &vars, VarDecl *var) {
  return std::find(vars.begin(), vars.end(), var) != vars.end();
}

bool contains(const std::vector<std::string> &list, const std::string &item) {
  return std::find(list.begin(), list.end(), item) != list.end();
}

std::vector<std::string> localVarsIn(const std::string &text, Stmt *body) {
  VarDeclCollector declared;
  declared.TraverseStmt(body);

  std::vector<std::string> result;
  std::string name;
  for (size_t i = 0; i <= text.size(); i++) {
    if (i < text.size() && (isalnum(text[i]) || text[i] == '_')) {
      name += text[i];
      continue;
    }
    if (!name.empty() && !isdigit(name[0]) && findVar(declared.vars, name) &&
        !contains(result, name))
      result.push_back(name);
    name.clear();
  }
  return result;
}

static void readClauses(const std::vector<ProteasPragma> &loopPragmas,
                        ProteasLoop &result) {
  for (const ProteasPragma &pragma : loopPragmas) {
    for (const ProteasClause &clause : pragma.clauses) {
      if (clause.name == "num_threads" && !clause.args.empty()) {
        result.numThreads = clause.args[0];
      } else if (clause.name == "chunk_size" && !clause.args.empty()) {
        result.chunkSize = clause.args[0];
      } else if (clause.name == "queue_size" && !clause.args.empty()) {
        result.queueSize = clause.args[0];
      } else if (clause.name == "buffer_size" && !clause.args.empty()) {
        result.bufferSize = clause.args[0];
      } else if (clause.name == "throttling" && !clause.args.empty()) {
        result.throttling = clause.args[0];
      } else if (clause.name == "shared") {
        for (const std::string &name : clause.args)
          result.sharedNames.push_back(name);
      } else if (clause.name == "private") {
        for (const std::string &name : clause.args)
          result.privateNames.push_back(name);
      }
    }
  }
}

static void keepOnlyUsedVarNames(std::vector<std::string> &names,
                                 std::vector<VarDecl *> &vars,
                                 std::vector<std::string> &unused,
                                 const std::vector<VarDecl *> &used) {
  std::vector<std::string> kept;
  for (const std::string &name : names) {
    VarDecl *var = findVar(used, name);
    if (var) {
      kept.push_back(name);
      vars.push_back(var);
    } else {
      unused.push_back(name);
    }
  }
  names = kept;
}

static void findVariables(WhileStmt *loop, ProteasLoop &result) {
  VarUseCollector used;
  used.TraverseStmt(loop);
  keepOnlyUsedVarNames(result.sharedNames, result.sharedVars,
                       result.unusedShared, used.vars);
  keepOnlyUsedVarNames(result.privateNames, result.privateVars,
                       result.unusedPrivate, used.vars);

  VarDeclCollector declared;
  declared.TraverseStmt(loop);
  for (VarDecl *var : used.vars) {
    if (var->isLocalVarDeclOrParm() && !contains(declared.vars, var) &&
        !contains(result.sharedVars, var) &&
        !contains(result.privateVars, var) &&
        !contains(result.unlistedVars, var))
      result.unlistedVars.push_back(var);
  }
}

static void findStagePragmas(CompoundStmt *body,
                             const std::vector<ProteasPragma> &pragmas,
                             const Technique &technique, SourceManager &sm,
                             ProteasLoop &result) {
  for (const ProteasPragma &pragma : pragmas) {
    if (!sm.isBeforeInTranslationUnit(body->getLBracLoc(), pragma.loc) ||
        !sm.isBeforeInTranslationUnit(pragma.loc, body->getRBracLoc()))
      continue;
    if (pragma.technique != technique.name) {
      result.otherPragmas.push_back(pragma);
      continue;
    }
    for (const ProteasClause &clause : pragma.clauses) {
      if (clause.name != technique.sequential &&
          clause.name != technique.parallel)
        continue;
      StagePragma stagePragma;
      stagePragma.loc = pragma.loc;
      stagePragma.type = clause.name == technique.sequential
                             ? StageType::Sequential
                             : StageType::Parallel;
      if (!clause.args.empty())
        stagePragma.argument = clause.args[0];
      result.stagePragmas.push_back(stagePragma);
    }
  }
}

static void splitStages(CompoundStmt *body, SourceManager &sm,
                        ProteasLoop &result) {
  SourceLocation prev = body->getLBracLoc();
  for (Stmt *stmt : body->body()) {
    SourceLocation loc = sm.getExpansionLoc(stmt->getBeginLoc());
    const StagePragma *before = nullptr;
    for (const StagePragma &pragma : result.stagePragmas) {
      if (sm.isBeforeInTranslationUnit(prev, pragma.loc) &&
          sm.isBeforeInTranslationUnit(pragma.loc, loc))
        before = &pragma;
    }
    if (before) {
      Stage stage;
      stage.type = before->type;
      result.stages.push_back(stage);
    }
    result.stages.back().stmts.push_back(stmt);
    prev = loc;
  }
}

static void findJumps(CompoundStmt *body, ProteasLoop &result) {
  JumpCollector jumps;
  jumps.TraverseStmt(body);
  result.jumps = jumps.jumps;
  for (GotoStmt *jump : jumps.gotos) {
    if (std::find(jumps.labels.begin(), jumps.labels.end(), jump->getLabel()) ==
        jumps.labels.end())
      result.jumps.push_back(jump);
  }
}

static void findCrossStageVars(ProteasLoop &result) {
  for (size_t i = 0; i < result.stages.size(); i++) {
    VarDeclCollector declared;
    for (Stmt *stmt : result.stages[i].stmts)
      declared.TraverseStmt(stmt);
    for (size_t j = 0; j < result.stages.size(); j++) {
      if (j == i)
        continue;
      VarUseCollector used;
      for (Stmt *stmt : result.stages[j].stmts)
        used.TraverseStmt(stmt);
      for (VarDecl *var : used.vars) {
        if (contains(declared.vars, var) &&
            !contains(result.crossStageVars, var))
          result.crossStageVars.push_back(var);
      }
    }
  }
}

static void setDefaults(const Technique &technique, ProteasLoop &result) {
  if (result.chunkSize.empty())
    result.chunkSize = "1";
  if (!result.numThreads.empty())
    return;

  std::string cores = "sysconf(_SC_NPROCESSORS_ONLN)";
  if (!technique.stageThreads) {
    result.numThreads = cores;
    return;
  }

  int sequential = 0;
  int parallel = 0;
  for (const Stage &stage : result.stages) {
    if (stage.type == StageType::Parallel)
      parallel++;
    else
      sequential++;
  }
  if (parallel == 0) {
    result.numThreads = "1";
    return;
  }
  std::string perStage = cores + " - " + std::to_string(sequential);
  if (parallel > 1)
    perStage = "(" + perStage + ") / " + std::to_string(parallel);
  result.numThreads = "(" + cores +
                      " >= " + std::to_string(sequential + parallel) + " ? " +
                      perStage + " : 1)";
}

ProteasLoop analyzeLoop(WhileStmt *loop,
                        const std::vector<ProteasPragma> &loopPragmas,
                        const std::vector<ProteasPragma> &pragmas,
                        const Technique &technique, SourceManager &sm) {
  ProteasLoop result;
  readClauses(loopPragmas, result);
  findVariables(loop, result);

  result.condition = loop->getCond();
  result.stages.push_back(Stage());

  auto *body = dyn_cast<CompoundStmt>(loop->getBody());
  if (!body)
    return result;
  result.loopBody = body;

  findStagePragmas(body, pragmas, technique, sm, result);
  splitStages(body, sm, result);
  findJumps(body, result);
  findCrossStageVars(result);
  setDefaults(technique, result);
  return result;
}
