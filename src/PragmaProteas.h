#ifndef PROTEAS_STC_PRAGMAPROTEAS_H
#define PROTEAS_STC_PRAGMAPROTEAS_H

#include "clang/Basic/SourceLocation.h"
#include "clang/Lex/Pragma.h"

#include <string>
#include <vector>

struct ProteasClause {
  std::string name;
  std::vector<std::string> args;
};

struct ProteasPragma {
  std::string technique;
  std::vector<ProteasClause> clauses;
  clang::SourceLocation loc;
};

class ProteasPragmaHandler : public clang::PragmaHandler {
public:
  explicit ProteasPragmaHandler(std::vector<ProteasPragma> &pragmas)
      : clang::PragmaHandler("proteas"), pragmas(pragmas) {}

  void HandlePragma(clang::Preprocessor &pp, clang::PragmaIntroducer introducer,
                    clang::Token &firstToken) override;

private:
  std::vector<ProteasPragma> &pragmas;
};

bool isStageClause(const std::string &technique, const std::string &name);

#endif
