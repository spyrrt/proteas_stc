#include "URTSCodeGen.h"
#include "CodeGen.h"
#include "StageAnalysis.h"
#include "StmtPrinter.h"
#include "clang/AST/ASTContext.h"
#include <string>

using namespace clang;

static std::string bufferAction(const ProteasLoop &info, size_t i) {
  if (i == info.stages.size() - 1)
    return "\t\turts_buffer_release(urts, task->pos);\n";
  return "\t\turts_buffer_write(urts, " + std::to_string(i + 1) +
         ", task->pos);\n";
}

static std::string generateURTSStageFunc(const ProteasLoop &info, int loopId,
                                         size_t i, bool chunked,
                                         ASTContext &context) {
  std::string prefix = loopName(loopId);
  std::string privateType = "struct " + prefix + "_private_data_t";
  std::string sharedType = "struct " + prefix + "_shared_data_t";
  std::string access = chunked ? "pd[c]." : "pd->";
  std::string code;
  const std::vector<Stmt *> &stmts = info.stages[i].stmts;
  bool lastIsBlock =
      !info.stages[0].stmts.empty() && isBlock(info.stages[0].stmts.back());

  code = "void " + prefix + (chunked ? "_chunked_func" : "_func") +
         std::to_string(i) +
         "(void *transformation, struct proteas_thread_data_t thread)\n"
         "{\n"
         "\tstruct urts_transformation_t *urts = (struct "
         "urts_transformation_t *) transformation;\n"
         "\tstruct urts_task_data_t *task;\n"
         "\t" +
         privateType +
         " *pd;\n"
         "\t" +
         sharedType + " *sd = (" + sharedType + " *) urts->sd;\n\n";

  if (i == 0)
    code += "\tint loop_condition;\n";
  if (chunked)
    code += "\tunsigned int c;\n";
  if (i == 0 || chunked)
    code += "\n";

  if (i == 0 && chunked) {
    std::string condition = stmtText(info.condition, info, access, context);
    code += "\tdo\n"
            "\t{\n"
            "\t\ttask = urts_buffer_acquire(urts);\n"
            "\t\tpd = (" +
            privateType +
            " *) task->pd;\n\n"
            "\t\tc = 0;\n\n"
            "\t\twhile (c < urts->current_chunk_size && (loop_condition = (" +
            condition +
            ")))\n"
            "\t\t{\n" +
            printStmts(info.stages[0].stmts, "\t\t\t", info, access, context);

    if (lastIsBlock)
      code += "\n";

    code += "\t\t\tc++;\n"
            "\t\t}\n\n"
            "\t\ttask->chunk_size = c;\n\n"
            "\t\tif (task->chunk_size > 0)\n"
            "\t\t{\n"
            "\t" +
            bufferAction(info, i) +
            "\n"
            "\t\t\tif (!loop_condition)\n"
            "\t\t\t{\n"
            "\t\t\t\turts->ticket_counter[0]++;\n"
            "\t\t\t}\n"
            "\t\t}\n"
            "\t}\n"
            "\twhile (loop_condition);\n\n"
            "\turts_rts_terminate(urts);\n"
            "}\n\n";
    return code;
  }

  if (i == 0) {
    std::string condition = stmtText(info.condition, info, access, context);
    code += "\tdo\n"
            "\t{\n"
            "\t\ttask = urts_buffer_acquire(urts);\n"
            "\t\tpd = (" +
            privateType +
            " *) task->pd;\n\n"
            "\t\tif ((loop_condition = (" +
            condition +
            ")))\n"
            "\t\t{\n" +
            printStmts(info.stages[0].stmts, "\t\t\t", info, access, context);

    if (lastIsBlock)
      code += "\n";

    code += "\t" + bufferAction(info, i) +
            "\t\t}\n"
            "\t}\n"
            "\twhile (loop_condition);\n\n"
            "\turts_rts_terminate(urts);\n"
            "}\n\n";
    return code;
  }

  std::string read =
      isParallel(info, i) ? "urts_buffer_read_atomic" : "urts_buffer_read";

  code += "\twhile ((task = " + read + "(urts, " + std::to_string(i) +
          ")) != NULL)\n"
          "\t{\n"
          "\t\tpd = (" +
          privateType + " *) task->pd;\n\n";

  if (chunked)
    code += "\t\tfor (c = 0; c < task->chunk_size; c++)\n"
            "\t\t{\n" +
            printStmts(stmts, "\t\t\t", info, access, context) + "\t\t}\n\n";
  else {
    code += printStmts(stmts, "\t\t", info, access, context);

    if (isBlock(stmts.back()))
      code += "\n";
  }

  code += bufferAction(info, i) + "\t}\n"
                                  "}\n\n";

  return code;
}

std::string generateURTSSetupDecls(const ProteasLoop &info, int loopId) {
  std::string prefix = loopName(loopId);
  size_t count = info.stages.size();
  std::vector<std::string> localThreads;
  for (size_t i = 0; i < count; i++)
    localThreads.push_back(isParallel(info, i) ? info.numThreads : "1");

  return setupDeclsStart(loopId, "urts") + "\n" +
         arrayCode("unsigned int " + prefix + "_local_threads[" +
                       std::to_string(count) + "]",
                   localThreads) +
         executedFuncArrayCode(loopId, count);
}

std::string generateURTSSetupCode(const ProteasLoop &info, int loopId) {
  std::string prefix = loopName(loopId);
  std::string localThreads;
  for (size_t i = 0; i < info.stages.size(); i++) {
    if (i > 0)
      localThreads += " + ";
    localThreads += isParallel(info, i) ? threadsText(info) : "1";
  }

  return setupCodeStart() + "\turts_initialize(&" + prefix + "_urts, " +
         localThreads + ", " + info.chunkSize + ", " + info.bufferSize + ", " +
         std::to_string(info.stages.size()) + ", " + prefix +
         "_local_threads, " + prefix + "_executed_func, sizeof(struct " +
         prefix + "_private_data_t), sizeof(struct " + prefix +
         "_shared_data_t));\n\n" + setupCodeEnd(info, loopId, "urts");
}

std::string generateURTSFuncs(const ProteasLoop &info, int loopId,
                              ASTContext &context) {
  std::string code;
  for (size_t i = 0; i < info.stages.size(); i++)
    code += generateURTSStageFunc(info, loopId, i, false, context);
  return code;
}

std::string generateURTSChunkedFuncs(const ProteasLoop &info, int loopId,
                                     ASTContext &context) {
  std::string code;
  for (size_t i = 0; i < info.stages.size(); i++)
    code += generateURTSStageFunc(info, loopId, i, true, context);
  return code;
}
