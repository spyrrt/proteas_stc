#ifndef PROTEAS_STC_ASTVISITOR_H
#define PROTEAS_STC_ASTVISITOR_H

#include "PragmaProteas.h"

#include "clang/AST/Decl.h"
#include "clang/AST/RecursiveASTVisitor.h"
#include "clang/AST/Stmt.h"
#include "clang/Rewrite/Core/Rewriter.h"

#include <vector>

class ProteasASTVisitor : public clang::RecursiveASTVisitor<ProteasASTVisitor> {
public:
  ProteasASTVisitor(clang::Rewriter &rewriter,
                    const std::vector<ProteasPragma> &pragmas)
      : theRewriter(rewriter), pragmas(pragmas) {}

  bool VisitFunctionDecl(clang::FunctionDecl *func);
  bool VisitWhileStmt(clang::WhileStmt *loop);

private:
  std::vector<ProteasPragma> pragmasAbove(clang::SourceLocation loc);
  clang::Rewriter &theRewriter;
  const std::vector<ProteasPragma> &pragmas;
  clang::FunctionDecl *currentFunction = nullptr;
  int loopCount = 0;
};

#endif
