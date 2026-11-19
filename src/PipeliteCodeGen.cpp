#include "PipeliteCodeGen.h"
#include "CodeGen.h"
#include "StageAnalysis.h"
#include <string>

using namespace clang;

static std::string resumeSwitch(const ProteasLoop &info, int loopId,
                                const std::string &label,
                                const std::string &indent) {
  std::string id = std::to_string(loopId);
  std::string code =
      indent + "switch (tasklet->stage_sign[0])\n" + indent + "{\n";
  for (size_t i = 0; i <= info.stagePragmas.size(); i++) {
    if (i > 0 && info.stagePragmas[i - 1].type != StageType::Sequential)
      continue;
    std::string s = std::to_string(i + 1);
    if (i > 0)
      code += "\n";
    code += indent + "\tcase " + s + ":\n" + indent + "\t{\n" + indent +
            "\t\tgoto " + label + s + "_" + id + ";\n" + indent + "\t}\n";
  }
  return code + indent + "}\n";
}

static std::string suspendBlock(const ProteasLoop &info, int loopId,
                                const std::string &prefix) {
  std::string id = std::to_string(loopId);
  return "\t\t\t\tpipelite_complete_tasklet(pipelite, tasklet->pos);\n\n"
         "\t\t\t\tgoto " +
         prefix + "complete_tasklet_" + id +
         ";\n\n"
         "\t\t\t\t" +
         prefix + "suspend_tasklet_" + id +
         ":\n"
         "\t\t\t\ttasklet->state = PIPELITE_SUSPENDED;\n\n"
         "\t\t\t\tasm volatile(\"mfence\": : :\"memory\");\n\n"
         "\t\t\t\tif ((tasklet->state == PIPELITE_SUSPENDED) && "
         "pipelite_proceed(pipelite, tasklet->next_stage_id[0], "
         "tasklet->pos) == 0)\n"
         "\t\t\t\t{\n"
         "\t\t\t\t\tif (__sync_bool_compare_and_swap(&tasklet->state, "
         "PIPELITE_SUSPENDED, PIPELITE_EXECUTED))\n"
         "\t\t\t\t\t{\n" +
         resumeSwitch(info, loopId, prefix + "proceed_stage_", "\t\t\t\t\t\t") +
         "\t\t\t\t\t}\n"
         "\t\t\t\t}\n\n"
         "\t\t\t\t" +
         prefix + "complete_tasklet_" + id +
         ":\n"
         "\t\t\t\t;\n";
}

std::string generatePipeliteFunc(const ProteasLoop &info, int loopId,
                                 ASTContext &context) {
  std::string prefix = loopName(loopId);
  std::string privateType = "struct " + prefix + "_private_data_t";
  std::string sharedType = "struct " + prefix + "_shared_data_t";
  std::string id = std::to_string(loopId);
  std::string condition =
      rewriteStmt(info.stages[0].stmts[0], info, "pd->", context);
  ProteasLoop infoWithPragmas = info;

  for (size_t i = 0; i < info.stagePragmas.size(); i++) {
    const StagePragma &pragma = info.stagePragmas[i];
    bool dependent = pragma.type == StageType::Sequential;
    std::string s = std::to_string(i + 2);
    std::string next;
    if (dependent)
      next += "tasklet->stage_sign[0] = " + s + ";\n";
    if (pragma.argument.empty())
      next += "tasklet->next_stage_id[0]++;\n";
    else
      next += "tasklet->next_stage_id[0] = " +
              renameNames(info, pragma.argument, "pd->") + ";\n";
    if (!dependent)
      next += "\n";
    next += "pipelite_update_stage_id(pipelite, tasklet->next_stage_id[0] - 1, "
            "tasklet->pos);\n";
    if (dependent)
      next += "\n"
              "proceed_stage_" +
              s + "_" + id +
              ":\n\n"
              "if (pipelite_proceed(pipelite, tasklet->next_stage_id[0], "
              "tasklet->pos) != 0)\n"
              "{\n"
              "\tgoto suspend_tasklet_" +
              id +
              ";\n"
              "}\n";
    infoWithPragmas.pragmaCode.push_back(next);
  }

  std::string code =
      "void " + prefix +
      "_func(void *transformation, struct proteas_thread_data_t thread)\n"
      "{\n"
      "\tstruct pipelite_transformation_t *pipelite = (struct "
      "pipelite_transformation_t *) transformation;\n"
      "\tstruct pipelite_tasklet_data_t *tasklet;\n"
      "\t" +
      privateType +
      " *pd;\n"
      "\t" +
      sharedType + " *sd = (" + sharedType +
      " *) pipelite->sd;\n\n"
      "\tdo\n"
      "\t{\n"
      "\t\ttasklet = pipelite_get_tasklet(pipelite);\n"
      "\t\tpd = (" +
      privateType + " *) tasklet->pd;\n\n" +
      resumeSwitch(info, loopId, "proceed_stage_", "\t\t") +
      "\n"
      "\t\tproceed_stage_1_" +
      id +
      ":\n\n"
      "\t\tif (pipelite_proceed(pipelite, 1, tasklet->pos) != 0)\n"
      "\t\t{\n"
      "\t\t\tgoto suspend_tasklet_" +
      id +
      ";\n"
      "\t\t}\n\n"
      "\t\tif (pipelite->loop_condition)\n"
      "\t\t{\n"
      "\t\t\tif ((pipelite->loop_condition = (" +
      condition +
      ")))\n"
      "\t\t\t{\n" +
      blockLines(info.loopBody, "\t\t\t\t", infoWithPragmas, "pd->", context) +
      "\n" + suspendBlock(info, loopId, "") +
      "\t\t\t}\n"
      "\t\t\telse\n"
      "\t\t\t{\n"
      "\t\t\t\tpipelite_terminate(pipelite, tasklet->pos);\n"
      "\t\t\t\tpipelite_complete_tasklet(pipelite, tasklet->pos);\n"
      "\t\t\t}\n"
      "\t\t}\n"
      "\t\telse\n"
      "\t\t{\n"
      "\t\t\tpipelite_complete_tasklet(pipelite, tasklet->pos);\n"
      "\t\t}\n"
      "\t}\n"
      "\twhile (pipelite->loop_condition || "
      "pipelite_suspended_tasklets(pipelite));\n"
      "}\n\n";

  return code;
}

std::string generatePipeliteChunkedFunc(const ProteasLoop &info, int loopId,
                                        ASTContext &context) {
  std::string prefix = loopName(loopId);
  std::string privateType = "struct " + prefix + "_private_data_t";
  std::string sharedType = "struct " + prefix + "_shared_data_t";
  std::string id = std::to_string(loopId);
  std::string access = "pd[tasklet->c].";
  std::string code =
      "void " + prefix +
      "_chunked_func(void *transformation, struct proteas_thread_data_t "
      "thread)\n"
      "{\n"
      "\tstruct pipelite_transformation_t *pipelite = (struct "
      "pipelite_transformation_t *) transformation;\n"
      "\tstruct pipelite_tasklet_data_t *tasklet;\n"
      "\t" +
      privateType +
      " *pd;\n"
      "\t" +
      sharedType + " *sd = (" + sharedType +
      " *) pipelite->sd;\n\n"
      "\tdo\n"
      "\t{\n"
      "\t\ttasklet = pipelite_get_chunked_tasklet(pipelite);\n"
      "\t\tpd = (" +
      privateType +
      " *) tasklet->pd;\n\n"
      "\t\tchunked_stage_handler_" +
      id +
      ":\n\n"
      "\t\tswitch (tasklet->stage_sign[tasklet->c])\n"
      "\t\t{\n";

  for (size_t i = 0; i <= info.stagePragmas.size(); i++) {
    bool dependent =
        i == 0 || info.stagePragmas[i - 1].type == StageType::Sequential;
    std::string s = std::to_string(i + 1);
    if (i > 0)
      code += "\n";
    code += "\t\t\tcase " + s +
            ":\n"
            "\t\t\t{\n"
            "\t\t\t\tif (tasklet->next_stage_id[tasklet->c] == "
            "tasklet->min_stage_id)\n"
            "\t\t\t\t{\n";
    if (dependent)
      code += "\t\t\t\t\tif (tasklet->c == 0)\n"
              "\t\t\t\t\t{\n"
              "\t\t\t\t\t\tgoto chunked_proceed_stage_" +
              s + "_" + id +
              ";\n"
              "\t\t\t\t\t}\n\n";
    code += "\t\t\t\t\tgoto chunked_stage_" + s + "_" + id +
            ";\n"
            "\t\t\t\t}\n\n"
            "\t\t\t\tbreak;\n"
            "\t\t\t}\n";
  }

  code +=
      "\t\t}\n\n"
      "\t\tif (tasklet->next_stage_id[tasklet->c] < tasklet->new_min)\n"
      "\t\t{\n"
      "\t\t\ttasklet->new_min = tasklet->next_stage_id[tasklet->c];\n"
      "\t\t}\n\n"
      "\t\twhile (++tasklet->c < tasklet->chunk_size)\n"
      "\t\t{\n"
      "\t\t\tif (tasklet->next_stage_id[tasklet->c] == tasklet->min_stage_id)\n"
      "\t\t\t{\n"
      "\t\t\t\tgoto chunked_stage_handler_" +
      id +
      ";\n"
      "\t\t\t}\n\n"
      "\t\t\tif (tasklet->next_stage_id[tasklet->c] < tasklet->new_min)\n"
      "\t\t\t{\n"
      "\t\t\t\ttasklet->new_min = tasklet->next_stage_id[tasklet->c];\n"
      "\t\t\t}\n"
      "\t\t}\n\n"
      "\t\tchunked_update_stage_id_handler_" +
      id +
      ":\n\n"
      "\t\tpipelite_update_stage_id(pipelite, tasklet->new_min - 1, "
      "tasklet->pos);\n\n"
      "\t\ttasklet->min_stage_id = tasklet->new_min;\n"
      "\t\ttasklet->new_min = ~0;\n\n"
      "\t\ttasklet->c = 0;\n\n"
      "\t\tgoto chunked_stage_handler_" +
      id +
      ";\n\n"
      "\t\tchunked_proceed_stage_1_" +
      id +
      ":\n\n"
      "\t\tif (pipelite_proceed(pipelite, 1, tasklet->pos) != 0)\n"
      "\t\t{\n"
      "\t\t\tgoto chunked_suspend_tasklet_" +
      id +
      ";\n"
      "\t\t}\n\n"
      "\t\tchunked_stage_1_" +
      id +
      ":\n\n"
      "\t\tif (pipelite->loop_condition)\n"
      "\t\t{\n";

  std::string condition =
      rewriteStmt(info.stages[0].stmts[0], info, access, context);

  code += "\t\t\tif ((pipelite->loop_condition = (" + condition +
          ")))\n"
          "\t\t\t{\n";

  ProteasLoop infoWithPragmas = info;
  infoWithPragmas.startsWithBlock = true;
  for (size_t i = 0; i < info.stagePragmas.size(); i++) {
    const StagePragma &pragma = info.stagePragmas[i];
    std::string s = std::to_string(i + 2);
    std::string stage = "tasklet->next_stage_id[tasklet->c] + 1";
    if (!pragma.argument.empty())
      stage = renameNames(info, pragma.argument, access);

    std::string next = "if (tasklet->new_min > " + stage +
                       ")\n"
                       "{\n"
                       "\ttasklet->new_min = " +
                       stage +
                       ";\n"
                       "}\n\n"
                       "tasklet->stage_sign[tasklet->c] = " +
                       s + ";\n";
    if (pragma.argument.empty())
      next += "tasklet->next_stage_id[tasklet->c]++;\n";
    else
      next += "tasklet->next_stage_id[tasklet->c] = " + stage + ";\n";
    next += "\n"
            "if (++tasklet->c < tasklet->chunk_size)\n"
            "{\n"
            "\tgoto chunked_stage_handler_" +
            id +
            ";\n"
            "}\n\n"
            "goto chunked_update_stage_id_handler_" +
            id + ";\n\n";
    if (pragma.type == StageType::Sequential)
      next += "chunked_proceed_stage_" + s + "_" + id +
              ":\n\n"
              "if (pipelite_proceed(pipelite, "
              "tasklet->next_stage_id[tasklet->c], tasklet->pos) != 0)\n"
              "{\n"
              "\tgoto chunked_suspend_tasklet_" +
              id +
              ";\n"
              "}\n\n";
    next += "chunked_stage_" + s + "_" + id + ":\n;\n";
    infoWithPragmas.pragmaCode.push_back(next);
  }
  code +=
      blockLines(info.loopBody, "\t\t\t\t", infoWithPragmas, access, context);

  SourceManager &sm = context.getSourceManager();
  bool lastIsBlock = false;
  if (!info.loopBody->body_empty()) {
    Stmt *last = info.loopBody->body_back();
    lastIsBlock = isBlock(last);
    for (const StagePragma &pragma : info.stagePragmas) {
      if (sm.isBeforeInTranslationUnit(sm.getExpansionLoc(last->getEndLoc()),
                                       pragma.loc))
        lastIsBlock = false;
    }
  }
  if (lastIsBlock)
    code += "\n";

  code += "\t\t\t\ttasklet->next_stage_id[tasklet->c] = ~0;\n\n"
          "\t\t\t\tif (++tasklet->c < tasklet->chunk_size)\n"
          "\t\t\t\t{\n"
          "\t\t\t\t\tgoto chunked_stage_handler_" +
          id +
          ";\n"
          "\t\t\t\t}\n\n" +
          suspendBlock(info, loopId, "chunked_") +
          "\t\t\t}\n"
          "\t\t\telse\n"
          "\t\t\t{\n"
          "\t\t\t\ttasklet->chunk_size = tasklet->c;\n"
          "\t\t\t\tpipelite_chunked_terminate(pipelite, tasklet->pos);\n\n"
          "\t\t\t\tif (tasklet->c == 0)\n"
          "\t\t\t\t{\n"
          "\t\t\t\t\tpipelite_complete_tasklet(pipelite, tasklet->pos);\n"
          "\t\t\t\t}\n"
          "\t\t\t\telse\n"
          "\t\t\t\t{\n"
          "\t\t\t\t\ttasklet->c = 0;\n"
          "\t\t\t\t\tgoto chunked_stage_handler_" +
          id +
          ";\n"
          "\t\t\t\t}\n"
          "\t\t\t}\n"
          "\t\t}\n"
          "\t\telse\n"
          "\t\t{\n"
          "\t\t\tpipelite_complete_tasklet(pipelite, tasklet->pos);\n"
          "\t\t}\n"
          "\t}\n"
          "\twhile (pipelite->loop_condition || "
          "pipelite_suspended_tasklets(pipelite));\n"
          "}\n\n";
  return code;
}

std::string generatePipeliteSetupDecls(const ProteasLoop &info, int loopId) {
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
          "\tstruct pipelite_transformation_t " +
          prefix +
          "_pipelite;\n"
          "\tstruct " +
          prefix + "_shared_data_t *" + prefix +
          "_sd;\n"
          "\tvoid (*" +
          prefix +
          "_executed_func[2]) (void *, struct proteas_thread_data_t) = {" +
          prefix + "_func, " + prefix + "_chunked_func};\n";

  return code;
}

std::string generatePipeliteSetupCode(const ProteasLoop &info, int loopId) {
  std::string prefix = loopName(loopId);
  std::string sharedType = "struct " + prefix + "_shared_data_t";
  std::string privateType = "struct " + prefix + "_private_data_t";
  std::string code;
  code += "#ifdef PROTEAS_CPU_AFFINITIES\n"
          "\tproteas_rts_initialization(1);\n"
          "#else\n"
          "\tproteas_rts_initialization(0);\n"
          "#endif\n\n"
          "\tpipelite_initialize(&" +
          prefix + "_pipelite, " + info.numThreads + ", " + info.chunkSize +
          ", " + info.throttling + ", " + prefix + "_executed_func, sizeof(" +
          privateType + "), sizeof(" + sharedType +
          "));\n\n"
          "\t" +
          prefix + "_sd = (" + sharedType + " *) " + prefix +
          "_pipelite.sd;\n\n";

  for (const std::string &name : info.sharedNames)
    code += "\t" + prefix + "_sd->" + name + " = &" + name + ";\n";

  code += "\n"
          "\tproteas_rts_run_threads();\n"
          "\tproteas_rts_join_threads();\n\n"
          "\tpipelite_release_memory(&" +
          prefix + "_pipelite);\n";

  return code;
}
