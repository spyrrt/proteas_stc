#include "Techniques.h"

const std::vector<Technique> &techniques() {
  static const std::vector<Technique> list = {
      {"pipelite", "dependent", "independent", "throttling", true, false,
       false},
      {"static", "dependent", "independent", "", true, false, false},
      {"pipelight", "sequential", "parallel", "", false, false, true},
      {"lbpp", "sequential", "parallel", "", false, false, false},
      {"psdswp", "sequential", "parallel", "queue_size", false, true, true},
      {"urts", "sequential", "parallel", "buffer_size", false, true, true},
  };
  return list;
}

const Technique *findTechnique(const std::string &name) {
  for (const Technique &technique : techniques()) {
    if (technique.name == name)
      return &technique;
  }
  return nullptr;
}

static bool isStageClause(const std::string &technique,
                          const std::string &name) {
  const Technique *found = findTechnique(technique);
  return found && (name == found->sequential || name == found->parallel);
}

bool knownClause(const std::string &technique, const std::string &name) {
  const Technique *found = findTechnique(technique);
  if (!found)
    return true;
  return name == "num_threads" || name == "chunk_size" || name == "shared" ||
         name == "private" || name == found->extraClause ||
         isStageClause(technique, name);
}
