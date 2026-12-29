#include "eossynckit/console_event.h"

#include <climits>

namespace eossynckit {

namespace {
std::optional<Number> target(const std::string& text)
{
  const auto n = Number::parse(text);
  return n && n->thousandths >= 0 ? n : std::nullopt;
}

std::optional<int> whole(const std::string& text)
{
  const auto n = target(text);
  if (!n || n->thousandths % 1000 || n->thousandths / 1000 > INT_MAX)
    return std::nullopt;
  return static_cast<int>(n->thousandths / 1000);
}

// The first value, if it is 0 or 1. Guessing at anything else could report a light as on that is off.
std::optional<int> zeroOrOne(const Message& m)
{
  const auto v = m.args.empty() ? std::nullopt : m.args[0].integer();
  return v && (*v == 0 || *v == 1) ? std::optional<int>(static_cast<int>(*v)) : std::nullopt;
}
}  // namespace

std::optional<ConsoleEvent> parseEvent(const Message& m)
{
  using Type = ConsoleEvent::Type;
  const auto s = splitPath(m.path);
  if (s.size() < 4 || s[0] != "eos" || s[1] != "out" || s[2] != "event")
    return std::nullopt;
  const std::string& kind = s[3];
  ConsoleEvent e;

  if (kind == "cue" && s.size() == 7)  // cue/<list>/<cue>/<action>
  {
    const auto list = whole(s[4]);
    const auto cue = target(s[5]);
    if (!list || *list < 1 || !cue)
      return std::nullopt;
    if (s[6] == "fire")
      e.type = Type::CueFired;
    else if (s[6] == "stop")
      e.type = Type::CueStopped;
    else if (s[6] == "resume")
      e.type = Type::CueResumed;
    else
      return std::nullopt;
    e.list = *list;
    e.number = *cue;
    e.label = m.text(0);
    return e;
  }
  if ((kind == "macro" || kind == "sub") && s.size() == 5)
  {
    const auto number = target(s[4]);
    if (!number)
      return std::nullopt;
    e.number = *number;
    e.type = Type::MacroFired;
    if (kind == "sub")
    {
      const auto on = zeroOrOne(m);
      if (!on)
        return std::nullopt;
      e.type = Type::SubBump;
      e.on = *on == 1;
    }
    return e;
  }
  if (kind == "relay" && s.size() == 6)  // relay/<relay>/<group>
  {
    const auto number = target(s[4]);
    const auto group = whole(s[5]);
    const auto value = zeroOrOne(m);
    if (!number || !group || !value)
      return std::nullopt;
    e.type = Type::Relay;
    e.number = *number;
    e.group = *group;
    e.relayValue = *value;
    return e;
  }
  if (kind == "show" && s.size() == 5)
  {
    if (s[4] == "loaded")
      e.type = Type::ShowLoaded;
    else if (s[4] == "saved")
      e.type = Type::ShowSaved;
    else if (s[4] == "cleared")
      return e.type = Type::ShowCleared, e;
    else
      return std::nullopt;
    e.file = m.text(0);  // still reported without it: missing that another show is open would be worse
    return e;
  }
  if (kind == "state" && s.size() == 4)
  {
    const auto live = zeroOrOne(m);
    if (!live)
      return std::nullopt;
    e.type = Type::LiveOrBlind;
    e.live = *live == 1;
    return e;
  }
  return std::nullopt;
}

}  // namespace eossynckit
