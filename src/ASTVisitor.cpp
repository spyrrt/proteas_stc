#include "ASTVisitor.h"

#include "Checks.h"
#include "CodeGen.h"
#include "LBPPCodeGen.h"
#include "Messages.h"
#include "PSDSWPCodeGen.h"
#include "PipelightCodeGen.h"
#include "PipeliteCodeGen.h"
#include "StageAnalysis.h"
#include "StaticCodeGen.h"
#include "StmtPrinter.h"
#include "Techniques.h"
#include "URTSCodeGen.h"
#include "clang/AST/ASTContext.h"
#include "clang/AST/Decl.h"
#include "clang/AST/Stmt.h"
#include "clang/Basic/SourceLocation.h"
#include "clang/Basic/SourceManager.h"
#include "clang/Lex/Lexer.h"

#include <string>

using namespace clang;

namespace {
struct Generators {
  std::string name;
  std::string (*funcs)(const ProteasLoop &, int, ASTContext &);
  std::string (*chunkedFuncs)(const ProteasLoop &, int, ASTContext &);
  std::string (*setupDecls)(const ProteasLoop &, int);
  std::string (*setupCode)(const ProteasLoop &, int);
};

const Generators generatorsList[] = {
    {"lbpp", generateLBPPFunc, generateLBPPChunkedFunc, generateLBPPSetupDecls,
     generateLBPPSetupCode},
    {"static", generateStaticFunc, generateStaticChunkedFunc,
     generateStaticSetupDecls, generateStaticSetupCode},
    {"psdswp", generatePSDSWPFuncs, generatePSDSWPChunkedFuncs,
     generatePSDSWPSetupDecls, generatePSDSWPSetupCode},
    {"urts", generateURTSFuncs, generateURTSChunkedFuncs,
     generateURTSSetupDecls, generateURTSSetupCode},
    {"pipelight", generatePipelightFuncs, generatePipelightChunkedFuncs,
     generatePipelightSetupDecls, generatePipelightSetupCode},
    {"pipelite", generatePipeliteFunc, generatePipeliteChunkedFunc,
     generatePipeliteSetupDecls, generatePipeliteSetupCode},
};
} // namespace

static const Generators *findGenerators(const std::string &name) {
  for (const Generators &generators : generatorsList) {
    if (generators.name == name)
      return &generators;
  }
  return nullptr;
}

bool ProteasASTVisitor::VisitFunctionDecl(FunctionDecl *func) {
  currentFunction = func;
  return true;
}

bool ProteasASTVisitor::VisitWhileStmt(WhileStmt *loop) {
  std::vector<ProteasPragma> loopPragmas =
      pragmaLinesAbove(loop->getBeginLoc());
  if (loopPragmas.empty())
    return true;

  for (const FoundLoop &found : foundLoops) {
    if (sm.isBeforeInTranslationUnit(found.loop->getBeginLoc(),
                                     loop->getBeginLoc()) &&
        sm.isBeforeInTranslationUnit(loop->getEndLoc(),
                                     found.loop->getEndLoc()))
      return true;
  }

  for (size_t i = 0; i < pragmas.size(); i++) {
    if (!sm.isBeforeInTranslationUnit(pragmas[i].loc, loopPragmas[0].loc) &&
        sm.isBeforeInTranslationUnit(pragmas[i].loc, loop->getEndLoc()))
      usedPragmas.insert(i);
  }

  foundLoops.push_back({loop, currentFunction, loopPragmas});
  return true;
}

void ProteasASTVisitor::transformLoops() {
  for (const FoundLoop &found : foundLoops) {
    const std::string &technique = found.loopPragmas[0].technique;
    if (!findTechnique(technique)) {
      printWarning(sm, found.loop->getBeginLoc(),
                   "unknown technique '" + technique +
                       "', loop left unchanged");
    }
  }

  for (const Technique &technique : techniques()) {
    for (const FoundLoop &found : foundLoops) {
      if (found.loopPragmas[0].technique == technique.name) {
        transformLoop(found, technique);
        loopId++;
      }
    }
  }
}

void ProteasASTVisitor::transformLoop(const FoundLoop &found,
                                      const Technique &technique) {
  WhileStmt *loop = found.loop;
  FunctionDecl *function = found.function;

  SourceLocation firstPragma = found.loopPragmas[0].loc;
  SourceLocation lineStart = sm.translateLineCol(
      sm.getFileID(firstPragma), sm.getSpellingLineNumber(firstPragma), 1);
  CharSourceRange loopRange =
      CharSourceRange::getTokenRange(lineStart, loop->getEndLoc());
  loopCode[loop] = Lexer::getSourceText(loopRange, sm, langOpts).str() + "\n";

  ProteasLoop info =
      analyzeLoop(loop, found.loopPragmas, pragmas, technique, sm);
  if (!loopPassesChecks(loop, function, found.loopPragmas, info, technique, sm))
    return;

  ASTContext &context = function->getASTContext();
  const Generators *generators = findGenerators(technique.name);
  loopStructsAndFuncs[function] +=
      generateDataStructs(info, loopId, context) +
      generators->funcs(info, loopId, context) +
      generators->chunkedFuncs(info, loopId, context);
  loopSetupDecls[function] += generators->setupDecls(info, loopId);
  loopCode[loop] = generators->setupCode(info, loopId);
  headers.insert("#include <" + technique.name + ".h>");
}

std::string ProteasASTVisitor::printFunction(FunctionDecl *func,
                                             ASTContext &context) {
  auto *body = cast<CompoundStmt>(func->getBody());

  CharSourceRange headerRange =
      CharSourceRange::getCharRange(func->getBeginLoc(), body->getLBracLoc());
  std::string code =
      Lexer::getSourceText(headerRange, sm, langOpts).rtrim().str() + "\n{\n";
  if (loopSetupDecls.count(func))
    code += loopSetupDecls[func] + "\n";

  ProteasLoop noRenames;
  std::vector<std::string> bodyPieces;
  std::vector<Stmt *> plainStmts;
  for (Stmt *stmt : body->body()) {
    auto *loop = dyn_cast<WhileStmt>(stmt);
    if (loop && loopCode.count(loop)) {
      if (!plainStmts.empty())
        bodyPieces.push_back(
            printStmts(plainStmts, "\t", noRenames, "", context));
      plainStmts.clear();
      bodyPieces.push_back(loopCode[loop]);
    } else {
      plainStmts.push_back(stmt);
    }
  }
  if (!plainStmts.empty())
    bodyPieces.push_back(printStmts(plainStmts, "\t", noRenames, "", context));

  for (size_t i = 0; i < bodyPieces.size(); i++) {
    if (i > 0)
      code += "\n";
    code += bodyPieces[i];
  }
  return code + "}\n";
}

std::string ProteasASTVisitor::printFile(ASTContext &context) {
  std::string code;

  if (!headers.empty()) {
    code += "#ifdef PROTEAS_CPU_AFFINITIES\n"
            "#ifndef __cplusplus\n"
            "#define _GNU_SOURCE\n"
            "#include <sched.h>\n"
            "#endif\n"
            "#endif\n\n"
            "#include <time.h>\n"
            "#include <sys/time.h>\n"
            "#include <stdio.h>\n"
            "#include <stdlib.h>\n"
            "#include <unistd.h>\n";
    if (!contains(includes, "#include <proteas_rts.h>"))
      code += "#include <proteas_rts.h>\n";
    for (const std::string &header : headers) {
      if (!contains(includes, header))
        code += header + "\n";
    }
  }
  for (const std::string &include : includes)
    code += include + "\n";

  std::vector<std::string> filePieces;
  bool prevIsDecl = false;
  SourceLocation prevDeclBegin, prevDeclEnd;
  size_t nextDefine = 0;
  for (Decl *decl : context.getTranslationUnitDecl()->decls()) {
    SourceLocation declBegin = sm.getExpansionLoc(decl->getBeginLoc());
    if (decl->isImplicit() || !sm.isWrittenInMainFile(declBegin))
      continue;

    while (nextDefine < defines.size() &&
           sm.isBeforeInTranslationUnit(defines[nextDefine].loc, declBegin)) {
      filePieces.push_back(defines[nextDefine].text + "\n");
      nextDefine++;
      prevIsDecl = false;
    }

    auto *func = dyn_cast<FunctionDecl>(decl);
    if (func && func->doesThisDeclarationHaveABody()) {
      filePieces.push_back(loopStructsAndFuncs[func] +
                           printFunction(func, context));
      prevIsDecl = false;
      continue;
    }

    SourceLocation declEnd = sm.getExpansionLoc(decl->getEndLoc());
    bool overlapsPrev =
        prevIsDecl && !sm.isBeforeInTranslationUnit(prevDeclEnd, declBegin);
    if (overlapsPrev) {
      if (sm.isBeforeInTranslationUnit(prevDeclBegin, declBegin))
        declBegin = prevDeclBegin;
      if (sm.isBeforeInTranslationUnit(declEnd, prevDeclEnd))
        declEnd = prevDeclEnd;
    }
    CharSourceRange range = CharSourceRange::getTokenRange(declBegin, declEnd);
    std::string declText =
        Lexer::getSourceText(range, sm, langOpts).str() + ";\n";
    if (overlapsPrev)
      filePieces.back() = declText;
    else
      filePieces.push_back(declText);
    prevIsDecl = true;
    prevDeclBegin = declBegin;
    prevDeclEnd = declEnd;
  }
  for (; nextDefine < defines.size(); nextDefine++)
    filePieces.push_back(defines[nextDefine].text + "\n");

  for (size_t i = 0; i < filePieces.size(); i++)
    code += "\n" + filePieces[i];
  return code;
}

std::vector<ProteasPragma>
ProteasASTVisitor::pragmaLinesAbove(SourceLocation loc) {
  FileID file = sm.getFileID(loc);
  unsigned line = sm.getSpellingLineNumber(loc);

  std::vector<ProteasPragma> result;
  bool found = true;
  while (found && line > 1) {
    line--;
    found = false;
    for (const ProteasPragma &pragma : pragmas) {
      if (sm.getFileID(pragma.loc) == file &&
          sm.getSpellingLineNumber(pragma.loc) == line) {
        result.insert(result.begin(), pragma);
        found = true;
      }
    }
  }
  return result;
}

void ProteasASTVisitor::warnUnusedPragmas() {
  for (size_t i = 0; i < pragmas.size(); i++) {
    if (usedPragmas.count(i))
      continue;
    printWarning(sm, pragmas[i].loc,
                 "no while loop found after the pragma, pragma ignored");
  }
}
