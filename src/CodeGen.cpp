#include "CodeGen.h"
#include "StageAnalysis.h"
#include "StmtPrinter.h"

#include "clang/AST/TypeLoc.h"
#include "clang/Lex/Lexer.h"
#include "llvm/Support/raw_ostream.h"

using namespace clang;

bool isParallel(const ProteasLoop &info, size_t i) {
  return info.stages[i].type == StageType::Parallel;
}

int countSequentialStages(const ProteasLoop &info, size_t end) {
  int count = 0;
  for (size_t i = 0; i < end; i++) {
    if (!isParallel(info, i))
      count++;
  }
  return count;
}

bool bodyEndsWithBlock(const ProteasLoop &info, SourceManager &sm) {
  if (info.loopBody->body_empty())
    return false;
  Stmt *last = info.loopBody->body_back();
  for (const StagePragma &pragma : info.stagePragmas) {
    if (sm.isBeforeInTranslationUnit(sm.getExpansionLoc(last->getEndLoc()),
                                     pragma.loc))
      return false;
  }
  return isBlock(last);
}

std::string loopName(int loopId) { return "loop_" + std::to_string(loopId); }

std::string threadsText(const ProteasLoop &info) {
  std::string numThreads = info.numThreads;
  if (numThreads.find_first_not_of("abcdefghijklmnopqrstuvwxyz"
                                   "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
                                   "0123456789_") != std::string::npos)
    numThreads = "(" + numThreads + ")";
  return numThreads;
}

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

static std::string typeAsWritten(VarDecl *var, ASTContext &context) {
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
    std::string text = typeAsWritten(var, context);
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
    std::string text = typeAsWritten(var, context);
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

std::string setupDeclsStart(int loopId, const std::string &runtime) {
  std::string prefix = loopName(loopId);
  return "#ifdef PROTEAS_CPU_AFFINITIES\n"
         "\tcpu_set_t " +
         prefix + "_cpuset;\n\tCPU_ZERO(&" + prefix +
         "_cpuset);\n\tCPU_SET(0, &" + prefix +
         "_cpuset);\n\tsched_setaffinity(0, sizeof(" + prefix + "_cpuset), &" +
         prefix +
         "_cpuset);\n"
         "#endif\n\n"
         "\tstruct " +
         runtime + "_transformation_t " + prefix + "_" + runtime +
         ";\n\tstruct " + prefix + "_shared_data_t *" + prefix + "_sd;\n";
}

std::string arrayCode(const std::string &declaration,
                      const std::vector<std::string> &values) {
  std::string code = "\t" + declaration + " = {";
  for (size_t i = 0; i < values.size(); i++) {
    if (i > 0)
      code += ", ";
    code += values[i];
  }
  return code + "};\n";
}

std::string executedFuncCode(int loopId) {
  std::string prefix = loopName(loopId);
  return arrayCode("void (*" + prefix +
                       "_executed_func[2]) (void *, struct "
                       "proteas_thread_data_t)",
                   {prefix + "_func", prefix + "_chunked_func"});
}

std::string executedFuncArrayCode(int loopId, size_t count) {
  std::string prefix = loopName(loopId);
  std::vector<std::string> pairs;
  for (size_t i = 0; i < count; i++) {
    std::string n = std::to_string(i);
    pairs.push_back("{" + prefix + "_func" + n + ", " + prefix +
                    "_chunked_func" + n + "}");
  }
  return arrayCode("void (*" + prefix + "_executed_func[" +
                       std::to_string(count) +
                       "][2]) (void *, struct proteas_thread_data_t)",
                   pairs);
}

std::string setupCodeStart() {
  return "#ifdef PROTEAS_CPU_AFFINITIES\n"
         "\tproteas_rts_initialization(1);\n"
         "#else\n"
         "\tproteas_rts_initialization(0);\n"
         "#endif\n\n";
}

std::string setupCodeEnd(const ProteasLoop &info, int loopId,
                         const std::string &runtime) {
  std::string prefix = loopName(loopId);
  std::string state = prefix + "_" + runtime;
  std::string code = "\t" + prefix + "_sd = (struct " + prefix +
                     "_shared_data_t *) " + state + ".sd;\n\n";
  for (const std::string &name : info.sharedNames)
    code += "\t" + prefix + "_sd->" + name + " = &" + name + ";\n";
  return code +
         "\n"
         "\tproteas_rts_run_threads();\n"
         "\tproteas_rts_join_threads();\n\n"
         "\t" +
         runtime + "_release_memory(&" + state + ");\n";
}
