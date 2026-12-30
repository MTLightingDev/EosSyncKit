#include "eossynckit/console_check.h"

#include "console_match.h"
#include "eossynckit/session.h"

#include <chrono>
#include <memory>
#include <set>
#include <thread>

namespace eossynckit {
namespace {

using std::chrono::milliseconds;

struct Visit
{
  std::string ip;
  std::unique_ptr<Session> session;
  Clock::time_point end;
  std::optional<Clock::time_point> showBy;  // once connected: Eos tells its show without being asked, but not at once
};

}  // namespace

void checkConsoles(std::vector<FoundConsole>& consoles, int ms, unsigned short port, const std::atomic<bool>* cancel)
{
  constexpr size_t atOnce = 8;
  const auto end = Clock::now() + milliseconds(ms);
  std::vector<std::string> all;
  std::set<std::string> seen;
  for (const auto& c : consoles)
    for (const auto& ip : addressesToAsk(c))
      if (seen.insert(ip).second)
        all.push_back(ip);

  std::map<std::string, Identity> at;
  std::vector<Visit> open;
  size_t next = 0;
  while ((next < all.size() || !open.empty()) && Clock::now() < end && !(cancel && *cancel))
  {
    while (open.size() < atOnce && next < all.size())
    {
      // Share what is left, so that one that never answers doesn't keep others from being asked
      const auto turns = static_cast<Clock::rep>((all.size() - next + atOnce - 1) / atOnce);
      const auto time = std::min<Clock::duration>((end - Clock::now()) / turns, milliseconds(2500));
      SessionOptions o;
      o.host = all[next];
      o.port = port;
      o.subscribe = false;
      o.pingMs = 0;
      o.retryMs = {};
      o.waitWhenReconnecting = false;
      o.cancel = cancel;
      o.connectMs = o.replyMs = std::max(1, static_cast<int>(std::chrono::duration_cast<milliseconds>(time).count()));
      open.push_back({all[next++], std::make_unique<Session>(o), Clock::now() + time, {}});
      open.back().session->beginConnect();
    }
    for (size_t i = 0; i < open.size();)
    {
      Visit& v = open[i];
      v.session->tick(0);
      const auto now = Clock::now();
      const State state = v.session->state();
      if (state == State::Connected && !v.showBy)
        v.showBy = now + milliseconds(500);
      const bool known = state == State::Connected && (!v.session->showName().empty() || now >= *v.showBy);
      if (state == State::Connecting || (state == State::Connected && !known))
        if (now < v.end)
        {
          i++;
          continue;
        }
      if (state == State::Connected)
        at[v.ip] = {v.session->version(), v.session->showName()};
      open.erase(open.begin() + static_cast<std::ptrdiff_t>(i));
    }
    std::this_thread::sleep_for(milliseconds(2));
  }
  if (!(cancel && *cancel))
    matchConsoles(consoles, at);
}

}  // namespace eossynckit
