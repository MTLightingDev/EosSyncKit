// Says what to read again after a change on the console, including what Eos doesn't mention. Seen on Eos 3.3.11:
//  - An event's time, deletion or new cue: nothing about the cue whose timecode (field 25) this changes.
//  - Events put into a new list: only the event list is named, not the events.
//  - A cue moved or deleted: nothing about the cues after it, whose times and marks can change.
//  - A cue with parts: named once, and asking for it by number gives several replies.
// So this names whole lists, and every cue list that takes its timecode from a changed event list.
#pragma once
#include "session.h"

#include <EosSyncLib.h>

#include <map>
#include <optional>
#include <set>

namespace eossynckit {

struct Stale
{
  bool everything = false;                              // another show, or a new connection
  std::set<EosTarget::EnumEosTargetType> types;         // read these again: cue list rows, event list rows, macros...
  std::set<int> cueLists, eventLists;                   // read all cues or events of these again. Some may be gone
  bool any() const { return everything || !types.empty() || !cueLists.empty() || !eventLists.empty(); }
};

class ChangeTracker
{
public:
  // Make it before the first read: it learns which cue list uses which event list from the cue list rows that pass by.
  explicit ChangeTracker(Session& session);  // must not outlive the session
  ~ChangeTracker();
  ChangeTracker(const ChangeTracker&) = delete;
  ChangeTracker& operator=(const ChangeTracker&) = delete;

  // What to read again, once the console has been quiet for `quietMs`; nullopt if nothing, or not yet. Forgets it, so if
  // reading fails, give it back with add(). Changes during a read are kept for the next time.
  std::optional<Stale> take(int quietMs = 1000);
  void add(const Stale& s);
  bool pending() const;

private:
  void see(const Message& m);
  Session& m_S;
  int m_Handler = 0, m_Connection = 0;
  std::map<int, int> m_EventListOf;  // cue list -> event list
  Stale m_Stale;
  Clock::time_point m_Last{};
};

}  // namespace eossynckit
