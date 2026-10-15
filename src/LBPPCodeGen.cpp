#include "LBPPCodeGen.h"

#include "clang/AST/Expr.h"
#include "clang/AST/RecursiveASTVisitor.h"
#include "clang/Lex/Lexer.h"
#include "clang/Rewrite/Core/Rewriter.h"
#include "llvm/Support/raw_ostream.h"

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

static std::string loopName(int loopId) {
  return "loop_" + std::to_string(loopId);
}

static std::string declare(QualType type, const std::string &name,
                           const PrintingPolicy &policy) {
  std::string result;
  llvm::raw_string_ostream os(result);
  type.print(os, policy, name);
  return os.str();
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

static std::string rewriteStmt(Stmt *stmt, const ProteasLoop &info,
                               const std::string &privateAccess,
                               ASTContext &context) {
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

static std::string stmtLines(const std::vector<Stmt *> &stmts, size_t first,
                             const std::string &indent, const ProteasLoop &info,
                             const std::string &privateAccess,
                             ASTContext &context) {
  std::string code;
  for (size_t i = first; i < stmts.size(); i++) {
    code += indent + rewriteStmt(stmts[i], info, privateAccess, context);
    if (needsSemicolon(stmts[i]))
      code += ";";
    code += "\n";
  }
  return code;
}

std::string generateFunc(const ProteasLoop &info, int loopId,
                         ASTContext &context) {
  std::string prefix = loopName(loopId);
  std::string privateType = "struct " + prefix + "_private_data_t";
  std::string sharedType = "struct " + prefix + "_shared_data_t";
  std::string code;

  code +=
      "void " + prefix +
      "_func(void *transformation, struct proteas_thread_data_t thread)\n{\n" +
      "\tstruct lbpp_transformation_t *lbpp = (struct lbpp_transformation_t *) "
      "transformation;\n" +
      "\t" + privateType + " *pd = (" + privateType + " *) malloc(sizeof(" +
      privateType + "));\n" + "\t" + sharedType + " *sd = (" + sharedType +
      " *) lbpp->sd;\n\n" + "\tint loop_condition;\n\n" +
      "\twhile (lbpp->loop_condition)\n\t{\n" + "\t\tloop_condition = 0;\n\n";

  std::string condition =
      rewriteStmt(info.stages[0].stmts[0], info, "pd->", context);
  code +=
      "\t\tlbpp_token_synchronization_acquire(&lbpp->ts, lbpp, 0, "
      "thread.id);\n\n"
      "\t\tif (lbpp->loop_condition)\n\t\t{\n"
      "\t\t\tlbpp->loop_condition = (" +
      condition +
      ");\n\n"
      "\t\t\tif (lbpp->loop_condition)\n\t\t\t{\n"
      "\t\t\t\tloop_condition = 1;\n" +
      stmtLines(info.stages[0].stmts, 1, "\t\t\t\t", info, "pd->", context) +
      "\t\t\t}\n\t\t}\n\n"
      "\t\tlbpp_token_synchronization_release(&lbpp->ts, 0);\n\n";

  code += "\t\tif (loop_condition)\n\t\t{\n";
  int token = 1;
  for (size_t i = 1; i < info.stages.size(); i++) {
    const Stage &stage = info.stages[i];
    bool sequential = stage.type == StageType::Sequential;
    std::string id = std::to_string(token);

    if (sequential)
      code += "\t\t\tlbpp_token_synchronization_acquire(&lbpp->ts, lbpp, " +
              id + ", thread.id);\n";
    code += stmtLines(stage.stmts, 0, "\t\t\t", info, "pd->", context);
    if (sequential) {
      code +=
          "\t\t\tlbpp_token_synchronization_release(&lbpp->ts, " + id + ");\n";
      token++;
    }
    code += "\n";
  }
  code += "\t\t}\n\t}\n\n";
  code += "\tfree(pd);\n}\n\n";
  return code;
}

std::string generateChunkedFunc(const ProteasLoop &info, int loopId,
                                ASTContext &context) {
  std::string prefix = loopName(loopId);
  std::string privateType = "struct " + prefix + "_private_data_t";
  std::string sharedType = "struct " + prefix + "_shared_data_t";
  std::string code;

  code += "void " + prefix +
          "_chunked_func(void *transformation, struct proteas_thread_data_t "
          "thread)\n"
          "{\n"
          "\tstruct lbpp_transformation_t *lbpp = (struct "
          "lbpp_transformation_t *) transformation;\n"
          "\t" +
          privateType + " *pd = (" + privateType +
          " *) malloc(lbpp->current_chunk_size * sizeof(" + privateType +
          "));\n"
          "\t" +
          sharedType + " *sd = (" + sharedType +
          " *) lbpp->sd;\n\n"
          "\tunsigned int chunk_size, c;\n\n"
          "\twhile (lbpp->loop_condition)\n"
          "\t{\n"
          "\t\tc = 0;\n\n";

  std::string condition =
      rewriteStmt(info.stages[0].stmts[0], info, "pd[c].", context);

  code += "\t\tlbpp_token_synchronization_acquire(&lbpp->ts, lbpp, 0, "
          "thread.id);\n\n"
          "\t\tif (lbpp->loop_condition)\n"
          "\t\t{\n"
          "\t\t\twhile (c < lbpp->current_chunk_size && lbpp->loop_condition)\n"
          "\t\t\t{\n"
          "\t\t\t\tlbpp->loop_condition = (" +
          condition +
          ");\n\n"
          "\t\t\t\tif (lbpp->loop_condition)\n"
          "\t\t\t\t{\n" +
          stmtLines(info.stages[0].stmts, 1, "\t\t\t\t\t", info, "pd[c].",
                    context) +
          "\t\t\t\t\tc++;\n"
          "\t\t\t\t}\n"
          "\t\t\t}\n"
          "\t\t}\n\n"
          "\t\tlbpp_token_synchronization_release(&lbpp->ts, 0);\n\n"
          "\t\tchunk_size = c;\n\n";

  code += "\t\tif (chunk_size > 0)\n"
          "\t\t{\n";
  int token = 1;
  for (size_t i = 1; i < info.stages.size(); i++) {
    const Stage &stage = info.stages[i];
    bool sequential = stage.type == StageType::Sequential;
    std::string id = std::to_string(token);

    if (sequential)
      code += "\t\t\tlbpp_token_synchronization_acquire(&lbpp->ts, lbpp, " +
              id + ", thread.id);\n\n";
    code += "\t\t\tfor (c = 0; c < chunk_size; c++)\n"
            "\t\t\t{\n";
    code += stmtLines(stage.stmts, 0, "\t\t\t\t", info, "pd[c].", context);
    code += "\t\t\t}\n\n";
    if (sequential) {
      code += "\t\t\tlbpp_token_synchronization_release(&lbpp->ts, " + id +
              ");\n\n";
      token++;
    }
  }
  code += "\t\t}\n"
          "\t}\n\n"
          "\tfree(pd);\n"
          "}\n\n";
  return code;
}

std::string generateSetupDecls(const ProteasLoop &info, int loopId) {
  std::string prefix = loopName(loopId);
  std::string code;

  code += "\n"
          "#ifdef PROTEAS_CPU_AFFINITIES\n"
          "\tcpu_set_t " +
          prefix +
          "_cpuset;\n"
          "\tCPU_ZERO(&" +
          prefix +
          "_cpuset);\n"
          "\tCPU_SET(0, &" +
          prefix +
          "_cpuset);\n"
          "\tsched_setaffinity(0, sizeof(" +
          prefix + "_cpuset), &" + prefix +
          "_cpuset);\n"
          "#endif\n\n"
          "\tstruct lbpp_transformation_t " +
          prefix +
          "_lbpp;\n"
          "\tstruct " +
          prefix + "_shared_data_t *" + prefix +
          "_sd;\n"
          "\tvoid (*" +
          prefix +
          "_executed_func[2]) (void *, struct proteas_thread_data_t) = {" +
          prefix + "_func, " + prefix + "_chunked_func};\n";

  return code;
}

std::string generateSetupCode(const ProteasLoop &info, int loopId) {
  std::string prefix = loopName(loopId);
  std::string sharedType = "struct " + prefix + "_shared_data_t";

  int sequential = 0;
  for (const Stage &stage : info.stages) {
    if (stage.type == StageType::Sequential)
      sequential++;
  }

  std::string code;
  code += "#ifdef PROTEAS_CPU_AFFINITIES\n"
          "\tproteas_rts_initialization(1);\n"
          "#else\n"
          "\tproteas_rts_initialization(0);\n"
          "#endif\n\n"
          "\tlbpp_initialize(&" +
          prefix + "_lbpp, " + info.numThreads + ", " + info.chunkSize + ", " +
          std::to_string(sequential) + ", " + prefix +
          "_executed_func, sizeof(" + sharedType +
          "));\n\n"
          "\t" +
          prefix + "_sd = (" + sharedType + " *) " + prefix + "_lbpp.sd;\n\n";

  for (const std::string &name : info.sharedNames)
    code += "\t" + prefix + "_sd->" + name + " = &" + name + ";\n";

  code += "\n"
          "\tproteas_rts_run_threads();\n"
          "\tproteas_rts_join_threads();\n\n"
          "\tlbpp_release_memory(&" +
          prefix + "_lbpp);";

  return code;
}
