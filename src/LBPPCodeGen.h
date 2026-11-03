#ifndef PROTEAS_STC_LBPPCODEGEN_H
#define PROTEAS_STC_LBPPCODEGEN_H

#include "StageAnalysis.h"

#include "clang/AST/ASTContext.h"

#include <string>

std::string generateLBPPFunc(const ProteasLoop &info, int loopId,
                             clang::ASTContext &context);

std::string generateLBPPChunkedFunc(const ProteasLoop &info, int loopId,
                                    clang::ASTContext &context);

std::string generateLBPPSetupDecls(const ProteasLoop &info, int loopId);

std::string generateLBPPSetupCode(const ProteasLoop &info, int loopId);

#endif
