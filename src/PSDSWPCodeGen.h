#ifndef PROTEAS_STC_PSDSWPCODEGEN_H
#define PROTEAS_STC_PSDSWPCODEGEN_H

#include "StageAnalysis.h"

#include "clang/AST/ASTContext.h"

#include <string>

std::string generatePSDSWPFuncs(const ProteasLoop &info, int loopId,
                                clang::ASTContext &context);

std::string generatePSDSWPChunkedFuncs(const ProteasLoop &info, int loopId,
                                       clang::ASTContext &context);

std::string generatePSDSWPSetupDecls(const ProteasLoop &info, int loopId);

std::string generatePSDSWPSetupCode(const ProteasLoop &info, int loopId);

#endif
