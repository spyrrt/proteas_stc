#include "ASTVisitor.h"
#include "PragmaProteas.h"

#include "clang/Frontend/CompilerInstance.h"
#include "clang/Tooling/CommonOptionsParser.h"
#include "clang/Tooling/Tooling.h"
#include "llvm/Support/raw_ostream.h"

#include <memory>

using namespace clang;
using namespace clang::tooling;

static llvm::cl::OptionCategory toolCategory("proteas_stc options");

namespace {

class ProteasASTConsumer : public ASTConsumer {
public:
  ProteasASTConsumer(Rewriter &rewriter,
                     const std::vector<ProteasPragma> &pragmas)
      : visitor(rewriter, pragmas) {}

  bool HandleTopLevelDecl(DeclGroupRef declGroup) override {
    for (Decl *decl : declGroup)
      visitor.TraverseDecl(decl);
    return true;
  }

private:
  ProteasASTVisitor visitor;
};

class ProteasFrontendAction : public ASTFrontendAction {
public:
  bool BeginSourceFileAction(CompilerInstance &ci) override {
    ci.getPreprocessor().AddPragmaHandler(new ProteasPragmaHandler(pragmas));
    return true;
  }

  void EndSourceFileAction() override {
    SourceManager &sm = theRewriter.getSourceMgr();
    theRewriter.getEditBuffer(sm.getMainFileID()).write(llvm::outs());
  }

  std::unique_ptr<ASTConsumer> CreateASTConsumer(CompilerInstance &ci,
                                                 StringRef /*file*/) override {
    theRewriter.setSourceMgr(ci.getSourceManager(), ci.getLangOpts());
    return std::make_unique<ProteasASTConsumer>(theRewriter, pragmas);
  }

private:
  Rewriter theRewriter;
  std::vector<ProteasPragma> pragmas;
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
