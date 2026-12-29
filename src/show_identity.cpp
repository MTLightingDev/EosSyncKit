#include "eossynckit/show_identity.h"

#include "show_tracker.h"

namespace eossynckit {

std::string stripSaveTime(const std::string& text)
{
  static const std::string form = " 0000-00-00 00-00-00";
  if (text.size() <= form.size())
    return text;
  const size_t at = text.size() - form.size();
  for (size_t i = 0; i < form.size(); i++)
    if (form[i] == '0' ? text[at + i] < '0' || text[at + i] > '9' : text[at + i] != form[i])
      return text;
  const auto two = [&](size_t i) { return (text[at + i] - '0') * 10 + text[at + i + 1] - '0'; };
  const int month = two(6), day = two(9), hour = two(12), minute = two(15), second = two(18);
  if (month < 1 || month > 12 || day < 1 || day > 31 || hour > 23 || minute > 59 || second > 59)
    return text;
  return text.substr(0, at);
}

std::string fileOf(const std::string& path) { return path.substr(path.find_last_of("/\\") + 1); }

std::string fileStem(const std::string& path)
{
  const std::string file = fileOf(path);
  return file.substr(0, file.rfind('.'));
}

void ShowTracker::become(ShowIdentity::State state, const std::string& name)
{
  m_Id = {};
  m_Id.state = state;
  m_Id.name = name;
  m_Wanted = false;
}

void ShowTracker::setPath(const std::string& path)
{
  m_Id.path = path;
  m_Id.fileName = fileOf(path);
  m_Wanted = false;
}

void ShowTracker::want(const std::string& before)
{
  m_Wanted = true;
  m_Asks = 0;
  m_Next = {};
  m_Before = before;
}

void ShowTracker::note(const Message& m)
{
  using State = ShowIdentity::State;
  const std::string text = m.text(0);
  if (m.path == "/eos/out/show/name")
  {
    const std::string name = stripSaveTime(text);
    if (text == "(untitled)")
      become(State::NeverSaved, "");
    else if (!text.empty() && (m_Id.state != State::Known || name != m_Id.name))
    {
      become(State::Known, name);
      want("");
    }
  }
  else if (m.path == "/eos/out/event/show/cleared")
    become(State::NeverSaved, "");
  else if (m.path == "/eos/out/event/show/loaded")
  {
    become(text.empty() ? State::Unknown : State::Known, stripSaveTime(fileStem(text)));
    if (!text.empty())
      setPath(text);
  }
  else if (m.path == "/eos/out/event/show/saved")
  {
    // It leaves the date and time out, so this isn't the file's real name.
    const std::string before = m_Id.path;
    const std::string name = text.empty() ? m_Id.name : stripSaveTime(fileStem(text));
    become(name.empty() ? State::Unknown : State::Known, name);
    want(before);
  }
  else if (m.path == "/eos/out/get/show/path" && m_Wanted && !text.empty())
  {
    // Just after a change Eos may still name the old file. What it keeps saying is taken as right.
    const bool fits = text != m_Before && stripSaveTime(fileStem(text)) == m_Id.name;
    if (fits || m_Asks >= kMostAsks)
      setPath(text);
  }
}

bool ShowTracker::shouldAsk(Clock::time_point now)
{
  if (!m_Wanted || m_Asks >= kMostAsks || now < m_Next)
    return false;
  ++m_Asks;
  m_Next = now + kPause;
  return true;
}

}  // namespace eossynckit
