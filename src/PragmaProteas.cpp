#include "PragmaProteas.h"

#include "clang/Lex/Preprocessor.h"

using namespace clang;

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
    pp.LexUnexpandedToken(token);

    if (token.is(tok::l_paren)) {
      pp.LexUnexpandedToken(token);
      std::string arg;
      while (token.isNot(tok::r_paren) && token.isNot(tok::eod)) {
        if (token.is(tok::comma)) {
          clause.args.push_back(arg);
          arg.clear();
        } else {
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
