// A stand-in for Eos, on this computer only. It knows cue list 1, event lists (every third one has events) and one macro, and
// can misbehave on request. Teach it more with addAnswer().
//
// For tests only (EosSyncKit::testing): never link it into an app.
#pragma once
#include <eossynckit/message.h>
#include <eossynckit/server.h>

#include <OSCParser.h>

#include <algorithm>
#include <atomic>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <thread>

namespace eossynckit::testing {

// A reply to a request for data, in packets of `each` values, the way Eos splits long ones.
inline std::vector<Message> listReply(const std::string& target, const std::vector<Value>& v, size_t each = 100)
{
  std::vector<Message> out;
  for (size_t i = 0; i < v.size(); i += each)
    out.push_back(Message(target + "/list/" + std::to_string(i) + "/" + std::to_string(v.size()),
                          {v.begin() + static_cast<std::ptrdiff_t>(i), v.begin() + static_cast<std::ptrdiff_t>(std::min(v.size(), i + each))}));
  return out;
}

class FakeConsole
{
public:
  // Set before start().
  int cues = 250;
  std::string version = "3.3.11.29";
  bool isEos = true;
  OSCStream::EnumFrameMode framing = OSCStream::FRAME_MODE_1_1;
  int loseEvery = 0;       // the first request for every n-th cue gets no reply
  int loseCount = 0;       // the first count of this event list gets no reply
  int loseCueCounts = 0;   // the first so many counts of cue list 1 get no reply
  int loadAt = -1;         // another show is loaded when this cue is asked for the first time. Replies to earlier requests still follow
  std::string showName = "Main";
  bool saves = true, tellsPath = true;
  int undoSteps = 1;
  std::atomic<int> saved{0};  // how many times
  bool knowsEvents = true;
  int loseAlways = -1;     // this cue never gets a reply
  // Any time.
  std::atomic<bool> drop{false}, silent{false};
  std::atomic<int> timecode{1};    // of every cue, in hours
  std::atomic<int> stallAt{0}, stallMs{0};  // before the n-th message from now, do nothing for this long
  std::atomic<int> replyDelay{0};  // milliseconds for each message
  std::atomic<int> maxWaiting{0}, connections{0};
  std::string longText = std::string(300, 'x') + "end";

  // Teaches it to answer more, or to answer something differently. Call it before start(). `f` gets every message except
  // while `silent`: return the replies, an empty list to say nothing, or nullopt to leave the message to the one added
  // before, and in the end to the console itself. It runs on the console's own thread, and may call say() and received().
  using Answer = std::function<std::optional<std::vector<Message>>(const Message&)>;
  void addAnswer(Answer f) { m_Answers.push_back(std::move(f)); }

  unsigned short start()
  {
    for (m_Port = 42000 + 7 * (static_cast<int>(eossynckit::Clock::now().time_since_epoch().count() / 1000) % 1000); m_Port < 60000; m_Port++)
    {
      m_Server = eossynckit::makeTcpServer();
      if (m_Server->Initialize(m_Log, "127.0.0.1", static_cast<unsigned short>(m_Port)))
        break;
    }
    m_Thread = std::thread([this] { run(); });
    return static_cast<unsigned short>(m_Port);
  }
  ~FakeConsole()
  {
    m_Stop = true;
    if (m_Thread.joinable())
      m_Thread.join();
  }
  void say(const Message& m)
  {
    std::lock_guard<std::mutex> l(m_Lock);
    m_Say.push_back(m);
  }
  void sayRaw(const std::string& packet)
  {
    std::lock_guard<std::mutex> l(m_Lock);
    m_SayRaw.push_back(packet);
  }
  std::vector<Message> received()  // without pings, which come at any time
  {
    std::lock_guard<std::mutex> l(m_Lock);
    return m_Received;
  }

private:
  EosLog m_Log;
  int m_Port = 0;
  std::unique_ptr<EosTcpServer> m_Server;
  std::thread m_Thread;
  std::atomic<bool> m_Stop{false};
  std::mutex m_Lock;
  std::vector<Message> m_Say, m_Received;
  std::vector<Answer> m_Answers;
  std::vector<std::string> m_SayRaw;
  std::set<int> m_Lost;
  std::string m_Out;
  bool m_Shift = false;

  void put(const Message& m) { putRaw(m.encode()); }
  void putRaw(const std::string& p)
  {
    size_t size = p.size();
    std::unique_ptr<char[]> f(OSCStream::CreateFrame(framing, p.data(), size));
    m_Out.append(f.get(), size);
  }
  // A reply in packets of `each` values.
  void put(const std::string& target, const std::vector<eossynckit::Value>& v, size_t each = 100)
  {
    for (const Message& m : listReply(target, v, each))
      put(m);
  }
  void cue(int i, int index)
  {
    const std::string at = "/eos/out/get/cue/1/" + std::to_string(i + 1) + "/0", uid = "cue-" + std::to_string(i);
    std::vector<eossynckit::Value> v(31, "");
    v[0] = index, v[1] = uid, v[2] = "Cue label " + std::to_string(i + 1), v[27] = i % 10 == 0 ? longText : "", v[30] = "last";
    v[25] = "0" + std::to_string(timecode) + ":00:00:00";
    put(at, v, i % 10 == 0 ? 27 : 100);
    for (const char* g : {"fx", "links", "actions"})
      put(at + "/" + g, {index, uid});
  }
  std::string path() const { return "/shows/" + showName + (saved ? " 2026-01-01 00-00-0" + std::to_string(saved) : "") + ".esf3d"; }
  void key(const std::string& user, const std::string& name, const Message& m)
  {
    const std::string echo = "/eos/out/user/" + user + "/cmd";
    const bool down = m.args.empty() || m.args[0].truthy();
    if (name == "shift")
      m_Shift = down;
    else if (name == "update" && down && m_Shift && saves)
      ++saved, put(Message("/eos/out/event/show/saved", {"/shows/" + showName + ".esf3d"}));
    else if (name == "undo" && down)
      put(Message(echo, {"LIVE: Undo", 0}));
    else if (name == "enter" && down)
      put(undoSteps-- > 0 ? Message(echo, {"LIVE: Undo #", 0}) : Message(echo, {"LIVE: Not able to undo event", 0}));
    else if (name == "blind" || name == "live")
      put(Message(echo, {name == "blind" ? "BLIND: " : "LIVE: ", 0}));
  }
  bool answerAsTaught(const Message& m)
  {
    for (auto f = m_Answers.rbegin(); f != m_Answers.rend(); ++f)
      if (const auto replies = (*f)(m))
      {
        for (const Message& r : *replies)
          put(r);
        return true;
      }
    return false;
  }
  void answer(const Message& m)
  {
    const auto s = eossynckit::splitPath(m.path);
    if (m.path == "/eos/ping" && isEos)
      put(Message("/eos/out/ping", m.args));
    else if (m.path == "/eos/get/version")
      put(Message("/eos/out/get/version", {version}));
    else if (m.path == "/eos/get/show/path" && tellsPath)
      put(Message("/eos/out/get/show/path", {path()}));
    else if (s.size() == 5 && s[1] == "user" && s[3] == "key")
      key(s[2], s[4], m);
    else if (m.path == "/eos/get/cue/1/count" && loseCueCounts > 0)
      --loseCueCounts;
    else if (m.path == "/eos/get/cue/1/count")
      put(Message("/eos/out/get/cue/1/count", {cues}));
    else if (m.path == "/eos/get/cuelist/count" || m.path == "/eos/get/macro/count")
      put(Message("/eos/out/get/" + s[2] + "/count", {1}));
    else if (m.path == "/eos/get/cuelist/index/0")
    {
      put("/eos/out/get/cuelist/1", {0, "list-1", "Main", "", "", "", "", "", "", "", "", 6, ""});
      put("/eos/out/get/cuelist/1/links", {0, "list-1"});
    }
    else if (m.path == "/eos/get/macro/index/0")
    {
      put("/eos/out/get/macro/7", {0, "macro-7", "Long", "mode"}, 3);
      put("/eos/out/get/macro/7/text", {0, "macro-7", "first", "second", "third"}, 3);
    }
    else if (m.path.rfind("/eos/get/event/", 0) == 0)
    {
      const int n = std::atoi(s[3].c_str()), events = n % 3 ? 0 : n;
      if (!knowsEvents)
        return;
      if (s[4] == "count" && n == loseCount)
        loseCount = 0;
      else if (s[4] == "count")
        put(Message("/eos/out/get/event/" + s[3] + "/count", {events}));
      else if (const int i = std::atoi(s[5].c_str()); s[4] == "index" && i < events)
        put("/eos/out/get/event/" + s[3] + "/" + std::to_string(i + 1), {i, "event-" + s[3] + "-" + std::to_string(i), "Label"});
    }
    else if (m.path.rfind("/eos/get/cue/1/index/", 0) == 0)
    {
      const int i = std::atoi(s[5].c_str());
      if (i == loadAt)
        loadAt = -1, put(Message("/eos/out/event/show/loaded", {"/shows/Other.esf3d"}));
      if (i == loseAlways || (loseEvery && i % loseEvery == 0 && m_Lost.insert(i).second))
        return;
      cue(i, i);
    }
    else if (s.size() == 4 && s[1] == "user" && s[3] == "newcmd" && !m.text(0).empty())
    {
      const std::string echo = "/eos/out/user/" + s[2] + "/cmd";
      put(Message(echo, {"LIVE: " + m.text(0), 0}));
      put(Message(echo, {m.text(0).find("Bad") == std::string::npos ? "LIVE: done #" : "LIVE: Error: Syntax Error", m.text(0).find("Bad") == std::string::npos ? 0 : 1}));
    }
  }
  void run()
  {
    while (!m_Stop)
    {
      auto client = eossynckit::accept(*m_Server, m_Log, 20);
      if (!client.tcp)
        continue;
      ++connections;
      OSCStream in(framing);
      m_Shift = false;
      if (isEos)
        put(Message("/eos/out/show/name", {showName}));
      while (!m_Stop && !drop && client.tcp->GetConnectState() == EosTcp::CONNECT_CONNECTED)
      {
        size_t size = 0;
        if (const char* d = client.tcp->Recv(m_Log, 2, size); d && size)
          in.Add(d, size);
        int waiting = 0;
        while (true)
        {
          std::unique_ptr<char[]> f(in.GetNextFrame(size));
          if (!f)
            break;
          const auto m = size ? Message::decode(std::string(f.get(), size)) : std::nullopt;
          if (!m)
            continue;
          if (m->path.find("/index/") != std::string::npos)
            maxWaiting = std::max(maxWaiting.load(), ++waiting);
          if (stallAt > 0 && --stallAt == 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(stallMs));
          if (replyDelay)
            std::this_thread::sleep_for(std::chrono::milliseconds(replyDelay));
          if (m->path != "/eos/ping")
          {
            std::lock_guard<std::mutex> l(m_Lock);
            m_Received.push_back(*m);
          }
          if (!silent && !answerAsTaught(*m))
            answer(*m);
        }
        {
          std::lock_guard<std::mutex> l(m_Lock);
          for (const auto& p : m_SayRaw)
            putRaw(p);
          m_SayRaw.clear();
          for (const auto& m : m_Say)
            put(m);
          m_Say.clear();
        }
        if (!m_Out.empty())
          client.tcp->Send(m_Log, m_Out.data(), m_Out.size());
        m_Out.clear();
      }
      client.tcp->Shutdown();
      drop = false;
    }
  }
};

}  // namespace eossynckit::testing
