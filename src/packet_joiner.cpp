#include "packet_joiner.h"

#include <OSCParser.h>

#include <algorithm>
#include <cstdio>
#include <memory>

namespace eossynckit {
namespace {

struct Args
{
  std::string copy;
  size_t count = 0xffffffff;
  std::unique_ptr<OSCArgument[]> list;
  explicit Args(const std::string& packet) : copy(packet), list(OSCArgument::GetArgs(copy.data(), copy.size(), count))
  {
    if (!list)
      count = 0;
  }
};

}  // namespace

void PacketJoiner::clear()
{
  m_Open.clear();
  m_Bytes = 0;
  m_Next = 0;
}

void PacketJoiner::drop(Replies::iterator o)
{
  m_Bytes -= o->second.bytes;
  m_Open.erase(o);
}

void PacketJoiner::dropOldest()
{
  drop(std::min_element(m_Open.begin(), m_Open.end(), [](const auto& a, const auto& b) { return a.second.order < b.second.order; }));
}

std::optional<std::string> PacketJoiner::add(const std::string& packet)
{
  static const std::string get = "/eos/out/get/";
  if (packet.compare(0, get.size(), get) != 0)
    return packet;
  const std::string path = packet.c_str();
  const size_t p = path.rfind("/list/");
  unsigned long from = 0, total = 0;
  char extra = 0;
  if (p == std::string::npos || std::sscanf(path.c_str() + p, "/list/%lu/%lu%c", &from, &total, &extra) != 2)
    return packet;

  const std::string target = path.substr(0, p);
  const size_t count = Args(packet).count;
  if (from == 0)
  {
    if (const auto old = m_Open.find(target); old != m_Open.end())
      drop(old);  // asked again before the first answer was complete
    if (count >= total)
      return packet;
    if (!count || packet.size() > kMaxBytes)
      return std::nullopt;
    while (m_Open.size() >= kMaxOpen || m_Bytes + packet.size() > kMaxBytes)
      dropOldest();
    m_Open[target] = {{packet}, count, packet.size(), m_Next++};
    m_Bytes += packet.size();
    return std::nullopt;
  }
  const auto o = m_Open.find(target);
  if (o == m_Open.end())
    return std::nullopt;  // its beginning is missing: whoever asked gets no answer, and asks again
  // A part is missing, or this one adds nothing and could be repeated forever, or it is too much.
  if (o->second.values != from || !count || m_Bytes + packet.size() > kMaxBytes)
  {
    drop(o);
    return std::nullopt;
  }
  o->second.packets.push_back(packet);
  o->second.values += count;
  o->second.bytes += packet.size();
  m_Bytes += packet.size();
  if (o->second.values < total)
    return std::nullopt;

  OSCPacketWriter w(target + "/list/0/" + std::to_string(total));
  for (const std::string& part : o->second.packets)
  {
    const Args a(part);
    w.AddOSCArgList(a.list.get(), a.count);
  }
  drop(o);
  size_t size = 0;
  std::unique_ptr<char[]> buf(w.Create(size));
  return buf ? std::optional<std::string>(std::string(buf.get(), size)) : std::nullopt;
}

}  // namespace eossynckit
