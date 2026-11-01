#include "ASTVisitor.h"
#include "PragmaProteas.h"

#include "clang/AST/ASTContext.h"
#include "clang/Basic/LangOptions.h"
#include "clang/Basic/SourceManager.h"
#include "clang/Frontend/CompilerInstance.h"
#include "clang/Lex/Lexer.h"
#include "clang/Lex/MacroInfo.h"
#include "clang/Lex/PPCallbacks.h"
#include "clang/Tooling/CommonOptionsParser.h"
#include "clang/Tooling/Tooling.h"
#include "llvm/Support/raw_ostream.h"

#include <memory>
#include <string>
#include <vector>

using namespace clang;
using namespace clang::tooling;

static llvm::cl::OptionCategory toolCategory("proteas_stc options");

namespace {

class DirectiveCollector : public PPCallbacks {
public:
  DirectiveCollector(std::vector<std::string> &includes,
                     std::vector<DefineLine> &defines, SourceManager &sm,
                     const LangOptions &langOpts)
      : includes(includes), defines(defines), sm(sm), langOpts(langOpts) {}

  void InclusionDirective(SourceLocation hashLoc, const Token & /*includeTok*/,
                          StringRef fileName, bool isAngled,
                          CharSourceRange /*filenameRange*/,
                          OptionalFileEntryRef /*file*/,
                          StringRef /*searchPath*/, StringRef /*relativePath*/,
                          const Module * /*imported*/,
                          SrcMgr::CharacteristicKind /*fileType*/) override {
    if (!sm.isWrittenInMainFile(hashLoc))
      return;
    if (isAngled)
      includes.push_back("#include <" + fileName.str() + ">");
    else
      includes.push_back("#include \"" + fileName.str() + "\"");
  }
  void MacroDefined(const Token &macroNameTok,
                    const MacroDirective *md) override {
    SourceLocation nameLoc = macroNameTok.getLocation();
    if (!sm.isWrittenInMainFile(nameLoc))
      return;
    SourceLocation lineStart = sm.translateLineCol(
        sm.getFileID(nameLoc), sm.getSpellingLineNumber(nameLoc), 1);
    CharSourceRange range = CharSourceRange::getTokenRange(
        lineStart, md->getMacroInfo()->getDefinitionEndLoc());
    defines.push_back(
        {lineStart, Lexer::getSourceText(range, sm, langOpts).str()});
  }

  void If(SourceLocation loc, SourceRange /*conditionRange*/,
          ConditionValueKind /*conditionValue*/) override {
    warnNotCopied(loc);
  }
  void Ifdef(SourceLocation loc, const Token & /*macroNameTok*/,
             const MacroDefinition & /*md*/) override {
    warnNotCopied(loc);
  }
  void Ifndef(SourceLocation loc, const Token & /*macroNameTok*/,
              const MacroDefinition & /*md*/) override {
    warnNotCopied(loc);
  }

private:
  void warnNotCopied(SourceLocation loc) {
    if (!sm.isWrittenInMainFile(loc))
      return;
    llvm::errs() << sm.getFilename(loc) << ":" << sm.getSpellingLineNumber(loc)
                 << ": warning: #if, #ifdef and #ifndef are not copied to the "
                    "output, only the code that is compiled is kept\n";
  }

  std::vector<std::string> &includes;
  std::vector<DefineLine> &defines;
  SourceManager &sm;
  const LangOptions &langOpts;
};

class ProteasASTConsumer : public ASTConsumer {
public:
  ProteasASTConsumer(Rewriter &rewriter,
                     const std::vector<ProteasPragma> &pragmas,
                     const std::vector<std::string> &includes,
                     const std::vector<DefineLine> &defines)
      : visitor(rewriter, pragmas, includes, defines) {}

  bool HandleTopLevelDecl(DeclGroupRef declGroup) override {
    for (Decl *decl : declGroup)
      visitor.TraverseDecl(decl);
    return true;
  }

  void HandleTranslationUnit(ASTContext &context) override {
    visitor.transformLoops();
    visitor.warnUnusedPragmas();
    llvm::outs() << visitor.printFile(context);
  }

private:
  ProteasASTVisitor visitor;
};

class ProteasFrontendAction : public ASTFrontendAction {
public:
  bool BeginSourceFileAction(CompilerInstance &ci) override {
    ci.getPreprocessor().AddPragmaHandler(new ProteasPragmaHandler(pragmas));
    ci.getPreprocessor().addPPCallbacks(std::make_unique<DirectiveCollector>(
        includes, defines, ci.getSourceManager(), ci.getLangOpts()));
    return true;
  }

  std::unique_ptr<ASTConsumer> CreateASTConsumer(CompilerInstance &ci,
                                                 StringRef /*file*/) override {
    theRewriter.setSourceMgr(ci.getSourceManager(), ci.getLangOpts());
    return std::make_unique<ProteasASTConsumer>(theRewriter, pragmas, includes,
                                                defines);
  }

private:
  Rewriter theRewriter;
  std::vector<ProteasPragma> pragmas;
  std::vector<std::string> includes;
  std::vector<DefineLine> defines;
};

} // namespace

int main(int argc, const char **argv) {
  llvm::Expected<CommonOptionsParser> expectedParser =
      CommonOptionsParser::create(argc, argv, toolCategory);
  if (!expectedParser) {
    llvm::errs() << "Error parsing command-line options: "
                 << expectedParser.takeError() << "\n";
    return 1;
  }

  CommonOptionsParser &optionsParser = expectedParser.get();
  ClangTool tool(optionsParser.getCompilations(),
                 optionsParser.getSourcePathList());
  return tool.run(newFrontendActionFactory<ProteasFrontendAction>().get());
}
