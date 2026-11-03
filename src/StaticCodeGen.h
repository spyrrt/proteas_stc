#ifndef PROTEAS_STC_STATICCODEGEN_H
#define PROTEAS_STC_STATICCODEGEN_H

#include "StageAnalysis.h"

#include "clang/AST/ASTContext.h"

#include <string>

std::string generateStaticFunc(const ProteasLoop &info, int loopId,
                               clang::ASTContext &context);

std::string generateStaticChunkedFunc(const ProteasLoop &info, int loopId,
                                      clang::ASTContext &context);

std::string generateStaticSetupDecls(const ProteasLoop &info, int loopId);

std::string generateStaticSetupCode(const ProteasLoop &info, int loopId);

#endif
