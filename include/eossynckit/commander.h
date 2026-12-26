// Types commands on the console. THIS CAN CHANGE A SHOW AND WHAT IS ON STAGE.
//
// It is a separate library (EosSyncKit::commands), so an app that only reads can't do this by accident. Before using it,
// check that the right show is open, and save. After each command, read back what should have changed: Eos can drop a
// word it doesn't know and run the rest without an error.
#pragma once
#include "session.h"

#include <string>
#include <vector>

namespace eossynckit {

struct CommandResult
{
  enum class End
  {
    Accepted,  // Eos showed no error. That doesn't prove that it did what you meant
    Rejected,  // a syntax error, or Eos wants a confirmation. The command line was emptied
    NoAnswer,  // it may or may not have run: read the show before doing anything else, and never just send it again
    NotSent
  };
  End end = End::NotSent;
  std::string sent;
  std::string shown;  // what the command line showed last
};

class Commander
{
public:
  // `user` is an OSC user number that nobody else uses. User 1 is usually the operator, and user 0 gets no answers, so
  // numbers below 2 throw std::invalid_argument.
  explicit Commander(Session& s, int user = 90);

  // Runs a command, such as run("Cue 1/5 Label %1 Enter", {title}). Always pass free text in `args`: quotes and slashes
  // in it then can't change the command. Spaces are put around each "/", which Eos needs.
  CommandResult run(const std::string& command, const std::vector<std::string>& args = {}, int timeoutMs = 3000);
  bool clear();  // empties this user's command line

private:
  Session& m_S;
  int m_User;
};

std::string spaceSlashes(const std::string& command);

}  // namespace eossynckit
