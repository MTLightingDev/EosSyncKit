// Compares what consoles advertised with what Eos says at their addresses.
#pragma once
#include "eossynckit/discovery.h"

#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace eossynckit {

struct Identity
{
  std::string version, show;  // empty: not known
};

// SLP and OSC write some names differently: "[26-12-16]" and "(26-12-16)".
inline bool isSameShow(const std::string& a, const std::string& b)
{
  const auto plain = [](std::string s) {
    s = cleanText(s);
    std::replace(s.begin(), s.end(), '[', '(');
    std::replace(s.begin(), s.end(), ']', ')');
    return s;
  };
  return plain(a) == plain(b);
}

// The addresses to ask about a console, the one in use first.
inline std::vector<std::string> addressesToAsk(const FoundConsole& c)
{
  if (c.check == AddressCheck::NotTried || c.check == AddressCheck::NoAnswer)
    return {};
  std::vector<std::string> out = {c.ip};
  for (const auto& ip : c.reachable)
    if (ip != c.ip)
      out.push_back(ip);
  return out;
}

inline void matchConsoles(std::vector<FoundConsole>& consoles, const std::map<std::string, Identity>& at)
{
  const auto compare = [&](const FoundConsole& c, const std::string& ip) {
    const auto i = at.find(ip);
    if (i == at.end() || i->second.version.empty() || c.version.empty())
      return AddressCheck::Answers;  // nothing more is known
    if (cleanText(i->second.version) != c.version)
      return AddressCheck::Differs;
    if (i->second.show.empty() || c.show.empty())
      return AddressCheck::Answers;
    return isSameShow(i->second.show, c.show) ? AddressCheck::Matches : AddressCheck::OtherShow;
  };
  const auto rank = [](AddressCheck k) { return k == AddressCheck::Matches ? 0 : k == AddressCheck::OtherShow ? 1 : k == AddressCheck::Answers ? 2 : 3; };
  std::map<std::string, std::pair<int, int>> uses;  // address -> consoles that may be there, and those that match
  for (auto& c : consoles)
  {
    const auto ips = addressesToAsk(c);
    if (ips.empty())
      continue;
    AddressCheck best = compare(c, ips.front());
    std::string ip = ips.front();
    for (const auto& x : ips)
      if (const AddressCheck k = compare(c, x); rank(k) < rank(best))
        best = k, ip = x;
    c.ip = ip;
    // One that came from a sender stays a guess: consoles in one session can have the same version and show
    if (c.check != AddressCheck::Sender || best == AddressCheck::Differs)
      c.check = best;
    if (c.check != AddressCheck::Differs)
      uses[c.ip].first++, uses[c.ip].second += c.check == AddressCheck::Matches;
  }
  for (auto& c : consoles)
    if (const auto u = uses.find(c.ip); u != uses.end())
      if ((c.check == AddressCheck::Matches && u->second.second > 1) || (c.check == AddressCheck::Answers && u->second.first > 1))
        c.check = AddressCheck::Shared;
}

}  // namespace eossynckit
