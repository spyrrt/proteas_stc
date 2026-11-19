#ifndef PROTEAS_STC_PIPELITECODEGEN_H
#define PROTEAS_STC_PIPELITECODEGEN_H

#include "StageAnalysis.h"

#include "clang/AST/ASTContext.h"

#include <string>

std::string generatePipeliteFunc(const ProteasLoop &info, int loopId,
                                 clang::ASTContext &context);

std::string generatePipeliteChunkedFunc(const ProteasLoop &info, int loopId,
                                        clang::ASTContext &context);

std::string generatePipeliteSetupDecls(const ProteasLoop &info, int loopId);

std::string generatePipeliteSetupCode(const ProteasLoop &info, int loopId);

#endif
