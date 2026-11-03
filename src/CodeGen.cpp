#include "CodeGen.h"
#include "StageAnalysis.h"

#include "clang/AST/Expr.h"
#include "clang/AST/RecursiveASTVisitor.h"
#include "clang/Lex/Lexer.h"
#include "clang/Rewrite/Core/Rewriter.h"
#include "llvm/Support/raw_ostream.h"

#include <cstddef>
#include <set>

using namespace clang;

namespace {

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

std::string generateDataStructs(const ProteasLoop &info, int loopId,
                                ASTContext &context) {
  const PrintingPolicy &policy = context.getPrintingPolicy();
  std::string prefix = loopName(loopId);
  std::string code;

  code += "struct " + prefix + "_shared_data_t\n{\n";
  for (VarDecl *var : info.sharedVars) {
    QualType pointerType = context.getPointerType(var->getType());
    code += "\t" + declare(pointerType, var->getNameAsString(), policy) + ";\n";
  }
  code += "};\n\n";

  code += "struct " + prefix + "_private_data_t\n{\n";
  for (VarDecl *var : info.privateVars)
    code +=
        "\t" + declare(var->getType(), var->getNameAsString(), policy) + ";\n";
  code += "};\n\n";

  return code;
}

std::string rewriteStmt(Stmt *stmt, const ProteasLoop &info,
                        const std::string &privateAccess, ASTContext &context) {
  SourceManager &sm = context.getSourceManager();
  Rewriter rewriter(sm, context.getLangOpts());

  CharSourceRange range = sm.getExpansionRange(stmt->getSourceRange());
  if (range.isTokenRange())
    range = CharSourceRange::getCharRange(
        range.getBegin(), Lexer::getLocForEndOfToken(range.getEnd(), 0, sm,
                                                     context.getLangOpts()));
  FileID file = sm.getFileID(range.getBegin());

  RefCollector collector;
  collector.TraverseStmt(stmt);

  std::set<unsigned> done;
  for (DeclRefExpr *ref : collector.refs) {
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
    if (sm.getFileID(loc) != file)
      continue;

    if (!done.insert(loc.getRawEncoding()).second)
      continue;

    rewriter.ReplaceText(loc, var->getName().size(), replacement);
  }
  return rewriter.getRewrittenText(range);
}

static bool needsSemicolon(Stmt *stmt) {
  return isa<Expr>(stmt) || isa<DoStmt>(stmt) || isa<ReturnStmt>(stmt) ||
         isa<BreakStmt>(stmt) || isa<ContinueStmt>(stmt) || isa<GotoStmt>(stmt);
}

bool isBlock(Stmt *stmt) {
  return isa<IfStmt>(stmt) || isa<SwitchStmt>(stmt) || isa<SwitchCase>(stmt) ||
         isa<CompoundStmt>(stmt);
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

static std::string printBlock(Stmt *body, const std::string &indent,
                              const ProteasLoop &info,
                              const std::string &privateAccess,
                              ASTContext &context) {
  std::string code = indent + "{\n";
  if (auto *compound = dyn_cast<CompoundStmt>(body)) {
    std::vector<Stmt *> stmts(compound->body_begin(), compound->body_end());
    code += stmtLines(stmts, 0, indent + "\t", info, privateAccess, context);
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
    if (ifStmt->getElse())
      code +=
          indent + "else \n" +
          printBlock(ifStmt->getElse(), indent, info, privateAccess, context);
    return code;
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

  std::string code = indent + rewriteStmt(stmt, info, privateAccess, context);
  if (needsSemicolon(stmt))
    code += ";";
  return code + "\n";
}
