#ifndef PROTEAS_STC_STMTPRINTER_H
#define PROTEAS_STC_STMTPRINTER_H

#include "StageAnalysis.h"

#include "clang/AST/ASTContext.h"
#include "clang/AST/Stmt.h"

#include <string>
#include <vector>

std::string stmtText(clang::Stmt *stmt, const ProteasLoop &info,
                     const std::string &privateAccess,
                     clang::ASTContext &context);

std::string printStmts(const std::vector<clang::Stmt *> &stmts,
                       const std::string &indent, const ProteasLoop &info,
                       const std::string &privateAccess,
                       clang::ASTContext &context);

std::string printBlockStmts(clang::CompoundStmt *block,
                            const std::string &indent, const ProteasLoop &info,
                            const std::string &privateAccess,
                            clang::ASTContext &context);

std::string renameNames(const ProteasLoop &info, const std::string &text,
                        const std::string &privateAccess);

bool isBlock(clang::Stmt *stmt);

#endif
