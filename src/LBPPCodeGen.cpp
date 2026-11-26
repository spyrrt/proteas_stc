#include "LBPPCodeGen.h"
#include "CodeGen.h"
#include "StageAnalysis.h"
#include "StmtPrinter.h"

using namespace clang;

std::string generateLBPPFunc(const ProteasLoop &info, int loopId,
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

  std::string condition = stmtText(info.condition, info, "pd->", context);
  code +=
      "\t\tlbpp_token_synchronization_acquire(&lbpp->ts, lbpp, 0, "
      "thread.id);\n\n"
      "\t\tif (lbpp->loop_condition)\n\t\t{\n"
      "\t\t\tlbpp->loop_condition = (" +
      condition +
      ");\n\n"
      "\t\t\tif (lbpp->loop_condition)\n\t\t\t{\n"
      "\t\t\t\tloop_condition = 1;\n" +
      (!info.stages[0].stmts.empty() && isBlock(info.stages[0].stmts.front())
           ? "\n"
           : "") +
      printStmts(info.stages[0].stmts, "\t\t\t\t", info, "pd->", context) +
      "\t\t\t}\n\t\t}\n\n"
      "\t\tlbpp_token_synchronization_release(&lbpp->ts, 0);\n\n";

  code += "\t\tif (loop_condition)\n\t\t{\n";
  int token = 1;
  for (size_t i = 1; i < info.stages.size(); i++) {
    const Stage &stage = info.stages[i];
    bool sequential = !isParallel(info, i);
    std::string id = std::to_string(token);
    if (i > 1) {
      if (!isParallel(info, i - 1) ||
          isBlock(info.stages[i - 1].stmts.back()) ||
          (!sequential && isBlock(stage.stmts.front())))
        code += "\n";
    }

    if (sequential) {
      code += "\t\t\tlbpp_token_synchronization_acquire(&lbpp->ts, lbpp, " +
              id + ", thread.id);\n";
      if (isBlock(stage.stmts.front()))
        code += "\n";
    }
    code += printStmts(stage.stmts, "\t\t\t", info, "pd->", context);
    if (sequential) {
      if (isBlock(stage.stmts.back()))
        code += "\n";
      code +=
          "\t\t\tlbpp_token_synchronization_release(&lbpp->ts, " + id + ");\n";
      token++;
    }
  }
  code += "\t\t}\n\t}\n\n";
  code += "\tfree(pd);\n}\n\n";
  return code;
}

std::string generateLBPPChunkedFunc(const ProteasLoop &info, int loopId,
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

  std::string condition = stmtText(info.condition, info, "pd[c].", context);

  code +=
      "\t\tlbpp_token_synchronization_acquire(&lbpp->ts, lbpp, 0, "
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
      printStmts(info.stages[0].stmts, "\t\t\t\t\t", info, "pd[c].", context) +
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
    bool sequential = !isParallel(info, i);
    std::string id = std::to_string(token);
    if (i > 1)
      code += "\n";

    if (sequential)
      code += "\t\t\tlbpp_token_synchronization_acquire(&lbpp->ts, lbpp, " +
              id + ", thread.id);\n\n";
    code += "\t\t\tfor (c = 0; c < chunk_size; c++)\n"
            "\t\t\t{\n";
    code += printStmts(stage.stmts, "\t\t\t\t", info, "pd[c].", context);
    code += "\t\t\t}\n";
    if (sequential) {
      code += "\n\t\t\tlbpp_token_synchronization_release(&lbpp->ts, " + id +
              ");\n";
      token++;
    }
  }
  code += "\t\t}\n"
          "\t}\n\n"
          "\tfree(pd);\n"
          "}\n\n";
  return code;
}

std::string generateLBPPSetupDecls(const ProteasLoop & /*info*/, int loopId) {
  return setupDeclsStart(loopId, "lbpp") + executedFuncCode(loopId);
}

std::string generateLBPPSetupCode(const ProteasLoop &info, int loopId) {
  std::string prefix = loopName(loopId);
  int sequentialCount = countSequentialStages(info, info.stages.size());
  return setupCodeStart() + "\tlbpp_initialize(&" + prefix + "_lbpp, " +
         info.numThreads + ", " + info.chunkSize + ", " +
         std::to_string(sequentialCount) + ", " + prefix +
         "_executed_func, sizeof(struct " + prefix + "_shared_data_t));\n\n" +
         setupCodeEnd(info, loopId, "lbpp");
}
