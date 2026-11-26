#include "PSDSWPCodeGen.h"
#include "CodeGen.h"
#include "StageAnalysis.h"
#include "StmtPrinter.h"
#include "clang/AST/ASTContext.h"
#include <string>

using namespace clang;

static bool parallelAfterParallel(const ProteasLoop &info, size_t i) {
  return i > 0 && isParallel(info, i) && isParallel(info, i - 1);
}

static std::string inputQueue(const ProteasLoop &info, size_t i) {
  if (parallelAfterParallel(info, i))
    return "psdswp->queue[" + std::to_string(i - 1) + "][thread.local_id][1]";
  if (isParallel(info, i))
    return "psdswp->queue[" + std::to_string(i) + "][thread.local_id][0]";
  if (isParallel(info, i - 1))
    return "psdswp->queue[" + std::to_string(i - 1) + "][next_deq_qid][1]";
  return "psdswp->queue[" + std::to_string(i) + "][0][0]";
}

static std::string outputQueue(const ProteasLoop &info, size_t i) {
  if (isParallel(info, i))
    return "psdswp->queue[" + std::to_string(i) + "][thread.local_id][1]";
  if (isParallel(info, i + 1))
    return "psdswp->queue[" + std::to_string(i + 1) + "][next_enq_qid][0]";
  return "psdswp->queue[" + std::to_string(i + 1) + "][0][0]";
}

static std::string enqueueLines(const ProteasLoop &info, size_t i,
                                const std::string &indent) {
  std::string code =
      indent + "psdswp_enqueue(&" + outputQueue(info, i) + ", task);\n";
  if (!isParallel(info, i) && isParallel(info, i + 1))
    code +=
        indent +
        "next_enq_qid = (next_enq_qid + 1) % psdswp->current_local_threads[" +
        std::to_string(i + 1) + "];\n";
  return code;
}

static std::string terminateOutput(const ProteasLoop &info, size_t i) {
  if (!isParallel(info, i) && isParallel(info, i + 1))
    return "\tfor (i = 0; i < psdswp->current_local_threads[" +
           std::to_string(i + 1) +
           "]; i++)\n"
           "\t{\n"
           "\t\tpsdswp_queue_terminate(&psdswp->queue[" +
           std::to_string(i + 1) +
           "][i][0]);\n"
           "\t}\n";
  return "\tpsdswp_queue_terminate(&" + outputQueue(info, i) + ");\n";
}

static std::string generatePSDSWPStageFunc(const ProteasLoop &info, int loopId,
                                           size_t i, bool chunked,
                                           ASTContext &context) {
  std::string prefix = loopName(loopId);
  std::string privateType = "struct " + prefix + "_private_data_t";
  std::string sharedType = "struct " + prefix + "_shared_data_t";
  std::string access = chunked ? "pd[c]." : "pd->";
  size_t last = info.stages.size() - 1;
  std::string code;
  const std::vector<Stmt *> &stmts = info.stages[i].stmts;
  bool readsRoundRobin =
      i > 0 && !isParallel(info, i) && isParallel(info, i - 1);
  bool writesRoundRobin =
      i < last && !isParallel(info, i) && isParallel(info, i + 1);
  bool lastIsBlock =
      !info.stages[0].stmts.empty() && isBlock(info.stages[0].stmts.back());

  code = "void " + prefix + (chunked ? "_chunked_func" : "_func") +
         std::to_string(i) +
         "(void *transformation, struct proteas_thread_data_t thread)\n"
         "{\n"
         "\tstruct psdswp_transformation_t *psdswp = (struct "
         "psdswp_transformation_t *) transformation;\n"
         "\tstruct psdswp_task_data_t *task;\n"
         "\t" +
         privateType +
         " *pd;\n"
         "\t" +
         sharedType + " *sd = (" + sharedType + " *) psdswp->sd;\n";

  if (i == 0)
    code += "\tint loop_condition;\n";
  if (writesRoundRobin)
    code += "\tunsigned int i;\n";
  if (chunked)
    code += "\tunsigned int c;\n";
  if (i > 0)
    code += "\n";
  if (readsRoundRobin)
    code += "\tunsigned int next_deq_qid = 0;\n";
  if (writesRoundRobin)
    code += "\tunsigned int next_enq_qid = 0;\n";
  if (i == 0 || readsRoundRobin || writesRoundRobin)
    code += "\n";

  if (i == 0 && chunked) {
    std::string condition = stmtText(info.condition, info, access, context);
    code += "\tdo\n"
            "\t{\n"
            "\t\ttask = (struct psdswp_task_data_t *) malloc(sizeof(struct "
            "psdswp_task_data_t));\n"
            "\t\ttask->pd = malloc(psdswp->current_chunk_size * sizeof(" +
            privateType +
            "));\n"
            "\t\tpd = (" +
            privateType +
            " *) task->pd;\n\n"
            "\t\tc = 0;\n\n"
            "\t\twhile (c < psdswp->current_chunk_size && (loop_condition = (" +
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
            "\t\t{\n" +
            enqueueLines(info, 0, "\t\t\t") +
            "\t\t}\n"
            "\t}\n"
            "\twhile (loop_condition);\n\n"
            "\tif (task->chunk_size == 0)\n"
            "\t{\n"
            "\t\tfree(task->pd);\n"
            "\t\tfree(task);\n"
            "\t}\n\n" +
            terminateOutput(info, 0) + "}\n\n";
    return code;
  }

  if (i == 0) {
    std::string condition = stmtText(info.condition, info, access, context);
    code += "\tdo\n"
            "\t{\n"
            "\t\ttask = (struct psdswp_task_data_t *) malloc(sizeof(struct "
            "psdswp_task_data_t));\n"
            "\t\ttask->pd = malloc(sizeof(" +
            privateType +
            "));\n"
            "\t\tpd = (" +
            privateType +
            " *) task->pd;\n\n"
            "\t\tif (loop_condition = (" +
            condition +
            "))\n"
            "\t\t{\n" +
            printStmts(info.stages[0].stmts, "\t\t\t", info, access, context);

    if (lastIsBlock)
      code += "\n";

    code += enqueueLines(info, 0, "\t\t\t") +
            "\t\t}\n"
            "\t}\n"
            "\twhile (loop_condition);\n\n"
            "\tfree(task->pd);\n"
            "\tfree(task);\n\n" +
            terminateOutput(info, 0) + "}\n\n";
    return code;
  }

  code += "\twhile ((task = psdswp_dequeue(&" + inputQueue(info, i) +
          ")) != NULL)\n"
          "\t{\n"
          "\t\tpd = (" +
          privateType + " *) task->pd;\n\n";

  if (readsRoundRobin) {
    code += "\t\tnext_deq_qid = (next_deq_qid + 1) % "
            "psdswp->current_local_threads[" +
            std::to_string(i - 1) + "];\n";
    if (chunked || isBlock(stmts.front()))
      code += "\n";
  }

  if (chunked)
    code += "\t\tfor (c = 0; c < task->chunk_size; c++)\n"
            "\t\t{\n" +
            printStmts(stmts, "\t\t\t", info, access, context) + "\t\t}\n\n";
  else {
    code += printStmts(stmts, "\t\t", info, access, context);

    if (isBlock(stmts.back()))
      code += "\n";
  }

  if (i == last)
    return code + "\t\tfree(task->pd);\n\t\tfree(task);\n\t}\n}\n\n";

  return code + enqueueLines(info, i, "\t\t") + "\t}\n\n" +
         terminateOutput(info, i) + "}\n\n";
}

std::string generatePSDSWPSetupDecls(const ProteasLoop &info, int loopId) {
  std::string prefix = loopName(loopId);
  size_t count = info.stages.size();
  std::string n = std::to_string(count);
  std::vector<std::string> pattern;
  std::vector<std::string> localThreads;

  for (size_t i = 0; i < count; i++) {
    pattern.push_back(isParallel(info, i) ? "0" : "1");
    localThreads.push_back(isParallel(info, i) ? info.numThreads : "1");
  }

  std::string code =
      setupDeclsStart(loopId, "psdswp") + "\n" +
      arrayCode("int " + prefix + "_pattern[" + n + "]", pattern) +
      arrayCode("unsigned int " + prefix + "_local_threads[" + n + "]",
                localThreads) +
      executedFuncArrayCode(loopId, count);

  for (size_t i = 0; i < count; i++) {
    if (parallelAfterParallel(info, i)) {
      code += "\tunsigned int " + prefix + "_j;\n";
      break;
    }
  }
  return code;
}

std::string generatePSDSWPSetupCode(const ProteasLoop &info, int loopId) {
  std::string prefix = loopName(loopId);
  std::string sharedType = "struct " + prefix + "_shared_data_t";

  std::string localThreads;
  for (size_t i = 0; i < info.stages.size(); i++) {
    if (i > 0)
      localThreads += " + ";

    localThreads += isParallel(info, i) ? threadsText(info) : "1";
  }

  std::string code = setupCodeStart() + "\tpsdswp_initialize(&" + prefix +
                     "_psdswp, " + localThreads + ", " + info.chunkSize + ", " +
                     info.queueSize + ", " +
                     std::to_string(info.stages.size()) + ", " + prefix +
                     "_local_threads, " + prefix + "_pattern, " + prefix +
                     "_executed_func, sizeof(" + sharedType + "));\n\n";

  std::string psdswp = prefix + "_psdswp";
  std::string j = prefix + "_j";
  for (size_t i = 0; i < info.stages.size(); i++) {
    if (!parallelAfterParallel(info, i))
      continue;
    std::string queue = psdswp + ".queue[" + std::to_string(i) + "]";
    std::string threads =
        psdswp + ".current_local_threads[" + std::to_string(i) + "]";
    code += "\t" + queue + " = (struct psdswp_queue_t **) malloc(" + threads +
            " * sizeof(struct psdswp_queue_t *));\n\n"
            "\tfor (" +
            j + " = 0; " + j + " < " + threads + "; " + j +
            "++)\n"
            "\t{\n"
            "\t\t" +
            queue + "[" + j +
            "] = (struct psdswp_queue_t *) malloc(2 * sizeof(struct "
            "psdswp_queue_t));\n"
            "\t\tpsdswp_queue_create(&" +
            queue + "[" + j + "][0], " + info.queueSize +
            ");\n"
            "\t\tpsdswp_queue_create(&" +
            queue + "[" + j + "][1], " + info.queueSize +
            ");\n"
            "\t}\n\n";
  }

  code += setupCodeEnd(info, loopId, "psdswp");

  return code;
}

std::string generatePSDSWPFuncs(const ProteasLoop &info, int loopId,
                                ASTContext &context) {
  std::string code;
  for (size_t i = 0; i < info.stages.size(); i++)
    code += generatePSDSWPStageFunc(info, loopId, i, false, context);
  return code;
}

std::string generatePSDSWPChunkedFuncs(const ProteasLoop &info, int loopId,
                                       ASTContext &context) {
  std::string code;
  for (size_t i = 0; i < info.stages.size(); i++)
    code += generatePSDSWPStageFunc(info, loopId, i, true, context);
  return code;
}
