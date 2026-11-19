#include "PipelightCodeGen.h"
#include "CodeGen.h"
#include "StageAnalysis.h"
#include "clang/AST/ASTContext.h"
#include <string>

using namespace clang;

static bool isParallel(const ProteasLoop &info, size_t i) {
  return info.stages[i].type == StageType::Parallel;
}

static std::vector<size_t> groupStarts(const ProteasLoop &info) {
  std::vector<size_t> starts = {0};
  for (size_t i = 1; i < info.stages.size(); i++) {
    if (!isParallel(info, i) && isParallel(info, i - 1))
      starts.push_back(i);
  }
  return starts;
}

static size_t groupEnd(const ProteasLoop &info, size_t group) {
  std::vector<size_t> starts = groupStarts(info);
  return group + 1 < starts.size() ? starts[group + 1] : info.stages.size();
}

static int ticketNum(const ProteasLoop &info, size_t stage) {
  int count = 0;
  for (size_t i = 0; i < stage; i++) {
    if (!isParallel(info, i))
      count++;
  }
  return count;
}

static std::string threadsText(const ProteasLoop &info) {
  std::string numThreads = info.numThreads;
  if (numThreads.find_first_not_of("abcdefghijklmnopqrstuvwxyz"
                                   "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
                                   "0123456789_") != std::string::npos)
    numThreads = "(" + numThreads + ")";
  return numThreads;
}

static std::string groupThreads(const ProteasLoop &info, size_t first,
                                size_t end) {
  std::string code;
  for (size_t i = first; i < end; i++) {
    if (i > first)
      code += " + ";
    code += isParallel(info, i) ? threadsText(info) : "1";
  }
  return code;
}

static std::string stagesCode(const ProteasLoop &info, size_t first, size_t end,
                              bool tickets, bool chunked,
                              const std::string &indent, ASTContext &context) {
  std::string access = chunked ? "pd[c]." : "pd->";
  std::string code;
  for (size_t i = first; i < end; i++) {
    const Stage &stage = info.stages[i];
    bool sync = tickets && !isParallel(info, i);
    std::string t = std::to_string(ticketNum(info, i));

    if (i > first) {
      bool beforeSync = tickets && !isParallel(info, i - 1);
      if (chunked || beforeSync || isBlock(info.stages[i - 1].stmts.back()) ||
          (!sync && isBlock(stage.stmts.front())))
        code += "\n";
    }

    if (sync) {
      code += indent +
              "pipelight_ticket_synchronization_acquire(&pipelight->ts, " + t +
              ", task->ticket);\n";
      if (chunked || isBlock(stage.stmts.front()))
        code += "\n";
    }

    if (chunked)
      code += indent + "for (c = 0; c < task->chunk_size; c++)\n" + indent +
              "{\n" +
              stmtLines(stage.stmts, 0, indent + "\t", info, access, context) +
              indent + "}\n";
    else
      code += stmtLines(stage.stmts, 0, indent, info, access, context);

    if (sync) {
      if (chunked || isBlock(stage.stmts.back()))
        code += "\n";
      code += indent +
              "pipelight_ticket_synchronization_release(&pipelight->ts, " + t +
              ");\n";
    }
  }
  return code;
}

static std::string taskEnd(const ProteasLoop &info, size_t group, size_t first,
                           size_t end, bool tickets, bool chunked,
                           const std::string &indent) {
  std::string code;
  bool lastSync = end > first && tickets && !isParallel(info, end - 1);
  bool lastBlock = end > first && isBlock(info.stages[end - 1].stmts.back());
  if (group + 1 < groupStarts(info).size()) {
    if (end > first)
      code += "\n";
    code += indent + "pipelight_multi_linked_list_insert(&pipelight->mlist[" +
            std::to_string(group) + "], task);\n";
  } else {
    if (end > first && (chunked || lastSync || lastBlock))
      code += "\n";
    code += indent + "free(task->pd);\n" + indent + "free(task);\n";
  }
  return code;
}

static std::string generatePipelightFunc(const ProteasLoop &info, int loopId,
                                         size_t group, bool chunked,
                                         ASTContext &context) {
  std::string prefix = loopName(loopId);
  std::string privateType = "struct " + prefix + "_private_data_t";
  std::string sharedType = "struct " + prefix + "_shared_data_t";
  std::string access = chunked ? "pd[c]." : "pd->";
  std::vector<size_t> starts = groupStarts(info);
  size_t first = starts[group];
  size_t end = groupEnd(info, group);

  std::string code =
      "void " + prefix + (chunked ? "_chunked_func" : "_func") +
      std::to_string(group) +
      "(void *transformation, struct proteas_thread_data_t thread)\n"
      "{\n"
      "\tstruct pipelight_transformation_t *pipelight = (struct "
      "pipelight_transformation_t *) transformation;\n"
      "\tstruct pipelight_task_data_t *task;\n"
      "\t" +
      privateType +
      " *pd;\n"
      "\t" +
      sharedType + " *sd = (" + sharedType + " *) pipelight->sd;\n";

  if (group == 0 && !chunked)
    code += "\tint loop_condition;\n";
  if (chunked)
    code += "\tunsigned int c;\n";
  code += "\n";

  if (group == 0) {
    std::string condition =
        rewriteStmt(info.stages[0].stmts[0], info, access, context);
    const std::vector<Stmt *> &stage0 = info.stages[0].stmts;
    code += "\twhile (pipelight->loop_condition)\n"
            "\t{\n"
            "\t\ttask = (struct pipelight_task_data_t *) "
            "malloc(sizeof(struct pipelight_task_data_t));\n";
    if (chunked)
      code += "\t\ttask->pd = malloc(pipelight->current_chunk_size * sizeof(" +
              privateType + "));\n";
    else
      code += "\t\ttask->pd = malloc(sizeof(" + privateType + "));\n";
    code += "\t\tpd = (" + privateType +
            " *) task->pd;\n\n"
            "\t\ttask->ticket = "
            "pipelight_ticket_synchronization_get_ticket(&pipelight->ts);\n\n";

    if (chunked) {
      code += "\t\tc = 0;\n\n"
              "\t\tpipelight_ticket_synchronization_acquire(&pipelight->ts, 0, "
              "task->ticket);\n\n"
              "\t\tif (pipelight->loop_condition)\n"
              "\t\t{\n"
              "\t\t\twhile (c < pipelight->current_chunk_size && "
              "pipelight->loop_condition)\n"
              "\t\t\t{\n"
              "\t\t\t\tpipelight->loop_condition = (" +
              condition +
              ");\n\n"
              "\t\t\t\tif (pipelight->loop_condition)\n"
              "\t\t\t\t{\n" +
              stmtLines(stage0, 1, "\t\t\t\t\t", info, access, context);
      if (stage0.size() > 1 && isBlock(stage0.back()))
        code += "\n";
      code += "\t\t\t\t\tc++;\n"
              "\t\t\t\t}\n"
              "\t\t\t}\n"
              "\t\t}\n\n"
              "\t\tpipelight_ticket_synchronization_release(&pipelight->ts, "
              "0);\n\n"
              "\t\ttask->chunk_size = c;\n\n"
              "\t\tif (task->chunk_size > 0)\n"
              "\t\t{\n";
    } else {
      code += "\t\tloop_condition = 0;\n\n"
              "\t\tpipelight_ticket_synchronization_acquire(&pipelight->ts, 0, "
              "task->ticket);\n\n"
              "\t\tif (pipelight->loop_condition)\n"
              "\t\t{\n"
              "\t\t\tpipelight->loop_condition = (" +
              condition +
              ");\n\n"
              "\t\t\tif (pipelight->loop_condition)\n"
              "\t\t\t{\n"
              "\t\t\t\tloop_condition = 1;\n";
      if (stage0.size() > 1 && isBlock(stage0[1]))
        code += "\n";
      code += stmtLines(stage0, 1, "\t\t\t\t", info, access, context) +
              "\t\t\t}\n"
              "\t\t}\n\n"
              "\t\tpipelight_ticket_synchronization_release(&pipelight->ts, "
              "0);\n\n"
              "\t\tif (loop_condition)\n"
              "\t\t{\n";
    }

    code += stagesCode(info, 1, end, true, chunked, "\t\t\t", context) +
            taskEnd(info, group, 1, end, true, chunked, "\t\t\t") +
            "\t\t}\n"
            "\t}\n";
  } else {
    bool tickets = groupThreads(info, first, end) != "1";
    code += "\twhile ((task = pipelight_multi_linked_list_delete_min("
            "&pipelight->mlist[" +
            std::to_string(group - 1) +
            "])) != NULL)\n"
            "\t{\n"
            "\t\tpd = (" +
            privateType + " *) task->pd;\n\n" +
            stagesCode(info, first, end, tickets, chunked, "\t\t", context) +
            taskEnd(info, group, first, end, tickets, chunked, "\t\t") +
            "\t}\n";
  }

  if (group + 1 < starts.size())
    code += "\n\tpipelight_multi_linked_list_terminate(&pipelight->mlist[" +
            std::to_string(group) + "]);\n";
  return code + "}\n\n";
}

std::string generatePipelightSetupDecls(const ProteasLoop &info, int loopId) {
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
          "\tstruct pipelight_transformation_t " +
          prefix +
          "_pipelight;\n"
          "\tstruct " +
          prefix + "_shared_data_t *" + prefix + "_sd;\n\n";

  std::vector<size_t> starts = groupStarts(info);
  size_t count = starts.size();
  std::string localThreadsCode;
  std::string funcsCode;
  for (size_t i = 0; i < count; i++) {
    if (i == 0) {
      localThreadsCode = "\tunsigned int " + prefix +
                         "_decoupled_local_threads[" + std::to_string(count) +
                         "] = {";
      funcsCode = "\tvoid (*" + prefix + "_executed_func[" +
                  std::to_string(count) +
                  "][2]) (void *, struct proteas_thread_data_t) = {";
    } else {
      localThreadsCode += ", ";
      funcsCode += ", ";
    }

    localThreadsCode += groupThreads(info, starts[i], groupEnd(info, i));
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

std::string generatePipelightSetupCode(const ProteasLoop &info, int loopId) {
  std::string prefix = loopName(loopId);
  std::string sharedType = "struct " + prefix + "_shared_data_t";
  std::string total = groupThreads(info, 0, info.stages.size());
  int sequential = ticketNum(info, info.stages.size());
  size_t groups = groupStarts(info).size();

  std::string code;
  code += "#ifdef PROTEAS_CPU_AFFINITIES\n"
          "\tproteas_rts_initialization(1);\n"
          "#else\n"
          "\tproteas_rts_initialization(0);\n"
          "#endif\n\n"
          "\tpipelight_initialize(&" +
          prefix + "_pipelight, " + total + ", " + info.chunkSize + ", " +
          std::to_string(sequential) + ", " + std::to_string(groups) + ", " +
          prefix + "_decoupled_local_threads, " + prefix +
          "_executed_func, sizeof(" + sharedType +
          "));\n\n"
          "\t" +
          prefix + "_sd = (" + sharedType + " *) " + prefix +
          "_pipelight.sd;\n\n";

  for (const std::string &name : info.sharedNames)
    code += "\t" + prefix + "_sd->" + name + " = &" + name + ";\n";

  code += "\n"
          "\tproteas_rts_run_threads();\n"
          "\tproteas_rts_join_threads();\n\n"
          "\tpipelight_release_memory(&" +
          prefix + "_pipelight);\n";

  return code;
}

std::string generatePipelightFuncs(const ProteasLoop &info, int loopId,
                                   ASTContext &context) {
  std::string code;
  for (size_t g = 0; g < groupStarts(info).size(); g++)
    code += generatePipelightFunc(info, loopId, g, false, context);
  return code;
}

std::string generatePipelightChunkedFuncs(const ProteasLoop &info, int loopId,
                                          ASTContext &context) {
  std::string code;
  for (size_t g = 0; g < groupStarts(info).size(); g++)
    code += generatePipelightFunc(info, loopId, g, true, context);
  return code;
}
