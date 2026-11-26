#include "PragmaProteas.h"
#include "Messages.h"
#include "Techniques.h"

#include "clang/Basic/SourceLocation.h"
#include "clang/Basic/TokenKinds.h"
#include "clang/Lex/Preprocessor.h"

using namespace clang;

void ProteasPragmaHandler::HandlePragma(Preprocessor &pp,
                                        PragmaIntroducer introducer,
                                        Token & /*firstToken*/) {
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
      printWarning(pp.getSourceManager(), token.getLocation(),
                   "unknown clause '" + clause.name + "', ignored");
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
      else
        printWarning(pp.getSourceManager(), pragma.loc,
                     "missing ')' in clause '" + clause.name + "'");
    }
    pragma.clauses.push_back(clause);
  }
  pragmas.push_back(pragma);
}
