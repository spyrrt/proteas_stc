#ifndef PROTEAS_STC_CODEGEN_H
#define PROTEAS_STC_CODEGEN_H

#include "StageAnalysis.h"

#include "clang/AST/ASTContext.h"
#include "clang/AST/Stmt.h"

#include <string>

bool isParallel(const ProteasLoop &info, size_t i);

int countSequentialStages(const ProteasLoop &info, size_t end);

bool bodyEndsWithBlock(const ProteasLoop &info, clang::SourceManager &sm);

std::string loopName(int loopId);

std::string threadsText(const ProteasLoop &info);

std::string generateDataStructs(const ProteasLoop &info, int loopId,
                                clang::ASTContext &context);

std::string setupDeclsStart(int loopId, const std::string &runtime);

std::string arrayCode(const std::string &declaration,
                      const std::vector<std::string> &values);

std::string executedFuncCode(int loopId);

std::string executedFuncArrayCode(int loopId, size_t count);

std::string setupCodeStart();

std::string setupCodeEnd(const ProteasLoop &info, int loopId,
                         const std::string &runtime);

#endif
