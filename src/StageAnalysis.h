#ifndef PROTEAS_STC_STAGEANALYSIS_H
#define PROTEAS_STC_STAGEANALYSIS_H

#include "PragmaProteas.h"
#include "Techniques.h"

#include "clang/AST/Decl.h"
#include "clang/AST/Expr.h"
#include "clang/AST/Stmt.h"
#include "clang/Basic/SourceLocation.h"
#include "clang/Basic/SourceManager.h"

#include <string>
#include <vector>

enum class StageType { Sequential, Parallel };

struct Stage {
  StageType type = StageType::Sequential;
  std::vector<clang::Stmt *> stmts;
};

struct StagePragma {
  StageType type = StageType::Sequential;
  clang::SourceLocation loc;
  std::string argument;
};

struct ProteasLoop {
  clang::Expr *condition = nullptr;
  std::vector<Stage> stages;
  std::string numThreads;
  std::string chunkSize;
  std::string queueSize;
  std::string bufferSize;
  std::string throttling;
  std::vector<std::string> sharedNames;
  std::vector<std::string> privateNames;

  std::vector<clang::VarDecl *> sharedVars;
  std::vector<clang::VarDecl *> privateVars;

  clang::CompoundStmt *loopBody = nullptr;
  std::vector<StagePragma> stagePragmas;
  std::vector<std::string> pragmaCode;
  bool startsWithBlock = false;

  std::vector<clang::Stmt *> jumps;
  std::vector<clang::VarDecl *> crossStageVars;
  std::vector<clang::VarDecl *> unlistedVars;
  std::vector<std::string> unusedShared;
  std::vector<std::string> unusedPrivate;
  std::vector<ProteasPragma> otherPragmas;
};

ProteasLoop analyzeLoop(clang::WhileStmt *loop,
                        const std::vector<ProteasPragma> &loopPragmas,
                        const std::vector<ProteasPragma> &pragmas,
                        const Technique &technique, clang::SourceManager &sm);

std::vector<std::string> localVarsIn(const std::string &text,
                                     clang::Stmt *body);

bool contains(const std::vector<clang::VarDecl *> &vars, clang::VarDecl *var);

bool contains(const std::vector<std::string> &list, const std::string &item);

#endif
