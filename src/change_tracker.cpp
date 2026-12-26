#include "eossynckit/change_tracker.h"

#include "eossynckit/changes.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace eossynckit {

ChangeTracker::ChangeTracker(Session& s) : m_S(s), m_Connection(s.connections())
{
  m_Handler = s.addHandler([this](const Message& m) { see(m); });
}

ChangeTracker::~ChangeTracker() { m_S.removeHandler(m_Handler); }

void ChangeTracker::see(const Message& m)
{
  static const std::string row = "/eos/out/get/cuelist/";
  if (m.path.compare(0, row.size(), row) == 0)
  {
    // <list>/list/0/13. Field 11 is its event list, or -1
    const auto s = splitPath(m.path.substr(row.size()));
    if (s.size() == 4 && s[1] == "list" && m.args.size() > 11)
      m_EventListOf[std::atoi(s[0].c_str())] = static_cast<int>(m.args[11].integer().value_or(-1));
    return;
  }
  if (m.path == "/eos/out/event/show/loaded" || m.path == "/eos/out/event/show/cleared")
  {
    m_EventListOf.clear();
    m_Stale.everything = true;
    m_Last = Clock::now();
    return;
  }
  const auto c = parseChange(m);
  if (!c)
    return;
  m_Last = Clock::now();
  std::set<int> events;
  switch (c->type)
  {
    case EosTarget::EOS_TARGET_CUE: m_Stale.cueLists.insert(c->list); break;
    case EosTarget::EOS_TARGET_EVENT: events.insert(c->list); break;
    case EosTarget::EOS_TARGET_EVENTLIST:
      m_Stale.types.insert(c->type);
      for (const auto& r : c->ranges)
        for (int64_t n = r.first.thousandths / 1000; n <= std::min<int64_t>(r.last.thousandths / 1000, 99999); n++)
          events.insert(static_cast<int>(n));
      break;
    default: m_Stale.types.insert(c->type);
  }
  m_Stale.eventLists.insert(events.begin(), events.end());
  for (const auto& [cueList, eventList] : m_EventListOf)
    if (events.count(eventList))
      m_Stale.cueLists.insert(cueList);
}

bool ChangeTracker::pending() const { return m_Stale.any() || m_S.connections() != m_Connection; }

std::optional<Stale> ChangeTracker::take(int quietMs)
{
  if (m_S.connections() != m_Connection)
  {
    // Whatever happened while it was away wasn't reported.
    if (m_Connection)
      m_Stale.everything = true;
    m_Connection = m_S.connections();
  }
  if (!m_Stale.any() || Clock::now() - m_Last < std::chrono::milliseconds(quietMs))
    return std::nullopt;
  return std::exchange(m_Stale, Stale{});
}

void ChangeTracker::add(const Stale& s)
{
  m_Stale.everything = m_Stale.everything || s.everything;
  m_Stale.types.insert(s.types.begin(), s.types.end());
  m_Stale.cueLists.insert(s.cueLists.begin(), s.cueLists.end());
  m_Stale.eventLists.insert(s.eventLists.begin(), s.eventLists.end());
  m_Last = Clock::now();
}

}  // namespace eossynckit
