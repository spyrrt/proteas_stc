#ifndef PROTEAS_STC_PIPELIGHTCODEGEN_H
#define PROTEAS_STC_PIPELIGHTCODEGEN_H

#include "StageAnalysis.h"

#include "clang/AST/ASTContext.h"

#include <string>

std::string generatePipelightFuncs(const ProteasLoop &info, int loopId,
                                   clang::ASTContext &context);

std::string generatePipelightChunkedFuncs(const ProteasLoop &info, int loopId,
                                          clang::ASTContext &context);

std::string generatePipelightSetupDecls(const ProteasLoop &info, int loopId);

std::string generatePipelightSetupCode(const ProteasLoop &info, int loopId);

#endif
