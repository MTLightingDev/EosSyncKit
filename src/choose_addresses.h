// Chooses the address to use for each console that a search found, a few consoles at a time. Anything on the network can
// claim to be hundreds of consoles, which must use up neither the threads and sockets nor the user's time.
#pragma once
#include "eossynckit/discovery.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <future>
#include <string>
#include <system_error>
#include <vector>

namespace eossynckit {

constexpr size_t kProbes = 8;  // consoles at a time. Each can use 8 sockets, and a Mac app may have only 256 files open

// Sets each console's `ip` to what `choose` returns, in about `ms` for all of them. `choose` gets the time it has for each
// address list it tries, at most a second. It can try two: see addressFor. With many consoles each gets less time, but
// all get a turn, so false ones can't keep a real one from being tried.
inline void chooseAddresses(std::vector<FoundConsole>& consoles, int ms, const std::function<std::string(const FoundConsole&, int)>& choose)
{
  using Clock = std::chrono::steady_clock;
  const auto end = Clock::now() + std::chrono::milliseconds(ms);
  std::atomic<size_t> next{0};
  const auto work = [&] {
    for (size_t i = next++; i < consoles.size(); i = next++)
    {
      const long long left = std::chrono::duration_cast<std::chrono::milliseconds>(end - Clock::now()).count();
      const auto turns = static_cast<long long>((consoles.size() - i + kProbes - 1) / kProbes);
      consoles[i].ip = choose(consoles[i], static_cast<int>(std::clamp<long long>(left / turns / 2, 0, 1000)));
    }
  };
  std::vector<std::future<void>> others;
  try
  {
    while (others.size() + 1 < std::min(kProbes, consoles.size()))
      others.push_back(std::async(std::launch::async, work));
  }
  catch (const std::system_error&)
  {
    // no more threads: those that started, and this one, do it all
  }
  work();
  for (auto& o : others)
    o.get();
}

}  // namespace eossynckit
