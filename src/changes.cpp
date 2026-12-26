#include "eossynckit/changes.h"

#include <cstdlib>

namespace eossynckit {

std::optional<Change> parseChange(const Message& m)
{
  // /eos/out/notify/<type>[/<list>]/list/<from>/<total>; the very first value is a sequence number
  const auto s = splitPath(m.path);
  if (s.size() < 4 || s[0] != "eos" || s[1] != "out" || s[2] != "notify")
    return std::nullopt;
  Change c;
  for (int t = 0; t < EosTarget::EOS_TARGET_COUNT; t++)
    if (s[3] == EosTarget::GetNameForTargetType(static_cast<EosTarget::EnumEosTargetType>(t)))
      c.type = static_cast<EosTarget::EnumEosTargetType>(t);
  if (c.type == EosTarget::EOS_TARGET_INVALID)
    return std::nullopt;
  size_t at = 4;
  if (EosTarget::HasTargetList(c.type))
  {
    if (s.size() <= at || (c.list = std::atoi(s[at++].c_str())) < 1)
      return std::nullopt;
  }
  const bool first = !(s.size() > at + 1 && s[at] == "list" && s[at + 1] != "0");
  for (size_t i = first ? 1 : 0; i < m.args.size(); i++)
  {
    const std::string t = m.args[i].text();
    const size_t dash = t.find('-', 1);
    const auto a = Number::parse(t.substr(0, dash));
    const auto b = dash == std::string::npos ? a : Number::parse(t.substr(dash + 1));
    if (!a || !b)
    {
      c.ranges.clear();  // not understood, so take the whole list to have changed
      return c;
    }
    c.ranges.push_back({*a, *b});
  }
  return c;
}

}  // namespace eossynckit
