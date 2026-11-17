#ifndef PROTEAS_STC_CODEGEN_H
#define PROTEAS_STC_CODEGEN_H

#include "StageAnalysis.h"

#include "clang/AST/ASTContext.h"
#include "clang/AST/Stmt.h"

#include <string>

std::string generateDataStructs(const ProteasLoop &info, int loopId,
                                clang::ASTContext &context);

std::string stmtLines(const std::vector<clang::Stmt *> &stmts, size_t first,
                      const std::string &indent, const ProteasLoop &info,
                      const std::string &privateAccess,
                      clang::ASTContext &context);

std::string blockLines(clang::CompoundStmt *block, const std::string &indent,
                       const ProteasLoop &info,
                       const std::string &privateAccess,
                       clang::ASTContext &context);

std::string renameNames(const ProteasLoop &info, const std::string &text,
                        const std::string &privateAccess);

std::string loopName(int loopId);

bool isBlock(clang::Stmt *stmt);

std::string rewriteStmt(clang::Stmt *stmt, const ProteasLoop &info,
                        const std::string &privateAccess,
                        clang::ASTContext &context);

#endif
