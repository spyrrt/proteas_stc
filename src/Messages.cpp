#include "Messages.h"

#include "llvm/Support/raw_ostream.h"

using namespace clang;

static void printMessage(SourceManager &sm, SourceLocation loc,
                         const std::string &kind, const std::string &message) {
  loc = sm.getExpansionLoc(loc);
  llvm::errs() << sm.getFilename(loc) << ":" << sm.getSpellingLineNumber(loc)
               << ": " << kind << ": " << message << "\n";
}

void printError(SourceManager &sm, SourceLocation loc,
                const std::string &message) {
  printMessage(sm, loc, "error", message);
}

void printWarning(SourceManager &sm, SourceLocation loc,
                  const std::string &message) {
  printMessage(sm, loc, "warning", message);
}
