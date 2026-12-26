#include "eossynckit/reader.h"

#include "eossynckit/changes.h"

#include <algorithm>
#include <cstdlib>

namespace eossynckit {
namespace {

using std::chrono::milliseconds;

std::string where(EosTarget::EnumEosTargetType type, int list)
{
  std::string s = EosTarget::GetNameForTargetType(type);
  if (EosTarget::HasTargetList(type))
    s += "/" + std::to_string(list);
  return s;
}

bool isOtherShow(const Message& m) { return m.path == "/eos/out/event/show/loaded" || m.path == "/eos/out/event/show/cleared"; }

}  // namespace

std::optional<int> Reader::count(Type type, int list)
{
  const auto n = counts(type, {list});
  return n.empty() ? std::nullopt : std::optional<int>(n.begin()->second);
}

// Requests that go out together. A handler marks the ones that were answered.
struct Reader::Batch
{
  std::vector<std::string> requests;
  std::vector<bool> have;
  int got = 0;
  Clock::time_point last = Clock::now();
  std::optional<Clock::time_point> otherShow;  // when another show was loaded: the rest would be about that one
  void add(std::string request) { requests.push_back(std::move(request)), have.push_back(false); }
  void answered(size_t i)
  {
    last = Clock::now();
    if (!have[i])
      have[i] = true, ++got;
  }
};

// Now and then a reply never comes, so each round asks again for what is missing.
void Reader::ask(Batch& b, int rounds, const Progress& progress)
{
  const SessionOptions& opt = m_S.options();
  const int count = static_cast<int>(b.requests.size());
  const int id = m_S.addHandler([&](const Message& m) {
    if (isOtherShow(m))
      b.otherShow = Clock::now();
  });
  auto going = [&] { return b.got < count && !b.otherShow && m_S.connected() && !m_S.cancelled(); };
  int shown = -1;
  for (int round = 0; round < rounds && going(); round++)
  {
    std::vector<size_t> missing;
    for (size_t i = 0; i < b.requests.size(); i++)
      if (!b.have[i])
        missing.push_back(i);
    const int before = b.got;
    size_t sent = 0;
    int givenUp = 0;  // for now: the next round asks again
    b.last = Clock::now();
    while (going())
    {
      std::vector<Message> batch;
      const int window = m_S.queued() ? 0 : m_S.suggestedWindow();
      while (sent < missing.size() && static_cast<int>(sent) - (b.got - before) - givenUp < window)
        batch.emplace_back(b.requests[missing[sent++]]);
      if (!batch.empty() && !m_S.send(batch))
        break;
      m_S.pump(10);
      if (progress && b.got != shown)
        progress(shown = b.got, count);
      if (m_S.queued())
        b.last = Clock::now();
      // A slow console hasn't lost anything, and asking again would only add to its work. So a reply is lost only if Eos
      // has answered a later ping.
      if (Clock::now() - b.last > milliseconds(opt.replyMs) && m_S.caughtUpSince(b.last))
      {
        if (!b.got)
        {
          // Most likely Eos doesn't know this request, so the rest would only wait as long again. Try once more, in case
          // the reply was lost.
          if (round > 0)
            rounds = 0;
          break;
        }
        if (sent == missing.size())
          break;
        givenUp = static_cast<int>(sent) - (b.got - before);  // don't let a lost reply hold up the rest
        b.last = Clock::now();
      }
    }
  }
  m_S.removeHandler(id);
}

// Replies about the old show can still be on their way. Eos answers in order, so once it answers a ping sent after the
// last request, they have all come, and can't be taken for the next read's.
void Reader::leaveOldShow(Clock::time_point since)
{
  while (m_S.connected() && !m_S.cancelled() && (m_S.queued() || !m_S.caughtUpSince(since)))
    m_S.pump(5);
}

std::map<int, int> Reader::counts(Type type, const std::vector<int>& lists)
{
  Batch b;
  std::map<std::string, std::pair<size_t, int>> wanted;  // reply -> request, list
  for (const int n : lists)
    if (wanted.try_emplace("/eos/out/get/" + where(type, n) + "/count", b.requests.size(), n).second)
      b.add("/eos/get/" + where(type, n) + "/count");
  std::map<int, int> out;
  const int id = m_S.addHandler([&](const Message& m) {
    const auto w = wanted.find(m.path);
    const auto n = w == wanted.end() || m.args.empty() ? std::nullopt : m.args[0].integer();
    if (!n || *n < 0 || *n > 1000000)
      return;
    out[w->second.second] = static_cast<int>(*n);
    b.answered(w->second.first);
  });
  ask(b, 2);
  if (b.otherShow)
  {
    leaveOldShow(*b.otherShow);
    out.clear();
  }
  m_S.removeHandler(id);
  return out;
}

ReadResult Reader::read(Type type, int list, const Progress& progress)
{
  return std::move(readLists(type, {list}, progress).begin()->second);
}

std::map<int, ReadResult> Reader::readLists(Type type, const std::vector<int>& lists, const Progress& progress)
{
  using Place = std::pair<Number, int>;
  struct List
  {
    bool counted = false;
    size_t first = 0;  // its first request
    std::vector<std::optional<Row>> rows;
    std::map<Place, std::map<std::string, std::vector<Value>>> groups;
  };
  const bool hasLists = EosTarget::HasTargetList(type);
  std::map<int, ReadResult> out;
  std::map<int, List> all;
  for (const int n : lists)
    out[hasLists ? n : 0], all[hasLists ? n : 0];
  if (all.empty())
    return out;
  Batch b;
  const std::string prefix = "/eos/out/get/" + std::string(EosTarget::GetNameForTargetType(type)) + "/";

  const int id = m_S.addHandler([&](const Message& m) {
    if (const auto c = parseChange(m); c && c->type == type)
      if (const auto r = out.find(hasLists ? c->list : 0); r != out.end())
        r->second.changed = true;
    if (isOtherShow(m))
    {
      b.otherShow = Clock::now();
      for (auto& [n, r] : out)
        r.changed = true;
    }
    if (m.path.compare(0, prefix.size(), prefix) != 0 || m.args.empty())
      return;
    // [<list>/]<number>[/<part>][/<group>...]/list/0/<total>
    auto s = splitPath(m.path.substr(prefix.size()));
    size_t next = hasLists ? 1 : 0;
    if (s.size() < next + 4 || s[s.size() - 3] != "list")
      return;
    s.resize(s.size() - 3);
    const auto l = all.find(hasLists ? std::atoi(s[0].c_str()) : 0);
    const auto number = Number::parse(s[next++]);
    if (l == all.end() || !number)
      return;
    b.last = Clock::now();
    int part = 0;
    if (next < s.size() && s[next].find_first_not_of("0123456789") == std::string::npos)
      part = std::atoi(s[next++].c_str());
    std::string group;
    for (; next < s.size(); next++)
      group += (group.empty() ? "" : "/") + s[next];
    if (!group.empty())
    {
      l->second.groups[{*number, part}][group] = m.args;
      return;
    }
    const auto index = m.args[0].integer();
    if (!index || *index < 0 || *index >= static_cast<int64_t>(l->second.rows.size()))
      return;  // asked for by number elsewhere
    l->second.rows[static_cast<size_t>(*index)] = Row{static_cast<int>(*index), *number, part, m.args, {}};
    b.answered(l->second.first + static_cast<size_t>(*index));
  });

  std::vector<int> names;
  for (const auto& [n, unused] : all)
    names.push_back(n);
  for (const auto& [n, count] : counts(type, names))
  {
    List& l = all[n];
    l.counted = true;
    l.first = b.requests.size();
    l.rows.resize(static_cast<size_t>(count));
    for (int i = 0; i < count; i++)
      b.add("/eos/get/" + where(type, n) + "/index/" + std::to_string(i));
  }
  if (!b.otherShow)
    ask(b, 4, progress);

  // Links, actions and so on come right after their row. EosSyncLib knows which kinds each type has.
  EosTarget::PROP_GROUPS expected;
  EosTarget::InitializePropGroupsForTargetType(type, expected);
  expected.erase("");
  auto complete = [&] {
    for (const auto& [n, l] : all)
      for (const auto& r : l.rows)
        if (r)
        {
          const auto g = l.groups.find({r->number, r->part});
          for (const auto& [name, unused] : expected)
            if (g == l.groups.end() || !g->second.count(name))
              return false;
        }
    return true;
  };
  b.last = Clock::now();
  while (b.got && !b.otherShow && m_S.connected() && !m_S.cancelled() && !complete() && (Clock::now() - b.last < milliseconds(200) || !m_S.caughtUpSince(b.last)))
    m_S.pump(10);
  if (b.otherShow)
    leaveOldShow(*b.otherShow);
  m_S.removeHandler(id);

  const bool lost = !m_S.connected() || m_S.cancelled();
  for (auto& [n, l] : all)
  {
    ReadResult& r = out[n];
    if (b.otherShow)
    {
      r.end = lost ? ReadResult::End::Lost : ReadResult::End::OtherShow;
      continue;
    }
    for (size_t i = 0; i < l.rows.size(); i++)
      if (l.rows[i])
      {
        if (auto g = l.groups.find({l.rows[i]->number, l.rows[i]->part}); g != l.groups.end())
          l.rows[i]->groups = std::move(g->second);
        r.rows.push_back(std::move(*l.rows[i]));
      }
      else
        r.missing.push_back(static_cast<int>(i));
    using End = ReadResult::End;
    r.end = lost ? End::Lost : !l.counted ? End::NoAnswer : r.missing.empty() ? End::Complete : End::Partial;
  }
  return out;
}

}  // namespace eossynckit
