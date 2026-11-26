#include "StaticCodeGen.h"
#include "CodeGen.h"
#include "StageAnalysis.h"
#include "StmtPrinter.h"
#include <string>

using namespace clang;

std::string generateStaticFunc(const ProteasLoop &info, int loopId,
                               ASTContext &context) {
  std::string prefix = loopName(loopId);
  std::string privateType = "struct " + prefix + "_private_data_t";
  std::string sharedType = "struct " + prefix + "_shared_data_t";
  std::string code;

  code += "void " + prefix +
          "_func(void *transformation, struct proteas_thread_data_t thread)\n"
          "{\n" +
          "\tstruct staticsched_transformation_t *staticsched = (struct "
          "staticsched_transformation_t *) "
          "transformation;\n" +
          "\tstruct staticsched_tasklet_data_t *tasklet;\n" + "\t" +
          privateType + " *pd;\n" + "\t" + sharedType + " *sd = (" +
          sharedType +
          " *) staticsched->sd;\n\n"
          "\tdo\n"
          "\t{\n"
          "\t\ttasklet = staticsched_get_tasklet(staticsched, thread.id);\n"
          "\t\tpd = (" +
          privateType + " *) tasklet->pd;\n\n";

  std::string condition = stmtText(info.condition, info, "pd->", context);

  ProteasLoop infoWithPragmas = info;
  for (const StagePragma &pragma : info.stagePragmas) {
    std::string next;
    if (pragma.argument.empty())
      next = "tasklet->next_stage_id[0]++;\n";
    else
      next = "tasklet->next_stage_id[0] = " +
             renameNames(info, pragma.argument, "pd->") + ";\n";
    next += "\n"
            "staticsched_update_stage_id(staticsched, "
            "tasklet->next_stage_id[0] - 1, thread.id);\n";
    if (pragma.type == StageType::Sequential)
      next += "staticsched_proceed(staticsched, tasklet->next_stage_id[0], "
              "thread.id);\n";
    infoWithPragmas.pragmaCode.push_back(next);
  }

  code += "\t\tstaticsched_proceed(staticsched, 1, thread.id);\n\n"
          "\t\tif (staticsched->loop_condition)\n"
          "\t\t{\n"
          "\t\t\tif ((staticsched->loop_condition = (" +
          condition +
          ")))\n"
          "\t\t\t{\n" +
          printBlockStmts(info.loopBody, "\t\t\t\t", infoWithPragmas, "pd->",
                          context) +
          "\n";

  code += "\t\t\t\tstaticsched_complete_tasklet(staticsched, thread.id);\n"
          "\t\t\t}\n"
          "\t\t\telse\n"
          "\t\t\t{\n"
          "\t\t\t\tstaticsched_terminate(staticsched, thread.id);\n"
          "\t\t\t\tstaticsched_complete_tasklet(staticsched, thread.id);\n"
          "\t\t\t}\n"
          "\t\t}\n"
          "\t\telse\n"
          "\t\t{\n"
          "\t\t\tstaticsched_complete_tasklet(staticsched, thread.id);\n"
          "\t\t}\n"
          "\t}\n"
          "\twhile (staticsched->loop_condition);\n"
          "}\n\n";

  return code;
}

std::string generateStaticChunkedFunc(const ProteasLoop &info, int loopId,
                                      ASTContext &context) {
  std::string prefix = loopName(loopId);
  std::string privateType = "struct " + prefix + "_private_data_t";
  std::string sharedType = "struct " + prefix + "_shared_data_t";
  std::string code;
  std::string id = std::to_string(loopId);

  code +=
      "void " + prefix +
      "_chunked_func(void *transformation, struct proteas_thread_data_t "
      "thread)\n"
      "{\n"
      "\tstruct staticsched_transformation_t *staticsched = (struct "
      "staticsched_transformation_t *) transformation;\n"
      "\tstruct staticsched_tasklet_data_t *tasklet;\n"
      "\t" +
      privateType +
      " *pd;\n"
      "\t" +
      sharedType + " *sd = (" + sharedType +
      " *) staticsched->sd;\n\n"
      "\tdo\n"
      "\t{\n"
      "\t\ttasklet = staticsched_get_chunked_tasklet(staticsched, thread.id);\n"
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

    if (dependent) {
      code += "\t\t\t\t\tif (tasklet->c == 0)\n"
              "\t\t\t\t\t{\n"
              "\t\t\t\t\t\tgoto chunked_proceed_stage_" +
              s + "_" + id +
              ";\n"
              "\t\t\t\t\t}\n\n";
    }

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
      "\t\tstaticsched_update_stage_id(staticsched, tasklet->new_min - 1, "
      "thread.id);\n\n"
      "\t\ttasklet->min_stage_id = tasklet->new_min;\n"
      "\t\ttasklet->new_min = ~0;\n\n"
      "\t\ttasklet->c = 0;\n\n"
      "\t\tgoto chunked_stage_handler_" +
      id +
      ";\n\n"
      "\t\tchunked_proceed_stage_1" +
      "_" + id +
      ":\n\n"
      "\t\tstaticsched_proceed(staticsched, 1, thread.id);\n\n"
      "\t\tchunked_stage_1" +
      "_" + id +
      ":\n\n"
      "\t\tif (staticsched->loop_condition)\n"
      "\t\t{\n";

  std::string access = "pd[tasklet->c].";
  std::string condition = stmtText(info.condition, info, access, context);

  code += "\t\t\tif ((staticsched->loop_condition = (" + condition +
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
              ":\n"
              "staticsched_proceed(staticsched, "
              "tasklet->next_stage_id[tasklet->c], thread.id);\n\n";
    next += "chunked_stage_" + s + "_" + id + ":\n;\n";
    infoWithPragmas.pragmaCode.push_back(next);
  }
  code += printBlockStmts(info.loopBody, "\t\t\t\t", infoWithPragmas, access,
                          context);

  SourceManager &sm = context.getSourceManager();
  if (bodyEndsWithBlock(info, sm))
    code += "\n";

  code += "\t\t\t\ttasklet->next_stage_id[tasklet->c] = ~0;\n\n"
          "\t\t\t\tif (++tasklet->c < tasklet->chunk_size)\n"
          "\t\t\t\t{\n"
          "\t\t\t\t\tgoto chunked_stage_handler_" +
          id +
          ";\n"
          "\t\t\t\t}\n\n"
          "\t\t\t\tstaticsched_complete_tasklet(staticsched, thread.id);\n"
          "\t\t\t}\n"
          "\t\t\telse\n"
          "\t\t\t{\n"
          "\t\t\t\ttasklet->chunk_size = tasklet->c;\n"
          "\t\t\t\tstaticsched_chunked_terminate(staticsched, thread.id);\n\n"
          "\t\t\t\tif (tasklet->c == 0)\n"
          "\t\t\t\t{\n"
          "\t\t\t\t\tstaticsched_complete_tasklet(staticsched, thread.id);\n"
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
          "\t\t\tstaticsched_complete_tasklet(staticsched, thread.id);\n"
          "\t\t}\n"
          "\t}\n"
          "\twhile (staticsched->loop_condition);\n"
          "}\n\n";

  return code;
}

std::string generateStaticSetupDecls(const ProteasLoop & /*info*/, int loopId) {
  return setupDeclsStart(loopId, "staticsched") + executedFuncCode(loopId);
}

std::string generateStaticSetupCode(const ProteasLoop &info, int loopId) {
  std::string prefix = loopName(loopId);
  return setupCodeStart() + "\tstaticsched_initialize(&" + prefix +
         "_staticsched, " + info.numThreads + ", " + info.chunkSize + ", " +
         prefix + "_executed_func, sizeof(struct " + prefix +
         "_private_data_t), sizeof(struct " + prefix + "_shared_data_t));\n\n" +
         setupCodeEnd(info, loopId, "staticsched");
}
