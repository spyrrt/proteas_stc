#include "StageAnalysis.h"
#include "PragmaProteas.h"

#include "clang/AST/Decl.h"
#include "clang/AST/Expr.h"
#include "clang/AST/RecursiveASTVisitor.h"

#include "clang/AST/Stmt.h"
#include "llvm/Support/SaveAndRestore.h"

#include <algorithm>
#include <cctype>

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

static bool contains(const std::vector<VarDecl *> &vars, VarDecl *var) {
  return std::find(vars.begin(), vars.end(), var) != vars.end();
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
        std::find(result.begin(), result.end(), name) == result.end())
      result.push_back(name);
    name.clear();
  }
  return result;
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

  result.loopBody = compound;

  for (const ProteasPragma &pragma : pragmas) {
    if (!sm.isBeforeInTranslationUnit(compound->getLBracLoc(), pragma.loc) ||
        !sm.isBeforeInTranslationUnit(pragma.loc, compound->getRBracLoc()))
      continue;

    for (const ProteasClause &clause : pragma.clauses) {
      if (!isStageClause(pragma.technique, clause.name))
        continue;

      StagePragma stagePragma;
      stagePragma.loc = pragma.loc;
      if (clause.name == "dependent" || clause.name == "sequential")
        stagePragma.type = StageType::Sequential;
      else
        stagePragma.type = StageType::Parallel;
      if (!clause.args.empty())
        stagePragma.argument = clause.args[0];
      result.stagePragmas.push_back(stagePragma);
    }
  }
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

  for (const ProteasPragma &pragma : pragmas) {
    bool stagePragma = false;
    for (const ProteasClause &clause : pragma.clauses)
      stagePragma = stagePragma || isStageClause(pragma.technique, clause.name);
    if (!stagePragma)
      continue;
    for (Stmt *stmt : compound->body()) {
      SourceLocation begin = fileLoc(stmt, sm);
      SourceLocation end = sm.getExpansionLoc(stmt->getEndLoc());
      if (sm.isBeforeInTranslationUnit(begin, pragma.loc) &&
          sm.isBeforeInTranslationUnit(pragma.loc, end) &&
          pragma.technique != "static" && pragma.technique != "pipelite")
        result.nestedStagePragmas.push_back(pragma.loc);
    }
  }

  JumpCollector jumps;
  jumps.TraverseStmt(compound);
  result.jumps = jumps.jumps;
  for (GotoStmt *jump : jumps.gotos) {
    if (std::find(jumps.labels.begin(), jumps.labels.end(), jump->getLabel()) ==
        jumps.labels.end())
      result.jumps.push_back(jump);
  }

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

  return result;
}
