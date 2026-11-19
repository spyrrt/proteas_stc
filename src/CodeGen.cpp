#include "CodeGen.h"
#include "StageAnalysis.h"

#include "clang/AST/Expr.h"
#include "clang/AST/RecursiveASTVisitor.h"
#include "clang/AST/Stmt.h"
#include "clang/AST/TypeLoc.h"
#include "clang/Lex/Lexer.h"
#include "llvm/Support/raw_ostream.h"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <map>
#include <set>

using namespace clang;

namespace {

class OperatorCollector : public RecursiveASTVisitor<OperatorCollector> {
public:
  std::vector<SourceLocation> binary;
  std::vector<SourceLocation> prefix;
  std::vector<SourceLocation> postfix;
  std::vector<SourceLocation> castEnds;

  bool VisitBinaryOperator(BinaryOperator *op) {
    binary.push_back(op->getOperatorLoc());
    return true;
  }
  bool VisitConditionalOperator(ConditionalOperator *op) {
    binary.push_back(op->getQuestionLoc());
    binary.push_back(op->getColonLoc());
    return true;
  }
  bool VisitUnaryOperator(UnaryOperator *op) {
    if (op->isPostfix())
      postfix.push_back(op->getOperatorLoc());
    else
      prefix.push_back(op->getOperatorLoc());
    return true;
  }
  bool VisitCStyleCastExpr(CStyleCastExpr *cast) {
    castEnds.push_back(cast->getRParenLoc());
    return true;
  }
};

class RefCollector : public RecursiveASTVisitor<RefCollector> {
public:
  std::vector<DeclRefExpr *> refs;

  bool VisitDeclRefExpr(DeclRefExpr *ref) {
    refs.push_back(ref);
    return true;
  }
};
} // namespace

static bool contains(const std::vector<VarDecl *> &vars, VarDecl *var) {
  for (VarDecl *v : vars) {
    if (v == var)
      return true;
  }
  return false;
}

std::string loopName(int loopId) { return "loop_" + std::to_string(loopId); }

static std::string declare(QualType type, const std::string &name,
                           const PrintingPolicy &policy) {
  std::string result;
  llvm::raw_string_ostream os(result);
  type.print(os, policy, name);
  std::string text = os.str();
  size_t pos = 0;
  while ((pos = text.find("*const", pos)) != std::string::npos) {
    text.replace(pos, 6, "* const");
    pos += 7;
  }
  return text;
}

static std::string typeText(VarDecl *var, ASTContext &context) {
  if (var->getType()->isArrayType() || var->getType()->isFunctionPointerType())
    return "";

  TypeLoc loc = var->getTypeSourceInfo()->getTypeLoc();
  std::string pointers;
  while (auto pointer = loc.getUnqualifiedLoc().getAs<PointerTypeLoc>()) {
    std::string level = " *";
    if (loc.getType().isConstQualified())
      level += " const";
    if (loc.getType().isVolatileQualified())
      level += " volatile";
    pointers = level + pointers;
    loc = pointer.getPointeeLoc();
  }

  SourceRange range = loc.getUnqualifiedLoc().getSourceRange();
  if (range.getBegin().isMacroID() || range.getEnd().isMacroID())
    return "";
  std::string base =
      Lexer::getSourceText(CharSourceRange::getTokenRange(range),
                           context.getSourceManager(), context.getLangOpts())
          .str();

  if (loc.getType().isVolatileQualified())
    base = "volatile " + base;
  if (loc.getType().isConstQualified())
    base = "const " + base;
  return base + pointers;
}

std::string generateDataStructs(const ProteasLoop &info, int loopId,
                                ASTContext &context) {
  const PrintingPolicy &policy = context.getPrintingPolicy();
  std::string prefix = loopName(loopId);
  std::string code;

  code += "struct " + prefix + "_shared_data_t\n{\n";
  for (VarDecl *var : info.sharedVars) {
    std::string text = typeText(var, context);
    if (text.empty()) {
      QualType pointerType = context.getPointerType(var->getType());
      text = declare(pointerType, var->getNameAsString(), policy);
    } else {
      text += " *" + var->getNameAsString();
    }
    code += "\t" + text + ";\n";
  }
  code += "};\n\n";

  code += "struct " + prefix + "_private_data_t\n{\n";
  for (VarDecl *var : info.privateVars) {
    std::string text = typeText(var, context);
    if (text.empty())
      text = declare(var->getType(), var->getNameAsString(), policy);
    else if (text.back() == '*')
      text += var->getNameAsString();
    else
      text += " " + var->getNameAsString();
    code += "\t" + text + ";\n";
  }
  code += "};\n\n";

  return code;
}

static bool needsSemicolon(Stmt *stmt) {
  return isa<Expr>(stmt) || isa<ReturnStmt>(stmt) || isa<BreakStmt>(stmt) ||
         isa<ContinueStmt>(stmt) || isa<GotoStmt>(stmt);
}

bool isBlock(Stmt *stmt) {
  return isa<IfStmt>(stmt) || isa<WhileStmt>(stmt) || isa<ForStmt>(stmt) ||
         isa<SwitchStmt>(stmt) || isa<SwitchCase>(stmt) ||
         isa<CompoundStmt>(stmt) || isa<DoStmt>(stmt);
}

static std::set<unsigned> offsets(const std::vector<SourceLocation> &locs,
                                  FileID file, SourceManager &sm) {
  std::set<unsigned> result;
  for (SourceLocation loc : locs) {
    loc = sm.getSpellingLoc(loc);
    if (sm.getFileID(loc) == file)
      result.insert(sm.getFileOffset(loc));
  }
  return result;
}

struct PrintedToken {
  std::string text;
  bool word = false;
  bool binary = false;
  bool prefix = false;
  bool postfix = false;
  bool castEnd = false;
};

static bool spaceBetween(const PrintedToken &prev, const PrintedToken &curr) {
  const std::string &a = prev.text;
  const std::string &b = curr.text;
  if (a == "(" || a == "[" || a == "{" || a == "." || a == "->")
    return false;
  if (b == ")" || b == "]" || b == "}" || b == "," || b == ";" || b == "." ||
      b == "->" || b == "[")
    return false;
  if (a == ",")
    return true;
  if (prev.castEnd)
    return true;
  if ((a == "-" || a == "+") && b[0] == a[0])
    return true;
  if (prev.prefix || curr.postfix)
    return false;
  if (prev.binary || curr.binary)
    return true;
  if (b == "(")
    return !(prev.word || a == ")" || a == "]") || a == "return";
  if (a == "*" || a == "&")
    return false;
  if (b == "*")
    return prev.word || a == ")";
  return true;
}

std::string rewriteStmt(Stmt *stmt, const ProteasLoop &info,
                        const std::string &privateAccess, ASTContext &context) {
  SourceManager &sm = context.getSourceManager();
  const LangOptions &langOpts = context.getLangOpts();

  CharSourceRange range = sm.getExpansionRange(stmt->getSourceRange());
  if (range.isTokenRange())
    range = CharSourceRange::getCharRange(
        range.getBegin(),
        Lexer::getLocForEndOfToken(range.getEnd(), 0, sm, langOpts));
  FileID file = sm.getFileID(range.getBegin());

  std::map<unsigned, std::string> renames;
  RefCollector refs;
  refs.TraverseStmt(stmt);
  for (DeclRefExpr *ref : refs.refs) {
    auto *var = dyn_cast<VarDecl>(ref->getDecl());
    if (!var)
      continue;
    std::string replacement;
    if (contains(info.privateVars, var))
      replacement = privateAccess + var->getNameAsString();
    else if (contains(info.sharedVars, var))
      replacement = "(*sd->" + var->getNameAsString() + ")";
    else
      continue;
    SourceLocation loc = sm.getSpellingLoc(ref->getLocation());
    if (sm.getFileID(loc) == file)
      renames[sm.getFileOffset(loc)] = replacement;
  }

  OperatorCollector operators;
  operators.TraverseStmt(stmt);
  std::set<unsigned> binary = offsets(operators.binary, file, sm);
  std::set<unsigned> prefix = offsets(operators.prefix, file, sm);
  std::set<unsigned> postfix = offsets(operators.postfix, file, sm);
  std::set<unsigned> castEnds = offsets(operators.castEnds, file, sm);

  StringRef buffer = sm.getBufferData(file);
  unsigned endOffset = sm.getFileOffset(range.getEnd());
  Lexer lexer(sm.getLocForStartOfFile(file), langOpts, buffer.begin(),
              sm.getCharacterData(range.getBegin()), buffer.end());

  std::string code;
  PrintedToken before;
  bool first = true;
  Token token;
  while (true) {
    lexer.LexFromRawLexer(token);
    if (token.is(tok::eof))
      break;
    unsigned offset = sm.getFileOffset(token.getLocation());
    if (offset >= endOffset)
      break;
    PrintedToken now;
    now.text = Lexer::getSpelling(token, sm, langOpts);
    now.word = token.isAnyIdentifier() || token.isLiteral();
    now.binary = binary.count(offset);
    now.prefix = prefix.count(offset);
    now.postfix = postfix.count(offset);
    now.castEnd = castEnds.count(offset);
    if (renames.count(offset)) {
      now.text = renames[offset];
      now.word = true;
    }

    if (!first && spaceBetween(before, now))
      code += " ";
    code += now.text;
    before = now;
    first = false;
  }
  return code;
}

static std::string printStmt(Stmt *stmt, const std::string &indent,
                             const ProteasLoop &info,
                             const std::string &privateAccess,
                             ASTContext &context);

std::string stmtLines(const std::vector<Stmt *> &stmts, size_t first,
                      const std::string &indent, const ProteasLoop &info,
                      const std::string &privateAccess, ASTContext &context) {
  std::string code;
  for (size_t i = first; i < stmts.size(); i++) {
    if (i > first && (isBlock(stmts[i - 1]) || isBlock(stmts[i])))
      code += "\n";
    code += printStmt(stmts[i], indent, info, privateAccess, context);
  }
  return code;
}

static std::string indentLines(const std::string &code,
                               const std::string &indent) {
  std::string result;
  size_t start = 0;
  while (start < code.size()) {
    size_t end = code.find('\n', start);
    if (end == std::string::npos)
      end = code.size();
    if (end > start)
      result += indent + code.substr(start, end - start);
    result += "\n";
    start = end + 1;
  }
  return result;
}

static std::string pragmaLines(SourceLocation from, SourceLocation to,
                               const std::string &indent,
                               const ProteasLoop &info, SourceManager &sm,
                               bool &first, bool &beforeIsBlock) {
  std::string code;
  for (size_t i = 0; i < info.stagePragmas.size(); i++) {
    SourceLocation loc = info.stagePragmas[i].loc;
    if (!sm.isBeforeInTranslationUnit(from, loc) ||
        !sm.isBeforeInTranslationUnit(loc, to))
      continue;
    if (!first && (beforeIsBlock || info.startsWithBlock))
      code += "\n";
    code += indentLines(info.pragmaCode[i], indent);
    first = false;
    const std::string &text = info.pragmaCode[i];
    beforeIsBlock =
        text.size() >= 2 && text.compare(text.size() - 2, 2, "}\n") == 0;
  }
  return code;
}

std::string blockLines(CompoundStmt *block, const std::string &indent,
                       const ProteasLoop &info,
                       const std::string &privateAccess, ASTContext &context) {
  std::vector<Stmt *> stmts(block->body_begin(), block->body_end());
  if (info.pragmaCode.empty())
    return stmtLines(stmts, 0, indent, info, privateAccess, context);

  SourceManager &sm = context.getSourceManager();
  std::string code;
  bool first = true;
  bool beforeIsBlock = false;
  SourceLocation from = block->getLBracLoc();
  for (Stmt *stmt : stmts) {
    SourceLocation begin = sm.getExpansionLoc(stmt->getBeginLoc());
    code += pragmaLines(from, begin, indent, info, sm, first, beforeIsBlock);
    if (!first && (beforeIsBlock || isBlock(stmt)))
      code += "\n";
    code += printStmt(stmt, indent, info, privateAccess, context);
    first = false;
    beforeIsBlock = isBlock(stmt);
    from = sm.getExpansionLoc(stmt->getEndLoc());
  }
  code += pragmaLines(from, block->getRBracLoc(), indent, info, sm, first,
                      beforeIsBlock);
  return code;
}

std::string renameNames(const ProteasLoop &info, const std::string &text,
                        const std::string &privateAccess) {
  std::string result;
  std::string name;
  for (size_t i = 0; i <= text.size(); i++) {
    if (i < text.size() && (isalnum(text[i]) || text[i] == '_')) {
      name += text[i];
      continue;
    }
    if (std::find(info.privateNames.begin(), info.privateNames.end(), name) !=
        info.privateNames.end())
      result += privateAccess + name;
    else if (std::find(info.sharedNames.begin(), info.sharedNames.end(),
                       name) != info.sharedNames.end())
      result += "(*sd->" + name + ")";
    else
      result += name;
    name.clear();
    if (i < text.size())
      result += text[i];
  }
  return result;
}

static std::string printBlock(Stmt *body, const std::string &indent,
                              const ProteasLoop &info,
                              const std::string &privateAccess,
                              ASTContext &context) {
  std::string code = indent + "{\n";
  if (auto *compound = dyn_cast<CompoundStmt>(body)) {
    std::vector<Stmt *> stmts(compound->body_begin(), compound->body_end());
    code += blockLines(compound, indent + "\t", info, privateAccess, context);
  } else {
    code += printStmt(body, indent + "\t", info, privateAccess, context);
  }
  code += indent + "}\n";
  return code;
}

static std::string printStmt(Stmt *stmt, const std::string &indent,
                             const ProteasLoop &info,
                             const std::string &privateAccess,
                             ASTContext &context) {
  if (auto *ifStmt = dyn_cast<IfStmt>(stmt)) {
    std::string code =
        indent + "if (" +
        rewriteStmt(ifStmt->getCond(), info, privateAccess, context) + ") \n" +
        printBlock(ifStmt->getThen(), indent, info, privateAccess, context);
    Stmt *elseStmt = ifStmt->getElse();
    if (auto *elseIf = dyn_cast_or_null<IfStmt>(elseStmt))
      code += indent + "else " +
              printStmt(elseIf, indent, info, privateAccess, context)
                  .substr(indent.size());
    else if (elseStmt)
      code += indent + (isa<CompoundStmt>(elseStmt) ? "else \n" : "else\n") +
              printBlock(elseStmt, indent, info, privateAccess, context);
    return code;
  }

  if (auto *whileStmt = dyn_cast<WhileStmt>(stmt))
    return indent + "while (" +
           rewriteStmt(whileStmt->getCond(), info, privateAccess, context) +
           ") \n" +
           printBlock(whileStmt->getBody(), indent, info, privateAccess,
                      context);

  if (auto *doStmt = dyn_cast<DoStmt>(stmt))
    return indent + "do \n" +
           printBlock(doStmt->getBody(), indent, info, privateAccess, context) +
           indent + "while (" +
           rewriteStmt(doStmt->getCond(), info, privateAccess, context) +
           ");\n";

  if (auto *forStmt = dyn_cast<ForStmt>(stmt)) {
    std::string init, cond, inc;
    if (forStmt->getInit())
      init = rewriteStmt(forStmt->getInit(), info, privateAccess, context);
    if (!init.empty() && init.back() == ';')
      init.pop_back();
    if (forStmt->getCond())
      cond = rewriteStmt(forStmt->getCond(), info, privateAccess, context);
    if (forStmt->getInc())
      inc = rewriteStmt(forStmt->getInc(), info, privateAccess, context);
    return indent + "for (" + init + "; " + cond + "; " + inc + ")\n" +
           printBlock(forStmt->getBody(), indent, info, privateAccess, context);
  }

  if (auto *switchStmt = dyn_cast<SwitchStmt>(stmt))
    return indent + "switch (" +
           rewriteStmt(switchStmt->getCond(), info, privateAccess, context) +
           ") \n" +
           printBlock(switchStmt->getBody(), indent, info, privateAccess,
                      context);

  if (auto *caseStmt = dyn_cast<CaseStmt>(stmt))
    return indent + "case " +
           rewriteStmt(caseStmt->getLHS(), info, privateAccess, context) +
           ": \n" +
           printBlock(caseStmt->getSubStmt(), indent, info, privateAccess,
                      context);

  if (auto *defaultStmt = dyn_cast<DefaultStmt>(stmt))
    return indent + "default: \n" +
           printBlock(defaultStmt->getSubStmt(), indent, info, privateAccess,
                      context);

  if (isa<CompoundStmt>(stmt))
    return printBlock(stmt, indent, info, privateAccess, context);

  if (auto *label = dyn_cast<LabelStmt>(stmt))
    return indent + std::string(label->getName()) + ":\n" +
           printStmt(label->getSubStmt(), indent, info, privateAccess, context);

  std::string code = indent + rewriteStmt(stmt, info, privateAccess, context);

  if (needsSemicolon(stmt))
    code += ";";
  return code + "\n";
}
