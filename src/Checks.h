#ifndef PROTEAS_STC_CHECKS_H
#define PROTEAS_STC_CHECKS_H

#include "PragmaProteas.h"
#include "StageAnalysis.h"
#include "Techniques.h"

#include "clang/AST/Decl.h"
#include "clang/AST/Stmt.h"
#include "clang/Basic/SourceManager.h"

#include <vector>

bool loopPassesChecks(clang::WhileStmt *loop, clang::FunctionDecl *function,
                      const std::vector<ProteasPragma> &loopPragmas,
                      const ProteasLoop &info, const Technique &technique,
                      clang::SourceManager &sm);

#endif
