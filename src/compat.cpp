#include "eossynckit/compat.h"

#include "eossynckit/message.h"
#include "probes.h"

#include <EosTcp.h>

#include <cstring>
#include <mutex>
#include <optional>
#include <stdexcept>

namespace eossynckit::compat {
namespace {

struct Entry
{
  Feature feature;
  Preference preference = Preference::Automatic;
  std::optional<bool> works;
};

struct Registry
{
  std::recursive_mutex lock;  // a feature's test may ask about another feature
  std::vector<Entry> entries;

  Registry()
  {
    entries.push_back({{kLongReplies, "Keeps every part of a reply that Eos splits into several packets",
                        "https://github.com/ETCLabs/EosSyncLib/pull/13", nativeJoinsLongReplies, true}, {}, {}});
    entries.push_back({{kAcceptAddress, "Tells a TCP server on macOS who connected",
                        "https://github.com/ETCLabs/EosSyncLib/pull/14", nativeReportsPeerAddress, peerAddressHasFallback()}, {}, {}});
    entries.push_back({{kStatusName, "Correct spelling of SYNC_STATUS_UNINITIALIZED", "https://github.com/ETCLabs/EosSyncLib/pull/12",
                        [] { return detail::Uninitialized<EosSyncStatus>::native; }, true}, {}, {}});
  }
  Entry& find(const std::string& id)
  {
    for (Entry& e : entries)
      if (e.feature.id == id)
        return e;
    throw std::out_of_range("EosSyncKit has no compatibility feature \"" + id + "\"");
  }
  Status status(const std::string& id)
  {
    if (Entry& e = find(id); !e.works)
    {
      const auto test = e.feature.nativeWorks;
      const bool works = test && test();
      find(id).works = works;  // looked up again: the test may have added features
    }
    const Entry& e = find(id);
    Status s{e.feature, *e.works, e.preference, Provider::Native};
    if (e.feature.hasFallback && (e.preference == Preference::Fallback || (e.preference == Preference::Automatic && !*e.works)))
      s.provider = Provider::Fallback;
    if (e.feature.id == kStatusName)  // the compiler decided; it can't be changed while running
      s.provider = *e.works ? Provider::Native : Provider::Fallback;
    return s;
  }
};

Registry& registry()
{
  static Registry r;
  return r;
}

// Accepts everything sent and never receives anything.
class NoTcp : public EosTcp
{
public:
  NoTcp() { m_ConnectState = CONNECT_CONNECTED; }
  bool Initialize(EosLog&, const char*, unsigned short) override { return true; }
  bool InitializeAccepted(EosLog&, void*) override { return true; }
  void Shutdown() override {}
  void Tick(EosLog&) override {}
  bool Send(EosLog&, const char*, size_t) override { return true; }
  const char* Recv(EosLog&, unsigned int, size_t& size) override { return size = 0, nullptr; }
};

}  // namespace

// Gives EosSyncLib's own target list one macro whose reply comes in two packets, and looks at what it kept.
bool nativeJoinsLongReplies()
{
  NoTcp tcp;
  EosLog log;
  EosOsc osc(log);
  EosTargetList list(EosTarget::EOS_TARGET_MACRO, 0);
  auto receive = [&](const Message& m) {
    const std::string packet = m.encode();
    EosOsc::sCommand c;
    c.path = m.path;
    c.buf = new char[packet.size()];
    std::memcpy(c.buf, packet.data(), packet.size());
    c.argCount = 0xffffffff;
    c.args = OSCArgument::GetArgs(c.buf, packet.size(), c.argCount);
    list.Recv(tcp, osc, log, c);
  };
  list.Tick(tcp, osc);
  receive(Message("/eos/out/get/macro/count", {1}));
  receive(Message("/eos/out/get/macro/7/list/0/5", {0, "uid", "label"}));
  receive(Message("/eos/out/get/macro/7/list/3/5", {"mode", "last"}));

  const auto target = list.GetTargets().find(EosTarget::sDecimalNumber(7));
  if (target == list.GetTargets().end() || list.GetUIDLookup().size() != 1 || !list.GetUIDLookup().count("uid"))
    return false;
  const auto part = target->second.list.find(0);
  if (part == target->second.list.end())
    return false;
  const auto group = part->second->GetPropGroups().find("");
  if (group == part->second->GetPropGroups().end() || group->second.props.size() != 5)
    return false;
  const auto& p = group->second.props;
  return p[1].value == "uid" && p[2].value == "label" && p[3].value == "mode" && p[4].value == "last";
}

Provider provider(const std::string& id)
{
  std::lock_guard<std::recursive_mutex> l(registry().lock);
  return registry().status(id).provider;
}

void prefer(const std::string& id, Preference p)
{
  std::lock_guard<std::recursive_mutex> l(registry().lock);
  registry().find(id).preference = p;
}

void add(Feature f)
{
  std::lock_guard<std::recursive_mutex> l(registry().lock);
  for (Entry& e : registry().entries)
    if (e.feature.id == f.id)
    {
      e = {std::move(f), Preference::Automatic, std::nullopt};
      return;
    }
  registry().entries.push_back({std::move(f), Preference::Automatic, std::nullopt});
}

std::vector<Status> report()
{
  std::lock_guard<std::recursive_mutex> l(registry().lock);
  std::vector<std::string> ids;
  for (const Entry& e : registry().entries)
    ids.push_back(e.feature.id);
  std::vector<Status> out;
  for (const auto& id : ids)
    out.push_back(registry().status(id));
  return out;
}

std::string reportText()
{
  std::string out;
  for (const Status& s : report())
    out += s.feature.id + ": " + (s.provider == Provider::Native ? "EosSyncLib" : "EosSyncKit fallback") +
           (s.preference == Preference::Automatic ? "" : " (set by the app)") + (s.nativeWorks ? "" : ", not in this EosSyncLib") + "\n    " +
           s.feature.summary + "\n    " + s.feature.upstream + "\n";
  return out;
}

}  // namespace eossynckit::compat
