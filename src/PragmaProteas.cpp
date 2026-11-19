#include "PragmaProteas.h"

#include "clang/Basic/SourceLocation.h"
#include "clang/Basic/SourceManager.h"
#include "clang/Basic/TokenKinds.h"
#include "clang/Lex/Preprocessor.h"
#include "llvm/Support/raw_ostream.h"

using namespace clang;

static bool knownClause(const std::string &technique, const std::string &name) {
  if (technique != "lbpp" && technique != "static" && technique != "psdswp" &&
      technique != "urts" && technique != "pipelight" &&
      technique != "pipelite")
    return true;
  if (technique == "psdswp" && name == "queue_size")
    return true;
  if (technique == "urts" && name == "buffer_size")
    return true;
  if (technique == "pipelite" && name == "throttling")
    return true;
  return name == "num_threads" || name == "chunk_size" || name == "shared" ||
         name == "private" || isStageClause(technique, name);
}

void ProteasPragmaHandler::HandlePragma(Preprocessor &pp,
                                        PragmaIntroducer introducer,
                                        Token &firstToken) {
  ProteasPragma pragma;
  pragma.loc = introducer.Loc;

  Token token;
  pp.LexUnexpandedToken(token);
  if (token.is(tok::eod))
    return;

  pragma.technique = pp.getSpelling(token);
  pp.LexUnexpandedToken(token);

  while (token.isNot(tok::eod)) {
    ProteasClause clause;
    clause.name = pp.getSpelling(token);
    if (!knownClause(pragma.technique, clause.name)) {
      SourceManager &sm = pp.getSourceManager();
      SourceLocation loc = token.getLocation();
      llvm::errs() << sm.getFilename(loc) << ":"
                   << sm.getSpellingLineNumber(loc)
                   << ": warning: unknown clause '" << clause.name
                   << "', ignored\n";
    }
    pp.LexUnexpandedToken(token);

    if (token.is(tok::l_paren)) {
      pp.LexUnexpandedToken(token);
      std::string arg;
      int depth = 0;
      while (token.isNot(tok::eod)) {
        if (token.is(tok::r_paren) && depth == 0)
          break;
        if (token.is(tok::comma) && depth == 0) {
          clause.args.push_back(arg);
          arg.clear();
        } else {
          if (token.is(tok::l_paren))
            depth++;
          if (token.is(tok::r_paren))
            depth--;
          if (token.hasLeadingSpace() && !arg.empty())
            arg += " ";
          arg += pp.getSpelling(token);
        }
        pp.LexUnexpandedToken(token);
      }
      if (!arg.empty())
        clause.args.push_back(arg);
      if (token.is(tok::r_paren))
        pp.LexUnexpandedToken(token);
    }
    pragma.clauses.push_back(clause);
  }
  pragmas.push_back(pragma);
}

bool isStageClause(const std::string &technique, const std::string &name) {
  if (technique == "static" || technique == "pipelite")
    return name == "dependent" || name == "independent";
  return name == "sequential" || name == "parallel";
}
