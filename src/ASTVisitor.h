#ifndef PROTEAS_STC_ASTVISITOR_H
#define PROTEAS_STC_ASTVISITOR_H

#include "PragmaProteas.h"
#include "Techniques.h"

#include "clang/AST/ASTContext.h"
#include "clang/AST/Decl.h"
#include "clang/AST/RecursiveASTVisitor.h"
#include "clang/AST/Stmt.h"
#include "clang/Basic/LangOptions.h"
#include "clang/Basic/SourceLocation.h"
#include "clang/Basic/SourceManager.h"

#include <map>
#include <set>
#include <string>
#include <vector>

struct DefineLine {
  clang::SourceLocation loc;
  std::string text;
};

struct FoundLoop {
  clang::WhileStmt *loop;
  clang::FunctionDecl *function;
  std::vector<ProteasPragma> loopPragmas;
};

class ProteasASTVisitor : public clang::RecursiveASTVisitor<ProteasASTVisitor> {
public:
  ProteasASTVisitor(clang::SourceManager &sm,
                    const clang::LangOptions &langOpts,
                    const std::vector<ProteasPragma> &pragmas,
                    const std::vector<std::string> &includes,
                    const std::vector<DefineLine> &defines)
      : sm(sm), langOpts(langOpts), pragmas(pragmas), includes(includes),
        defines(defines) {}

  bool VisitFunctionDecl(clang::FunctionDecl *func);
  bool VisitWhileStmt(clang::WhileStmt *loop);
  void transformLoops();
  void warnUnusedPragmas();
  std::string printFile(clang::ASTContext &context);

private:
  std::vector<ProteasPragma> pragmaLinesAbove(clang::SourceLocation loc);
  void transformLoop(const FoundLoop &found, const Technique &technique);
  std::string printFunction(clang::FunctionDecl *func,
                            clang::ASTContext &context);
  clang::SourceManager &sm;
  const clang::LangOptions &langOpts;
  const std::vector<ProteasPragma> &pragmas;
  clang::FunctionDecl *currentFunction = nullptr;
  int loopId = 0;
  std::set<size_t> usedPragmas;
  std::vector<FoundLoop> foundLoops;
  const std::vector<std::string> &includes;
  const std::vector<DefineLine> &defines;
  std::map<clang::FunctionDecl *, std::string> loopStructsAndFuncs;
  std::map<clang::FunctionDecl *, std::string> loopSetupDecls;
  std::map<clang::WhileStmt *, std::string> loopCode;
  std::set<std::string> headers;
};

#endif
