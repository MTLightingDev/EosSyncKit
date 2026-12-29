#include "eossynckit/live_show.h"

#include "eossynckit/change_tracker.h"
#include "eossynckit/compat.h"
#include "packet_joiner.h"

#include <EosTcp.h>

namespace eossynckit {
namespace {

// Stands in for the socket: EosSyncLib talks to this, and the Session does the real sending and receiving.
class Pipe : public EosTcp
{
public:
  std::string in;                // framed, on its way to EosSyncLib
  std::vector<std::string> out;  // packets EosSyncLib wants sent

  Pipe() { m_ConnectState = CONNECT_CONNECTED; }
  void feed(const std::string& packet)
  {
    size_t size = packet.size();
    std::unique_ptr<char[]> f(OSCStream::CreateFrame_Mode_1_1(packet.data(), size));
    if (f)
      in.append(f.get(), size);
  }
  bool Initialize(EosLog&, const char*, unsigned short) override { return true; }
  bool InitializeAccepted(EosLog&, void*) override { return true; }
  void Shutdown() override {}
  void Tick(EosLog&) override {}
  bool Send(EosLog&, const char*, size_t) override { return false; }  // not used: see Sender
  const char* Recv(EosLog&, unsigned int, size_t& size) override
  {
    m_Given.swap(in);
    in.clear();
    size = m_Given.size();
    return size ? m_Given.data() : nullptr;
  }

private:
  std::string m_Given;
};

// Takes EosSyncLib's packets before they are framed: that is all this needs. It also steps around EosOsc's own SendPacket,
// which before ETCLabs/EosSyncLib#15 logged each packet with the length of its frame and so read past the end of it.
class Sender : public EosOsc
{
public:
  Sender(EosLog& log, std::vector<std::string>& out) : EosOsc(log), m_Out(out) {}

private:
  std::vector<std::string>& m_Out;
  bool SendPacket(EosTcp&, char* data, size_t size) override
  {
    if (data && size)
      m_Out.emplace_back(data, size);
    delete[] data;  // ours to free, as in EosOsc
    return true;
  }
};

}  // namespace

struct LiveShow::Impl
{
  Session& session;
  EosLog log;
  Pipe pipe;
  Sender osc{log, pipe.out};
  EosSyncData data;
  ChangeTracker changes;
  std::set<EosTarget::EnumEosTargetType> types;
  PacketJoiner joiner;
  bool join;
  int connection = 0;  // which of the session's connections the copy belongs to
  int tap = 0;
  Clock::time_point heard = Clock::now();
  explicit Impl(Session& s) : session(s), changes(s), join(compat::provider(compat::kLongReplies) == compat::Provider::Fallback) {}
};

LiveShow::LiveShow(Session& s, const EosTarget::TYPE_LIST& types) : m(new Impl(s))
{
  m->data.SetSubscribedTypes(types);
  m->types.insert(types.begin(), types.end());
  m->tap = s.addPacketHandler([this](const std::string& p) {
    if (p.compare(0, 9, "/eos/out/") != 0)
      return;
    if (p.compare(0, 13, "/eos/out/get/") == 0)
      m->heard = Clock::now();
    if (!m->join)
      m->pipe.feed(p);
    else if (const auto whole = m->joiner.add(p))
      m->pipe.feed(*whole);
  });
}

LiveShow::~LiveShow() { m->session.removeHandler(m->tap); }

void LiveShow::restart()
{
  m->pipe.in.clear();
  m->joiner.clear();
  m->data.Clear();
  m->heard = Clock::now();
}

void LiveShow::tick()
{
  if (!m->session.connected())
    return;
  if (m->connection != m->session.connections())
  {
    m->connection = m->session.connections();
    restart();
  }
  // Eos doesn't name everything a change affects. A notice without numbers makes EosSyncLib read a whole list again.
  if (const auto stale = m->changes.take(400); stale && !stale->everything)
    for (const auto type : {EosTarget::EOS_TARGET_CUE, EosTarget::EOS_TARGET_EVENT})
      if (m->types.count(type))
        for (const int n : type == EosTarget::EOS_TARGET_CUE ? stale->cueLists : stale->eventLists)
          m->pipe.feed(Message("/eos/out/notify/" + std::string(EosTarget::GetNameForTargetType(type)) + "/" + std::to_string(n) + "/list/0/1", {0}).encode());
  m->data.Tick(m->pipe, m->osc, m->log);
  // EosOsc sends one waiting packet each time, so go on until it has none.
  for (size_t before = m->pipe.out.size() + 1; before != m->pipe.out.size();)
  {
    before = m->pipe.out.size();
    m->osc.Tick(m->pipe);
  }
  std::vector<Message> messages;
  for (const std::string& p : m->pipe.out)
    if (auto msg = Message::decode(p))
      messages.push_back(std::move(*msg));
  m->pipe.out.clear();
  if (!messages.empty())
    m->session.send(messages);
  m->log.Clear();  // it reports every message it has no use for
}

bool LiveShow::synchronized() const
{
  return m->session.connected() && !m->changes.pending() && m->connection == m->session.connections() && m->data.GetStatus().GetValue() == EosSyncStatus::SYNC_STATUS_COMPLETE;
}
int LiveShow::quietMs() const
{
  return static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - m->heard).count());
}
const EosSyncData& LiveShow::data() const { return m->data; }
void LiveShow::clearDirty() { m->data.ClearDirty(); }

}  // namespace eossynckit
