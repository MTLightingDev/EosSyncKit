// Reads whole lists quickly by asking for many targets at once, straight from the console.
#pragma once
#include "number.h"
#include "session.h"

#include <EosSyncLib.h>

#include <functional>
#include <map>
#include <string>
#include <vector>

namespace eossynckit {

struct Row
{
  int index = 0;  // its position in the list
  Number number;
  int part = 0;
  std::vector<Value> fields;                          // as Eos sent them: 0 is the index, 1 the UID, 2 usually the label
  std::map<std::string, std::vector<Value>> groups;   // "links", "actions", "fx", "text"...; 0 is the index, 1 the UID
  std::string uid() const { return fields.size() > 1 ? fields[1].text() : ""; }
  std::string text(size_t i) const { return i < fields.size() ? fields[i].text() : ""; }
};

struct ReadResult
{
  enum class End
  {
    Complete,
    NoAnswer,  // Eos never said how many there are. Eos before 3.3.10 does this for events: see features.h
    Partial,   // some replies never came: see `missing`
    Lost,      // the connection broke, or the read was cancelled
    OtherShow  // another show was loaded, or this one cleared, meanwhile. There are no rows: read everything again
  };
  End end = End::NoAnswer;
  bool changed = false;  // Eos reported a change to this list, or loaded a show, meanwhile: read it again
  std::vector<Row> rows;       // in Eos's order
  std::vector<int> missing;    // positions
  bool ok() const { return end == End::Complete && !changed; }
};

class Reader
{
public:
  explicit Reader(Session& s) : m_S(s) {}
  using Type = EosTarget::EnumEosTargetType;
  using Progress = std::function<void(int done, int total)>;

  // A read that gets no answer at all is tried twice.
  // `list` is needed for cues and events only.
  std::optional<int> count(Type type, int list = 0);
  ReadResult read(Type type, int list = 0, const Progress& progress = {});

  // The same for many cue or event lists at once. A show can have hundreds, and asking about them one after another is
  // slow. counts() leaves out lists Eos didn't answer for; readLists() has a result for each.
  std::map<int, int> counts(Type type, const std::vector<int>& lists);
  std::map<int, ReadResult> readLists(Type type, const std::vector<int>& lists, const Progress& progress = {});

private:
  struct Batch;
  void ask(Batch& b, int rounds, const Progress& progress = {});
  void leaveOldShow(Clock::time_point since);
  Session& m_S;
};

}  // namespace eossynckit
