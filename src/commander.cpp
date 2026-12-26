#include "eossynckit/commander.h"

#include <stdexcept>

namespace eossynckit {

using std::chrono::milliseconds;

Commander::Commander(Session& s, int user) : m_S(s), m_User(user)
{
  if (user < 2)
    throw std::invalid_argument("Commander needs an OSC user of its own, 2 or higher");
}

// What this user's command line shows, for as long as this exists.
struct Commander::Line
{
  Session& s;
  int id;
  bool any = false, error = false;
  std::string text;  // the latest
  Clock::time_point last;
  std::function<void()> changed;

  explicit Line(Commander& c) : s(c.m_S)
  {
    id = s.addHandler([this, path = "/eos/out/user/" + std::to_string(c.m_User) + "/cmd"](const Message& m) {
      if (m.path != path)
        return;
      any = true;
      error = error || (m.args.size() > 1 && m.args[1].truthy());
      text = m.text(0);
      last = Clock::now();
      if (changed)
        changed();
    });
  }
  ~Line() { s.removeHandler(id); }
  Line(const Line&) = delete;
  Line& operator=(const Line&) = delete;
};

void Commander::tell(Write::Stage stage, const std::string& text, const std::vector<std::string>& args, const std::string& shown)
{
  if (m_OnWrite)
    m_OnWrite({stage, text, args, shown});
}

bool Commander::waitFor(const std::function<bool()>& done, int timeoutMs)
{
  for (const auto end = Clock::now() + milliseconds(timeoutMs); !done(); m_S.pump(10))
    if (!m_S.connected() || m_S.cancelled() || Clock::now() >= end)
      return false;
  return true;
}

// Reports the result, and leaves the command line empty after an error: commands typed after one can have odd effects.
CommandResult Commander::finish(CommandResult r)
{
  using End = CommandResult::End;
  if (r.end == End::Rejected)
    clear();
  tell(r.end == End::Accepted ? Write::Stage::Accepted : r.end == End::Rejected ? Write::Stage::Rejected : Write::Stage::NoAnswer, r.sent, {}, r.shown);
  return r;
}

bool Commander::clear() { return m_S.sendUnchecked({Message("/eos/user/" + std::to_string(m_User) + "/newcmd", {""})}); }

bool Commander::key(const std::string& name, bool down)
{
  return m_S.sendUnchecked({Message("/eos/user/" + std::to_string(m_User) + "/key/" + name, {down ? 1.0 : 0.0})});
}

CommandResult Commander::run(const std::string& command, const std::vector<std::string>& args, int timeoutMs)
{
  CommandResult r;
  r.sent = spaceSlashes(command);
  Message m("/eos/user/" + std::to_string(m_User) + "/newcmd", {r.sent});
  for (const auto& a : args)
    m.args.emplace_back(a);
  if (!m_S.waitTurn())
    return r;
  tell(Write::Stage::Sending, r.sent, args);
  Line line(*this);
  r.end = CommandResult::End::NoAnswer;  // even if sending fails: part of it may have gone out
  if (m_S.sendUnchecked({m}) && waitFor([&] { return line.any; }, timeoutMs))
  {
    // The line can be shown several times while the command runs, so wait until it is quiet.
    while (m_S.connected() && !m_S.cancelled() && Clock::now() - line.last < milliseconds(m_SettleMs))
      m_S.pump(10);
    r.end = line.error ? CommandResult::End::Rejected : CommandResult::End::Accepted;
  }
  r.shown = line.text;
  return finish(r);
}

bool Commander::set(const std::string& path, const std::string& text)
{
  if (!m_S.waitTurn())
    return false;
  tell(Write::Stage::Sending, path, {text});
  const bool sent = m_S.sendUnchecked({Message(path, {text})});
  tell(sent ? Write::Stage::Sent : Write::Stage::NoAnswer, path, {text});
  return sent;
}

bool Commander::setCueLabel(int list, Number cue, const std::string& label)
{
  return set("/eos/set/cue/" + std::to_string(list) + "/" + cue.str() + "/label", label);
}

bool Commander::setCueListLabel(int list, const std::string& label) { return set("/eos/set/cuelist/" + std::to_string(list) + "/label", label); }

SaveResult Commander::save(int timeoutMs)
{
  SaveResult r;
  auto path = [this] {
    const auto p = m_S.request("/eos/get/show/path", m_S.options().replyMs);
    return p ? p->text(0) : std::string();
  };
  if (!waitFor([&] { return !m_S.showName().empty(); }, 6000))  // a busy console takes a while to say
    return r.error = m_S.connected() ? "Eos didn't say which show is open." : "There is no connection to Eos.", r;
  const std::string before = path();
  if (m_S.showName() == "(untitled)")
    return r.error = "This show has never been saved. Save it once on the console first.", r;
  if (!m_S.waitTurn())
    return r.error = "There is no connection to Eos.", r;

  tell(Write::Stage::Sending, "Save");
  bool saved = false;
  std::string event;
  const int id = m_S.addHandler([&](const Message& m) {
    if (m.path == "/eos/out/event/show/saved")
      saved = true, event = m.text(0);
  });
  // Always to the end, even if cancelled: Shift must not stay down.
  for (const auto& [name, down] : {std::pair{"shift", true}, {"update", true}, {"update", false}, {"shift", false}})
  {
    key(name, down);
    for (const auto t = Clock::now(); m_S.connected() && (m_S.queued() || Clock::now() - t < milliseconds(100));)
      m_S.pump(10);
  }
  const bool confirmed = waitFor([&] { return saved; }, timeoutMs);
  m_S.removeHandler(id);

  r.end = SaveResult::End::Unconfirmed;
  if (!confirmed)
    r.error = "Eos didn't confirm the save.";
  else if (before.empty())  // this console doesn't say which file is open, so there is nothing more to check
    r.end = SaveResult::End::Saved;
  else
    for (int i = 0; i < 10 && r.end != SaveResult::End::Saved && m_S.connected() && !m_S.cancelled(); i++)
    {
      if (i)
        waitFor([] { return false; }, 300);
      const std::string now = path();
      r.error = now.empty() ? "Eos didn't say which file it saved." : savedFileProblem(before, event, now);
      if (r.error.empty())
        r.end = SaveResult::End::Saved, r.path = now;
    }
  if (r.end != SaveResult::End::Saved && r.error.empty())
    r.error = "The connection ended before the save could be checked.";
  clear();
  tell(r.end == SaveResult::End::Saved ? Write::Stage::Accepted : Write::Stage::NoAnswer, "Save", {}, r.end == SaveResult::End::Saved ? r.path : r.error);
  return r;
}

CommandResult Commander::undo(int timeoutMs)
{
  CommandResult r;
  r.sent = "Undo";
  if (!m_S.waitTurn())
    return r;
  tell(Write::Stage::Sending, r.sent);
  Line line(*this);
  r.end = CommandResult::End::NoAnswer;
  bool asked = false;
  line.changed = [&] { asked = asked || line.text.find("Undo") != std::string::npos; };
  key("undo", true), key("undo", false);
  if (!waitFor([&] { return asked; }, timeoutMs))
  {
    // Enter was never pressed, so nothing was undone. If Eos did answer, it was with something else.
    if (line.any)
      r.end = CommandResult::End::Rejected;
    else
      clear();
    r.shown = line.text;
    return finish(r);
  }
  line.any = line.error = false;
  key("enter", true), key("enter", false);
  if (waitFor([&] { return line.any && (line.error || line.text.find('#') != std::string::npos || line.text.find("Not able to") != std::string::npos); }, timeoutMs))
    r.end = line.error ? CommandResult::End::Rejected : CommandResult::End::Accepted;
  if (line.any && line.text.find("Not able to") != std::string::npos)
    r.end = CommandResult::End::Rejected;  // its history is used up
  r.shown = line.text;
  if (r.end == CommandResult::End::NoAnswer)
    clear();
  return finish(r);
}

CommandResult Commander::setBlind(bool blind, int timeoutMs)
{
  CommandResult r;
  r.sent = blind ? "Blind" : "Live";
  if (!m_S.waitTurn())
    return r;
  tell(Write::Stage::Sending, r.sent);
  Line line(*this);
  r.end = CommandResult::End::NoAnswer;
  const std::string want = blind ? "BLIND" : "LIVE";
  const auto there = [&] { return line.any && line.text.substr(0, line.text.find(':')) == want; };
  for (int i = 0; i < 2 && r.end != CommandResult::End::Accepted; i++)  // the first press isn't always taken
  {
    m_S.sendUnchecked({Message("/eos/user/" + std::to_string(m_User) + "/key/" + (blind ? "blind" : "live"))});
    if (waitFor(there, timeoutMs))
      r.end = CommandResult::End::Accepted;
  }
  r.shown = line.text;
  return finish(r);
}

std::string savedFileProblem(const std::string& before, const std::string& event, const std::string& after)
{
  if (after == before)
    return "Eos still names the file from before the save.";
  const std::string stem = event.substr(0, event.rfind('.'));
  return after.compare(0, stem.size(), stem) == 0 ? "" : "Eos names a different show file.";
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
