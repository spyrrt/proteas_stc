#ifndef PROTEAS_STC_URTSCODEGEN_H
#define PROTEAS_STC_URTSCODEGEN_H

#include "StageAnalysis.h"

#include "clang/AST/ASTContext.h"

#include <string>

std::string generateURTSFuncs(const ProteasLoop &info, int loopId,
                              clang::ASTContext &context);

std::string generateURTSChunkedFuncs(const ProteasLoop &info, int loopId,
                                     clang::ASTContext &context);

std::string generateURTSSetupDecls(const ProteasLoop &info, int loopId);

std::string generateURTSSetupCode(const ProteasLoop &info, int loopId);

#endif
