// Types commands on the console, sets labels and saves. THIS CAN CHANGE A SHOW AND WHAT IS ON STAGE.
//
// It is a separate library (EosSyncKit::commands), so an app that only reads can't do this by accident. Before using it,
// check that the right show is open, and save. After each command, read back what should have changed: Eos can drop a
// word it doesn't know and run the rest without an error.
#pragma once
#include "number.h"
#include "session.h"

#include <functional>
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

struct SaveResult
{
  enum class End
  {
    Saved,
    Unconfirmed,  // it may or may not have saved: see `error`
    NotSent       // nothing was done: see `error`
  };
  End end = End::NotSent;
  std::string path;   // the new file. "" if this console doesn't say
  std::string error;  // in words
};

// What a Commander does, for an app that keeps a journal.
struct Write
{
  enum class Stage
  {
    Sending,  // about to be sent. Once this is on disk, an interrupted run can be put back
    Accepted,
    Rejected,
    NoAnswer,  // it may or may not have happened
    Sent       // a label: Eos doesn't answer these
  };
  Stage stage = Stage::Sending;
  std::string text;               // the command as sent, an /eos/set address, or "Save", "Undo", "Blind" or "Live"
  std::vector<std::string> args;  // its free text
  std::string shown;              // what Eos answered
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
  // How long the command line must stay unchanged before a command counts as done. Normally 200.
  void setSettleMs(int ms) { m_SettleMs = ms; }

  // Sets a label without the command line. Eos doesn't answer, so true only means that it was sent: read it back. Labels
  // hold 255 characters. The console's Undo doesn't count this as a step.
  bool setCueLabel(int list, Number cue, const std::string& label);
  bool setCueListLabel(int list, const std::string& label);

  // Saves the show the way Shift + Update does: Eos writes a new file with the date and time in its name and leaves the
  // old one alone. Waits until Eos confirms it, which can take 15 seconds. Refuses if the show was never saved, because a
  // file name window would open in front of the operator. The save dialog shows for the operator too.
  SaveResult save(int timeoutMs = 15000);

  // Presses Undo and Enter once. Eos doesn't record very large commands, and then forgets the ones before them as well, so
  // this is not a general way back.
  CommandResult undo(int timeoutMs = 3000);
  // Switches this user to Blind or Live and checks it. Accepted: it is in that mode now.
  CommandResult setBlind(bool blind, int timeoutMs = 1500);

  // Called before anything above is sent, and again with the result. It must not use the Session or this Commander. If it
  // throws at Stage::Sending, nothing is sent. clear() is not reported.
  void onWrite(std::function<void(const Write&)> f) { m_OnWrite = std::move(f); }

private:
  struct Line;
  void tell(Write::Stage stage, const std::string& text, const std::vector<std::string>& args = {}, const std::string& shown = "");
  bool key(const std::string& name, bool down);
  bool set(const std::string& path, const std::string& text);
  bool waitFor(const std::function<bool()>& done, int timeoutMs);
  CommandResult finish(CommandResult r);

  Session& m_S;
  int m_User, m_SettleMs = 200;
  std::function<void(const Write&)> m_OnWrite;
};

std::string spaceSlashes(const std::string& command);
// "", or why `after` can't be the file that this save wrote. `event`: the name in Eos's saved message, without the date.
std::string savedFileProblem(const std::string& before, const std::string& event, const std::string& after);

}  // namespace eossynckit
