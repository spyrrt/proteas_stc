#ifndef PROTEAS_STC_ASTVISITOR_H
#define PROTEAS_STC_ASTVISITOR_H

#include "PragmaProteas.h"

#include "clang/AST/ASTContext.h"
#include "clang/AST/Decl.h"
#include "clang/AST/RecursiveASTVisitor.h"
#include "clang/AST/Stmt.h"
#include "clang/Basic/SourceLocation.h"
#include "clang/Rewrite/Core/Rewriter.h"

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
  ProteasASTVisitor(clang::Rewriter &rewriter,
                    const std::vector<ProteasPragma> &pragmas,
                    const std::vector<std::string> &includes,
                    const std::vector<DefineLine> &defines)
      : theRewriter(rewriter), pragmas(pragmas), includes(includes),
        defines(defines) {}

  bool VisitFunctionDecl(clang::FunctionDecl *func);
  bool VisitWhileStmt(clang::WhileStmt *loop);
  void transformLoops();
  void warnUnusedPragmas();
  std::string printFile(clang::ASTContext &context);

private:
  std::vector<ProteasPragma> pragmasAbove(clang::SourceLocation loc);
  void transformLoop(const FoundLoop &found);
  std::string printFunction(clang::FunctionDecl *func,
                            clang::ASTContext &context);
  clang::Rewriter &theRewriter;
  const std::vector<ProteasPragma> &pragmas;
  clang::FunctionDecl *currentFunction = nullptr;
  int loopId = 0;
  std::set<size_t> usedPragmas;
  std::vector<FoundLoop> foundLoops;
  const std::vector<std::string> &includes;
  const std::vector<DefineLine> &defines;
  std::map<clang::FunctionDecl *, std::string> codeBefore;
  std::map<clang::FunctionDecl *, std::string> setupDecls;
  std::map<clang::WhileStmt *, std::string> loopCode;
  std::set<std::string> headers;
};

#endif
