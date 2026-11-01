#ifndef PROTEAS_STC_LBPPCODEGEN_H
#define PROTEAS_STC_LBPPCODEGEN_H

#include "StageAnalysis.h"

#include "clang/AST/ASTContext.h"

#include <string>

std::string generateDataStructs(const ProteasLoop &info, int loopId,
                                clang::ASTContext &context);

std::string generateFunc(const ProteasLoop &info, int loopId,
                         clang::ASTContext &context);

std::string generateChunkedFunc(const ProteasLoop &info, int loopId,
                                clang::ASTContext &context);

std::string generateSetupDecls(const ProteasLoop &info, int loopId);

std::string generateSetupCode(const ProteasLoop &info, int loopId);

std::string stmtLines(const std::vector<clang::Stmt *> &stmts, size_t first,
                      const std::string &indent, const ProteasLoop &info,
                      const std::string &privateAccess,
                      clang::ASTContext &context);

#endif
