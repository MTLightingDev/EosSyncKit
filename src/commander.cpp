#include "eossynckit/commander.h"

#include <stdexcept>

namespace eossynckit {

using std::chrono::milliseconds;

Commander::Commander(Session& s, int user) : m_S(s), m_User(user)
{
  if (user < 2)
    throw std::invalid_argument("Commander needs an OSC user of its own, 2 or higher");
}

bool Commander::clear() { return m_S.sendUnchecked({Message("/eos/user/" + std::to_string(m_User) + "/newcmd", {""})}); }

CommandResult Commander::run(const std::string& command, const std::vector<std::string>& args, int timeoutMs)
{
  CommandResult r;
  r.sent = spaceSlashes(command);
  const std::string user = std::to_string(m_User), echo = "/eos/out/user/" + user + "/cmd";
  bool echoed = false, error = false;
  Clock::time_point last;
  const int id = m_S.addHandler([&](const Message& m) {
    if (m.path != echo)
      return;
    echoed = true;
    error = error || (m.args.size() > 1 && m.args[1].truthy());
    r.shown = m.text(0);
    last = Clock::now();
  });
  Message m("/eos/user/" + user + "/newcmd", {r.sent});
  for (const auto& a : args)
    m.args.emplace_back(a);
  if (m_S.waitTurn() && m_S.sendUnchecked({m}))
  {
    r.end = CommandResult::End::NoAnswer;
    const auto end = Clock::now() + milliseconds(timeoutMs);
    // The line can be shown several times while the command runs, so wait until it is quiet.
    while (m_S.connected() && !m_S.cancelled() && (echoed ? Clock::now() - last < milliseconds(200) : Clock::now() < end))
      m_S.pump(10);
    if (echoed)
      r.end = error ? CommandResult::End::Rejected : CommandResult::End::Accepted;
  }
  m_S.removeHandler(id);
  if (r.end == CommandResult::End::Rejected)
    clear();  // commands typed after an error can have odd effects
  return r;
}

std::string spaceSlashes(const std::string& s)
{
  std::string out;
  for (size_t i = 0; i < s.size(); i++)
    if (s[i] != '/')
      out += s[i];
    else
    {
      if (!out.empty() && out.back() != ' ')
        out += ' ';
      out += '/';
      if (i + 1 < s.size() && s[i + 1] != ' ')
        out += ' ';
    }
  return out;
}

}  // namespace eossynckit
