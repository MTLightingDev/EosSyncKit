// What Eos says happened on the console (/eos/out/event/...), taken apart. Not the timecode events in an event list.
#pragma once
#include "message.h"
#include "number.h"

#include <optional>
#include <string>

namespace eossynckit {

struct ConsoleEvent
{
  enum class Type
  {
    CueFired,     // list, number, label. Cue 0 is the top of the list. One part of a cue names only the cue
    CueStopped,   // list. Eos gives cue 0 as the number, not the cue that was running
    CueResumed,   // list. The same
    MacroFired,   // number. Eos sends this even for a macro that doesn't exist
    SubBump,      // number, on
    Relay,        // number, group, relayValue
    ShowLoaded,   // file
    ShowSaved,    // file
    ShowCleared,  //
    LiveOrBlind,  // live. Also sent when connecting, so it doesn't always mean a change
  };
  Type type = Type::ShowCleared;
  int list = 0;
  Number number;      // of the cue, macro, submaster or relay
  std::string label;  // may be empty
  std::string file;   // with its path. Empty if Eos didn't say
  bool on = false;    // true: the bump went down, false: it was let go
  bool live = false;  // false: Blind
  int group = 0;
  int relayValue = 0;  // 0 or 1, as Eos sent it. ETC's documents disagree on which one is on
};

// nullopt if it is another kind of message, or is damaged.
std::optional<ConsoleEvent> parseEvent(const Message& m);

}  // namespace eossynckit
