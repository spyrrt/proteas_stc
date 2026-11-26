#ifndef PROTEAS_STC_TECHNIQUES_H
#define PROTEAS_STC_TECHNIQUES_H

#include <string>
#include <vector>

struct Technique {
  std::string name;
  std::string sequential;
  std::string parallel;
  std::string extraClause;
  bool dynamicStages;
  bool localThreads;
  bool stageThreads;
};

const std::vector<Technique> &techniques();

const Technique *findTechnique(const std::string &name);

bool knownClause(const std::string &technique, const std::string &name);

#endif
