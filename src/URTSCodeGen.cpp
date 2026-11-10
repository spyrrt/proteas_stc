#include "URTSCodeGen.h"
#include "CodeGen.h"
#include "StageAnalysis.h"
#include "clang/AST/ASTContext.h"
#include <string>

using namespace clang;

static bool isParallel(const ProteasLoop &info, size_t i) {
  return info.stages[i].type == StageType::Parallel;
}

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
      info.stages[0].stmts.size() > 1 && isBlock(info.stages[0].stmts.back());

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
    std::string condition =
        rewriteStmt(info.stages[0].stmts[0], info, access, context);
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
            stmtLines(info.stages[0].stmts, 1, "\t\t\t", info, access, context);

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
    std::string condition =
        rewriteStmt(info.stages[0].stmts[0], info, access, context);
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
            stmtLines(info.stages[0].stmts, 1, "\t\t\t", info, access, context);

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
            stmtLines(stmts, 0, "\t\t\t", info, access, context) + "\t\t}\n\n";
  else {
    code += stmtLines(stmts, 0, "\t\t", info, access, context);

    if (isBlock(stmts.back()))
      code += "\n";
  }

  code += bufferAction(info, i) + "\t}\n"
                                  "}\n\n";

  return code;
}

std::string generateURTSSetupDecls(const ProteasLoop &info, int loopId) {
  std::string prefix = loopName(loopId);
  std::string code;

  code += "#ifdef PROTEAS_CPU_AFFINITIES\n"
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
          "\tstruct urts_transformation_t " +
          prefix +
          "_urts;\n"
          "\tstruct " +
          prefix + "_shared_data_t *" + prefix + "_sd;\n\n";

  size_t count = info.stages.size();
  std::string localThreadsCode;
  std::string funcsCode;
  for (size_t i = 0; i < count; i++) {
    if (i == 0) {
      localThreadsCode = "\tunsigned int " + prefix + "_local_threads[" +
                         std::to_string(count) + "] = {";
      funcsCode = "\tvoid (*" + prefix + "_executed_func[" +
                  std::to_string(count) +
                  "][2]) (void *, struct proteas_thread_data_t) = {";
    } else {
      localThreadsCode += ", ";
      funcsCode += ", ";
    }

    localThreadsCode += isParallel(info, i) ? info.numThreads : "1";
    funcsCode += "{" + prefix + "_func" + std::to_string(i) + ", " + prefix +
                 "_chunked_func" + std::to_string(i) + "}";

    if (i == count - 1) {
      localThreadsCode += "};\n";
      funcsCode += "};\n";
    }
  }
  code += localThreadsCode + funcsCode;
  return code;
}

std::string generateURTSSetupCode(const ProteasLoop &info, int loopId) {
  std::string prefix = loopName(loopId);
  std::string sharedType = "struct " + prefix + "_shared_data_t";
  std::string privateType = "struct " + prefix + "_private_data_t";

  std::string numThreads = info.numThreads;
  if (numThreads.find_first_not_of("abcdefghijklmnopqrstuvwxyz"
                                   "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
                                   "0123456789_") != std::string::npos)
    numThreads = "(" + numThreads + ")";
  std::string localThreads;
  for (size_t i = 0; i < info.stages.size(); i++) {
    if (i > 0)
      localThreads += " + ";

    localThreads += isParallel(info, i) ? numThreads : "1";
  }

  std::string code;
  code += "#ifdef PROTEAS_CPU_AFFINITIES\n"
          "\tproteas_rts_initialization(1);\n"
          "#else\n"
          "\tproteas_rts_initialization(0);\n"
          "#endif\n\n"
          "\turts_initialize(&" +
          prefix + "_urts, " + localThreads + ", " + info.chunkSize + ", " +
          info.bufferSize + ", " + std::to_string(info.stages.size()) + ", " +
          prefix + "_local_threads, " + prefix + "_executed_func, sizeof(" +
          privateType + "), sizeof(" + sharedType +
          "));\n\n"
          "\t" +
          prefix + "_sd = (" + sharedType + " *) " + prefix + "_urts.sd;\n\n";

  for (const std::string &name : info.sharedNames)
    code += "\t" + prefix + "_sd->" + name + " = &" + name + ";\n";

  code += "\n"
          "\tproteas_rts_run_threads();\n"
          "\tproteas_rts_join_threads();\n\n"
          "\turts_release_memory(&" +
          prefix + "_urts);\n";

  return code;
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
