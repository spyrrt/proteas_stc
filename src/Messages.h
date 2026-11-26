#ifndef PROTEAS_STC_MESSAGES_H
#define PROTEAS_STC_MESSAGES_H

#include "clang/Basic/SourceLocation.h"
#include "clang/Basic/SourceManager.h"

#include <string>

void printError(clang::SourceManager &sm, clang::SourceLocation loc,
                const std::string &message);

void printWarning(clang::SourceManager &sm, clang::SourceLocation loc,
                  const std::string &message);

#endif
